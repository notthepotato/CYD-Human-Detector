using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace HeartbeatFlasher
{
    /// <summary>The window: pick the board (it finds it by itself), click Install.</summary>
    sealed class MainForm : Form
    {
        static readonly Color Header = Color.FromArgb(20, 26, 34);
        enum Tone { Soft, Good, Bad }

        readonly Picker boards = new Picker { Dock = DockStyle.Fill };
        readonly Label boardNote = Note(), firmwareNote = Note(), status = Note();
        readonly LinkLabel driver = new LinkLabel { AutoSize = true, Visible = false, Margin = new Padding(3, 0, 3, 4) };
        readonly LinkLabel retry = new LinkLabel { Text = "Try again", AutoSize = true, Visible = false };
        readonly RadioButton update = new RadioButton { Text = "Update: keeps the settings, zones, Wi-Fi and calibration on the sensor", AutoSize = true, Checked = true, Margin = new Padding(3, 2, 3, 0) };
        readonly RadioButton fresh = new RadioButton { Text = "Fresh install: wipes the board first. For a new board, or one that acts up", AutoSize = true, Margin = new Padding(3, 0, 3, 3) };
        readonly Picker batteries = new Picker { Dock = DockStyle.Fill };
        readonly Label batteryNote = Note();
        readonly FlowLayoutPanel custom = new FlowLayoutPanel { AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, Visible = false, Margin = new Padding(0, 2, 0, 0) };
        readonly TextBox full = Box("8.4", "The whole battery's voltage, fully charged"), empty = Box("6.6", "Its voltage when it should be charged again"),
            r1 = Box("22", "The resistor from battery + to IO35, in kiloohms"), r2 = Box("10", "The resistor from IO35 to GND, in kiloohms");
        readonly PlainButton install = new PlainButton { Text = "Install", Size = new Size(150, 42) };
        readonly PlainButton check = new PlainButton { Text = "Check my sensor", Size = new Size(170, 42) };
        readonly PlainButton wipe = new PlainButton { Text = "Erase the board", Size = new Size(150, 34), Margin = new Padding(3, 3, 3, 3) };
        readonly Label wipeNote = Note();
        readonly Bar bar = new Bar { Dock = DockStyle.Fill, Height = 14, Visible = false, Margin = new Padding(3, 4, 3, 4) };
        readonly LinkLabel details = new LinkLabel { Text = "Show details", AutoSize = true };
        readonly LinkLabel other = new LinkLabel { AutoSize = true, Anchor = AnchorStyles.Top | AnchorStyles.Right, BackColor = Header, Font = new Font("Segoe UI", 10f), LinkColor = Color.FromArgb(150, 215, 225), ActiveLinkColor = Color.White };
        readonly TextBox log = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, BorderStyle = BorderStyle.FixedSingle, Dock = DockStyle.Fill, Visible = false, Font = new Font("Consolas", 8.5f) };
        readonly Timer watch = new Timer { Interval = 1500 };

        Theme theme;
        Firmware firmware;
        Func<Tuple<List<Board>, string>> listBoards = () => { var list = Board.List(out string missing); return Tuple.Create(list, missing); };
        readonly Queue<Action> later = new Queue<Action>();
        string missingDriver;
        bool busy, looking, emulated;

        static Label Note() => new Label { AutoSize = true, Tag = Tone.Soft, Margin = new Padding(3, 3, 3, 6) };
        static TextBox Box(string text, string what) => new TextBox { Text = text, AccessibleName = what, Width = 52, BorderStyle = BorderStyle.FixedSingle, MaxLength = 6, Margin = new Padding(3, 3, 12, 3) };
        static Label Heading(string text) => new Label { Text = text, AutoSize = true, Font = new Font("Segoe UI Semibold", 11f), Margin = new Padding(3, 12, 3, 3) };

        MainForm(bool preview, Theme look)
        {
            Text = "Heartbeat Sensor Flasher";
            Font = new Font("Segoe UI", 10f);
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = new Size(620, 640);
            MinimumSize = new Size(560, 640);
            StartPosition = FormStartPosition.CenterScreen;

            var top = new Label { Text = "Heartbeat Sensor Flasher", Dock = DockStyle.Top, Height = 58, BackColor = Header, ForeColor = Color.White, Font = new Font("Segoe UI Semibold", 15f), TextAlign = ContentAlignment.MiddleLeft, Padding = new Padding(20, 0, 0, 0) };
            var grid = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, Padding = new Padding(20, 4, 20, 12) };
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            install.Margin = check.Margin = new Padding(3, 14, 3, 8);
            var buttons = new FlowLayoutPanel { AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, Margin = new Padding(0) };
            buttons.Controls.Add(install);
            buttons.Controls.Add(check);
            // Next to each other: the button, and what it's for
            var last = new TableLayoutPanel { ColumnCount = 2, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, Dock = DockStyle.Fill, Margin = new Padding(0) };
            last.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            last.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            wipeNote.Text = "A last resort: wipes everything on the board, also the firmware. Then click Install to set it up again.";
            last.Controls.Add(wipe, 0, 0);
            last.Controls.Add(wipeNote, 1, 0);
            var rows = new Control[] { Heading("1.  Plug the sensor into this PC with a USB cable"), boards, boardNote, driver,
                Heading("2.  Firmware"), firmwareNote, retry, update, fresh,
                Heading("3.  Battery"), batteries, custom, batteryNote, buttons, bar, status,
                Heading("4.  If something breaks"), last, details, log };
            foreach (var c in rows)
            {
                grid.RowStyles.Add(c == log ? new RowStyle(SizeType.Percent, 100) : new RowStyle(SizeType.AutoSize));
                grid.Controls.Add(c);
            }
            foreach (var pair in new[] { Tuple.Create("Full (V)", full), Tuple.Create("Empty (V)", empty), Tuple.Create("R1 (k)", r1), Tuple.Create("R2 (k)", r2) })
            {
                custom.Controls.Add(new Label { Text = pair.Item1, AutoSize = true, Margin = new Padding(3, 6, 0, 3) });
                custom.Controls.Add(pair.Item2);
                pair.Item2.TextChanged += (s, e) => UpdateControls();
            }
            batteries.Items.AddRange(new object[] { Battery.Leave, Battery.None, Battery.Pack, Battery.Cell, Battery.Custom("", "", "", "") });
            batteries.SelectedIndex = 0;
            batteries.SelectedIndexChanged += (s, e) => UpdateControls();
            // The notes are as wide as the window
            grid.SizeChanged += (s, e) =>
            {
                int wide = Math.Max(200, grid.ClientSize.Width - grid.Padding.Horizontal - 10);
                foreach (var note in new[] { boardNote, firmwareNote, batteryNote, status }) note.MaximumSize = new Size(wide, 0);
                wipeNote.MaximumSize = new Size(Math.Max(200, wide - wipe.Width - 20), 0);
            };
            Controls.Add(grid);
            Controls.Add(top);
            top.Controls.Add(other);
            other.Location = new Point(top.Width - other.PreferredWidth - 20, 20);
            AcceptButton = install;

            other.LinkClicked += (s, e) => { Use(theme.IsDark ? Theme.Light : Theme.Dark); theme.Remember(); };
            install.Click += (s, e) => Install();
            boards.SelectedIndexChanged += (s, e) => UpdateControls();
            fresh.CheckedChanged += (s, e) => UpdateControls();
            retry.LinkClicked += (s, e) => GetFirmware();
            driver.LinkClicked += (s, e) => { if (missingDriver != null) Process.Start(Board.DriverPage(missingDriver)); };
            details.LinkClicked += (s, e) => ShowDetails(!log.Visible);
            check.Click += (s, e) => Check();
            wipe.Click += (s, e) => Wipe();
            foreach (var list in new[] { boards, batteries }) list.DropDownClosed += (s, e) => BeginInvoke(new Action(CatchUp));
            watch.Tick += (s, e) => FindBoards();
            FormClosing += (s, e) =>
            {
                if (!busy) return;
                e.Cancel = true;
                MessageBox.Show(this, "It's still working on the board. Wait for it to finish: it takes about a minute.", Text);
            };
            if (!preview) Load += (s, e) => { GetFirmware(); FindBoards(); watch.Start(); };
            Use(look);
        }

        public MainForm() : this(false, Theme.Start()) { }

        void Use(Theme t)
        {
            theme = t;
            BackColor = t.Back;
            ForeColor = boards.ForeColor = batteries.ForeColor = log.ForeColor = t.Text;
            boards.BackColor = batteries.BackColor = log.BackColor = t.Field;
            foreach (var box in new[] { full, empty, r1, r2 }) { box.BackColor = t.Field; box.ForeColor = t.Text; }
            boards.Line = batteries.Line = bar.Line = t.Line;
            boards.Soft = batteries.Soft = t.Soft;
            bar.ForeColor = t.Button;
            driver.LinkColor = retry.LinkColor = t.Link;
            details.LinkColor = t.Soft;
            driver.ActiveLinkColor = retry.ActiveLinkColor = details.ActiveLinkColor = t.Text;
            other.Text = t.IsDark ? "Light mode" : "Dark mode";
            other.Left = other.Parent.ClientSize.Width - other.PreferredWidth - 20;
            t.TitleBar(this);
            t.ScrollBars(log);
            UpdateControls();
            Refresh();
        }

        void Say(Label note, string text, Tone tone = Tone.Soft) { note.Text = text; note.Tag = tone; Tint(note); }
        void Tint(Label note) => note.ForeColor = (Tone)note.Tag == Tone.Good ? theme.Good : (Tone)note.Tag == Tone.Bad ? theme.Bad : theme.Soft;

        void InBackground<T>(Func<T> work, Action<T> done, Action<Exception> failed)
        {
            Task.Run(work).ContinueWith(t => WhenListsAreClosed(() =>
            {
                if (IsDisposed) return;
                if (t.IsFaulted) failed(t.Exception.GetBaseException()); else done(t.Result);
                UpdateControls();
            }), TaskScheduler.FromCurrentSynchronizationContext());
        }

        // Changing the window while a list is open can close it, or empty it, under the mouse. So whatever
        // finishes meanwhile waits until they've chosen.
        bool ListOpen => boards.DroppedDown || batteries.DroppedDown;

        void WhenListsAreClosed(Action change)
        {
            if (ListOpen || later.Count > 0) later.Enqueue(change); else change();
        }

        void CatchUp()
        {
            while (later.Count > 0 && !ListOpen) later.Dequeue()();
        }

        void FindBoards()
        {
            if (busy || looking || ListOpen) return;
            looking = true;
            InBackground(listBoards,
                found => { looking = false; if (!busy) ShowBoards(found.Item1, found.Item2); },
                e => { looking = false; AddLog("Looking for boards: " + e.Message); });     // it looks again in a moment
        }

        void ShowBoards(List<Board> found, string missing)
        {
            missingDriver = missing;
            var before = boards.Items.Cast<Board>().ToList();
            if (before.Select(b => b.Name).SequenceEqual(found.Select(b => b.Name))) return;
            string chosen = (boards.SelectedItem as Board)?.Port;
            boards.Items.Clear();
            boards.Items.AddRange(found.ToArray());
            // Only picked for them when there's no doubt which one it is
            var likely = found.Where(b => b.Likely).ToList();
            boards.SelectedItem = found.FirstOrDefault(b => b.Port == chosen) ?? (likely.Count == 1 ? likely[0] : null);
        }

        void GetFirmware()
        {
            firmware = null;
            retry.Visible = false;
            Say(firmwareNote, "Looking for the newest version on GitHub...");
            InBackground(() => Firmware.Newest(null), ShowFirmware, e =>
            {
                AddLog(e.ToString());
                Say(firmwareNote, e is Problem ? e.Message : "Couldn't get the firmware: " + e.Message, Tone.Bad);
                retry.Visible = true;
            });
        }

        void ShowFirmware(Firmware f)
        {
            firmware = f;
            firmwareNote.Text = "Version " + f.Version + ", built " + f.Built +
                (f.Offline ? ". GitHub can't be reached, so this is the last one downloaded." : ". This is the newest one on GitHub.");
            retry.Visible = f.Offline;
        }

        /// <summary>The one that's picked. Its Problem says what's wrong with the numbers of a custom one.</summary>
        Battery Chosen()
        {
            var b = (Battery)batteries.SelectedItem;
            return b.IsCustom ? Battery.Custom(full.Text, empty.Text, r1.Text, r2.Text) : b;
        }

        void UpdateControls()
        {
            if (batteries.SelectedItem == null) return;     // still being made
            var battery = Chosen();
            custom.Visible = battery.IsCustom;
            Say(batteryNote, (battery.IsCustom ? "R1 goes from battery + to IO35, R2 from IO35 to GND. " : "") + (battery.Problem ?? (fresh.Checked && battery == Battery.Leave ? "The battery gauge is off after a fresh install." : battery.Wiring)), battery.Problem != null ? Tone.Bad : Tone.Soft);
            batteries.Enabled = !busy;
            foreach (var box in new[] { full, empty, r1, r2 }) box.ReadOnly = busy;
            var board = boards.SelectedItem as Board;
            boardNote.Text = missingDriver != null && boards.Items.Count == 0 ? "It's plugged in, but Windows has no driver for its " + missingDriver + "."
                : boards.Items.Count == 0 ? "Nothing found yet. If it's plugged in, try another cable: some only charge."
                : board == null ? "Choose which one is the sensor."
                : board.BuiltIn ? "This board's chip has its own USB. The sensor's doesn't, so this is another board: the firmware can't run on it."
                : board.Likely ? "Found it." : "This may not be the sensor. Check before installing.";
            driver.Visible = missingDriver != null && boards.Items.Count == 0;
            driver.Text = "Get the driver";
            boards.Enabled = update.AutoCheck = fresh.AutoCheck = !busy;    // Windows writes a disabled one in black, dark or not
            update.ForeColor = fresh.ForeColor = busy ? theme.ButtonOffText : theme.Text;
            install.Enabled = !busy && firmware != null && board != null && battery.Problem == null;
            install.BackColor = install.Enabled ? theme.Button : theme.ButtonOff;
            install.ForeColor = install.Enabled ? Color.White : theme.ButtonOffText;
            check.Enabled = !busy && board != null;
            check.BackColor = theme.ButtonOff;
            check.ForeColor = check.Enabled ? theme.Text : theme.ButtonOffText;
            wipe.Enabled = !busy && board != null;
            wipe.BackColor = theme.ButtonOff;
            wipe.ForeColor = wipe.Enabled ? theme.Bad : theme.ButtonOffText;
            Tint(wipeNote);
            Tint(boardNote);
            Tint(firmwareNote);
            Tint(status);
        }

        void Install()
        {
            var board = (Board)boards.SelectedItem;
            bool keep = update.Checked;
            var battery = Chosen();
            if (!keep && MessageBox.Show(this, "A fresh install wipes the board first: the settings, zones, Wi-Fi password and calibration on it are gone for good. Go on?", Text,
                MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            var f = firmware;
            Work(flasher => flasher.Install(f, board.Port, keep, battery), () => Finished(f, keep));
        }

        void Wipe()
        {
            var board = (Board)boards.SelectedItem;
            if (MessageBox.Show(this, "This erases EVERYTHING on the board at " + board.Port + ": the firmware, settings, zones, Wi-Fi password and calibration. It can't be undone, and the board does nothing until you install the firmware again.\n\nErase it?", Text,
                MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            Work(flasher => flasher.Erase(board.Port), Wiped);
        }

        void Check()
        {
            var board = (Board)boards.SelectedItem;
            var checker = new Checker
            {
                Emulated = emulated,
                Log = line => BeginInvoke(new Action(() => AddLog(line))),
                Progress = (what, percent) => BeginInvoke(new Action(() => { if (busy) ShowProgress(what, percent); })),
            };
            string newest = firmware?.Version;
            Start();
            InBackground(() => checker.Check(board.Port, newest), Checked, Failed);
        }

        void Checked(Health found)
        {
            busy = bar.Visible = false;
            Say(status, found.Text, found.Good ? Tone.Good : Tone.Bad);
        }

        void Start()
        {
            busy = true;
            Say(status, "");
            bar.Visible = true;
            UpdateControls();
        }

        void Failed(Exception e)
        {
            busy = bar.Visible = false;
            AddLog(e.ToString());
            Say(status, e is Problem ? e.Message : "It didn't work: " + e.Message, Tone.Bad);
        }

        void Work(Action<Flasher> job, Action done)
        {
            Start();
            var flasher = new Flasher
            {
                Emulated = emulated,
                Log = line => BeginInvoke(new Action(() => AddLog(line))),
                Progress = (what, percent) => BeginInvoke(new Action(() => { if (busy) ShowProgress(what, percent); })),
            };
            InBackground(() => { job(flasher); return true; }, ok => done(), Failed);
        }

        void ShowProgress(string what, int percent)
        {
            status.Text = percent < 0 ? what : what + " " + percent + "%";
            bar.Value = percent;
        }

        void Finished(Firmware f, bool kept = true)
        {
            busy = bar.Visible = false;
            Say(status, "Done. Version " + f.Version + " is on the sensor, and it's starting now." + (kept ? "" : " It's like new: follow the steps on its screen.") + " Click Check my sensor to see if the radar answers.", Tone.Good);
        }

        void Wiped()
        {
            busy = bar.Visible = false;
            Say(status, "The board is empty now. Click Install to put the firmware back on.", Tone.Good);
        }

        /// <summary>The window grows for the details, as far as the screen allows.</summary>
        void ShowDetails(bool show)
        {
            log.Visible = show;
            details.Text = show ? "Hide details" : "Show details";
            if (WindowState != FormWindowState.Normal) return;
            int most = Screen.FromControl(this).WorkingArea.Bottom - Top, extra = LogicalToDeviceUnits(170);
            Height = show ? Math.Max(Height, Math.Min(Height + extra, most)) : Height - extra;     // MinimumSize stops it
        }

        void AddLog(string line) => log.AppendText(line + Environment.NewLine);

        /// <summary>Pictures of the window in its different states, for looking at the design without a board.</summary>
        public static void SavePictures(string folder)
        {
            Directory.CreateDirectory(folder);
            var f = Firmware.Newest(null);
            var board = new List<Board> { new Board { Port = "COM5", Name = "COM5  -  CH340 USB chip", Likely = true } };
            var states = new Dictionary<string, Action<MainForm>>
            {
                ["1-nothing-plugged-in"] = w => w.ShowFirmware(f),
                ["2-no-driver"] = w => { w.ShowFirmware(f); w.ShowBoards(new List<Board>(), "CH340 USB chip"); },
                ["3-ready"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); },
                ["4-installing"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.busy = w.bar.Visible = true; w.ShowProgress("Installing...", 42); },
                ["5-done"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.Finished(f); },
                ["6-no-answer"] = w =>
                {
                    w.ShowFirmware(f); w.ShowBoards(board, null); 
                    w.Say(w.status, "The board didn't answer. Hold its BOOT button (on the back), try again, and let go once it gets going.", Tone.Bad);
                },
                ["7-one-cell"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.batteries.SelectedItem = Battery.Cell; },
                ["8-custom"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.batteries.SelectedIndex = 4; },
                ["9-custom-unsafe"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.batteries.SelectedIndex = 4; w.full.Text = "25.2"; w.Say(w.status, ""); },
                ["15-checked"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.Checked(Checker.Example(true, f.Version)); },
                ["16-no-radar"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.Checked(Checker.Example(false, f.Version)); },
                ["14-fresh"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.fresh.Checked = true; w.Finished(f, false); },
                ["10-erased"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.Wiped(); },
                ["11-details"] = w => { w.ShowFirmware(f); w.ShowBoards(board, null); w.Finished(f); w.ShowDetails(true); w.AddLog("esptool finished with code 0"); },
                ["12-wide"] = w =>
                {
                    w.ClientSize = new Size(1300, 700); w.ShowFirmware(f); w.ShowBoards(board, null);
                    w.Say(w.status, Flasher.Explain("FileNotFoundError").Message, Tone.Bad);
                },
                ["13-disconnected"] = w => { w.ShowFirmware(f); w.ShowBoards(new List<Board>(), null); w.Say(w.status, Flasher.Explain("FileNotFoundError").Message, Tone.Bad); },
            };
            foreach (var look in new[] { Theme.Light, Theme.Dark })
            foreach (var state in states)
                using (var w = new MainForm(true, look))
                {
                    w.Show();
                    state.Value(w);
                    w.UpdateControls();
                    w.PerformLayout();
                    Application.DoEvents();
                    w.SavePicture(Path.Combine(folder, (look.IsDark ? "dark-" : "light-") + state.Key + ".png"));
                    w.busy = false;
                }
        }

        void SavePicture(string file)
        {
            using (var b = new Bitmap(Width, Height)) { DrawToBitmap(b, new Rectangle(Point.Empty, Size)); b.Save(file, ImageFormat.Png); }
        }

        /// <summary>
        /// For the tests: opens each list while boards come and go and the firmware arrives, and checks that
        /// the list stays open and as it was, and that the news is shown once it's closed. 0 if so.
        /// </summary>
        public static int TestLists(string file)
        {
            int wrong = 0, call = 0;
            Action<bool, string> need = (ok, what) => { if (!ok) wrong++; File.AppendAllText(file, (ok ? "ok      " : "FAILED  ") + what + "\r\n"); };
            Func<int, List<Board>> some = n => Enumerable.Range(3, n).Select(i => new Board { Port = "COM" + i, Name = "COM" + i + "  -  USB chip", Likely = i == 3 }).ToList();
            using (var w = new MainForm(true, Theme.Light))
            using (var step = new Timer { Interval = 2500 })
            {
                w.listBoards = () => Tuple.Create(some(1 + System.Threading.Interlocked.Increment(ref call) % 3), (string)null);
                int at = 0, before = 0;
                string note = null;
                w.Load += (s, e) => { w.FindBoards(); w.watch.Interval = 200; w.watch.Start(); step.Start(); };
                step.Tick += (s, e) =>
                {
                    var list = at < 3 ? w.boards : w.batteries;
                    string name = at < 3 ? "the list of boards" : "the list of batteries";
                    switch (at++ % 3)
                    {
                        case 0:
                            list.DroppedDown = true;
                            need(list.DroppedDown, name + " opens");
                            before = w.boards.Items.Count;
                            note = "Firmware that arrived while " + name + " was open";
                            string text = note;
                            // What was already on its way when they opened it
                            w.InBackground(() => { System.Threading.Thread.Sleep(500); return some(before % 3 + 1); }, found => { w.ShowBoards(found, null); w.firmwareNote.Text = text; }, x => need(false, x.Message));
                            break;
                        case 1:
                            need(list.DroppedDown, name + " stays open");
                            need(w.boards.Items.Count == before && w.firmwareNote.Text != note, "nothing changes meanwhile");
                            list.DroppedDown = false;
                            before = call;
                            break;
                        case 2:
                            need(w.firmwareNote.Text == note, "it's shown after closing " + name);
                            need(call > before, "and it looks for boards again");
                            if (at == 6) { step.Stop(); w.Close(); }
                            break;
                    }
                };
                Application.Run(w);
            }
            return wrong == 0 && File.ReadAllLines(file).Length == 10 ? 0 : 1;
        }

        /// <summary>For the tests: clicks Install in the real window, with an emulated ESP32 on the port. 0 if it worked.</summary>
        public static int TestInstall(string port, string folder)
        {
            Directory.CreateDirectory(folder);
            using (var w = new MainForm(true, Theme.Light) { emulated = true })
            using (var watch = new Timer { Interval = 500 })
            {
                bool half = false;
                w.Load += (s, e) => { w.batteries.SelectedItem = Battery.Cell; w.GetFirmware(); w.ShowBoards(new List<Board> { new Board { Port = port, Name = port, Likely = true } }, null); watch.Start(); };
                watch.Tick += (s, e) =>
                {
                    if (w.busy)
                    {
                        if (!half && w.bar.Value > 50 && w.status.Text.StartsWith("Installing")) { half = true; w.Use(Theme.Dark); w.SavePicture(Path.Combine(folder, "real-half-way.png")); }
                        return;
                    }
                    if (w.status.Text == "" && !w.retry.Visible) { if (w.install.Enabled) w.install.PerformClick(); return; }
                    watch.Stop();
                    w.ShowDetails(true);
                    w.SavePicture(Path.Combine(folder, "real-finished.png"));
                    File.WriteAllText(Path.Combine(folder, "real-log.txt"), w.status.Text + "\r\n\r\n" + w.log.Text);
                    w.Close();
                };
                Application.Run(w);
                return half && (Tone)w.status.Tag == Tone.Good ? 0 : 1;
            }
        }
    }
}
