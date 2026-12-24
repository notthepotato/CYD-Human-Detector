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
        readonly CheckBox erase = new CheckBox { Text = "Erase everything first (settings, zones, Wi-Fi and calibration)", AutoSize = true };
        readonly PlainButton install = new PlainButton { Text = "Install", Size = new Size(150, 42) };
        readonly Bar bar = new Bar { Dock = DockStyle.Fill, Height = 14, Visible = false, Margin = new Padding(3, 4, 3, 4) };
        readonly LinkLabel details = new LinkLabel { Text = "Show details", AutoSize = true };
        readonly LinkLabel other = new LinkLabel { AutoSize = true, Anchor = AnchorStyles.Top | AnchorStyles.Right, BackColor = Header, Font = new Font("Segoe UI", 10f), LinkColor = Color.FromArgb(150, 215, 225), ActiveLinkColor = Color.White };
        readonly TextBox log = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, BorderStyle = BorderStyle.FixedSingle, Dock = DockStyle.Fill, Visible = false, Font = new Font("Consolas", 8.5f) };
        readonly Timer watch = new Timer { Interval = 1500 };

        Theme theme;
        Firmware firmware;
        string missingDriver;
        bool busy, looking, emulated;

        static Label Note() => new Label { AutoSize = true, Tag = Tone.Soft, MaximumSize = new Size(560, 0), Margin = new Padding(3, 3, 3, 6) };
        static Label Heading(string text) => new Label { Text = text, AutoSize = true, Font = new Font("Segoe UI Semibold", 11f), Margin = new Padding(3, 12, 3, 3) };

        MainForm(bool preview, Theme look)
        {
            Text = "Heartbeat Sensor Flasher";
            Font = new Font("Segoe UI", 10f);
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = new Size(620, 500);
            MinimumSize = new Size(560, 500);
            StartPosition = FormStartPosition.CenterScreen;

            var top = new Label { Text = "Heartbeat Sensor Flasher", Dock = DockStyle.Top, Height = 58, BackColor = Header, ForeColor = Color.White, Font = new Font("Segoe UI Semibold", 15f), TextAlign = ContentAlignment.MiddleLeft, Padding = new Padding(20, 0, 0, 0) };
            var grid = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, Padding = new Padding(20, 4, 20, 12) };
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            install.Margin = new Padding(3, 14, 3, 8);
            var rows = new Control[] { Heading("1.  Plug the sensor into this PC with a USB cable"), boards, boardNote, driver,
                Heading("2.  Firmware"), firmwareNote, retry, erase, install, bar, status, details, log };
            foreach (var c in rows)
            {
                grid.RowStyles.Add(c == log ? new RowStyle(SizeType.Percent, 100) : new RowStyle(SizeType.AutoSize));
                grid.Controls.Add(c);
            }
            Controls.Add(grid);
            Controls.Add(top);
            top.Controls.Add(other);
            other.Location = new Point(top.Width - other.PreferredWidth - 20, 20);
            AcceptButton = install;

            other.LinkClicked += (s, e) => { Use(theme.IsDark ? Theme.Light : Theme.Dark); theme.Remember(); };
            install.Click += (s, e) => Install();
            boards.SelectedIndexChanged += (s, e) => UpdateControls();
            retry.LinkClicked += (s, e) => GetFirmware();
            driver.LinkClicked += (s, e) => { if (missingDriver != null) Process.Start(Board.DriverPage(missingDriver)); };
            details.LinkClicked += (s, e) => { log.Visible = !log.Visible; details.Text = log.Visible ? "Hide details" : "Show details"; };
            watch.Tick += (s, e) => FindBoards();
            FormClosing += (s, e) =>
            {
                if (!busy) return;
                e.Cancel = true;
                MessageBox.Show(this, "It's still installing. Wait for it to finish: it takes about a minute.", Text);
            };
            if (!preview) Load += (s, e) => { GetFirmware(); FindBoards(); watch.Start(); };
            Use(look);
        }

        public MainForm() : this(false, Theme.Start()) { }

        void Use(Theme t)
        {
            theme = t;
            BackColor = t.Back;
            ForeColor = boards.ForeColor = log.ForeColor = t.Text;
            boards.BackColor = log.BackColor = t.Field;
            boards.Line = bar.Line = t.Line;
            boards.Soft = t.Soft;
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
            Task.Run(work).ContinueWith(t =>
            {
                if (IsDisposed) return;
                if (t.IsFaulted) failed(t.Exception.GetBaseException()); else done(t.Result);
                UpdateControls();
            }, TaskScheduler.FromCurrentSynchronizationContext());
        }

        void FindBoards()
        {
            if (busy || looking) return;
            looking = true;
            InBackground(() => { var list = Board.List(out string missing); return Tuple.Create(list, missing); },
                found => { looking = false; if (!busy) ShowBoards(found.Item1, found.Item2); },
                e => { looking = false; AddLog("Looking for boards: " + e.Message); watch.Stop(); boardNote.Text = "Windows couldn't list its USB devices. Close this and open it again."; });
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

        void UpdateControls()
        {
            var board = boards.SelectedItem as Board;
            boardNote.Text = missingDriver != null && boards.Items.Count == 0 ? "It's plugged in, but Windows has no driver for its " + missingDriver + "."
                : boards.Items.Count == 0 ? "Nothing found yet. If it's plugged in, try another cable: some only charge."
                : board == null ? "Choose which one is the sensor."
                : board.Likely ? "Found it." : "This may not be the sensor. Check before installing.";
            driver.Visible = missingDriver != null && boards.Items.Count == 0;
            driver.Text = "Get the driver";
            boards.Enabled = erase.AutoCheck = erase.TabStop = !busy;    // Windows writes a disabled checkbox in black, dark or not
            erase.ForeColor = busy ? theme.ButtonOffText : theme.Text;
            install.Enabled = !busy && firmware != null && board != null;
            install.BackColor = install.Enabled ? theme.Button : theme.ButtonOff;
            install.ForeColor = install.Enabled ? Color.White : theme.ButtonOffText;
            Tint(boardNote);
            Tint(firmwareNote);
            Tint(status);
        }

        void Install()
        {
            var board = (Board)boards.SelectedItem;
            bool keep = !erase.Checked;
            if (!keep && MessageBox.Show(this, "This erases the settings, zones, Wi-Fi password and calibration on the sensor. Go on?", Text,
                MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            busy = true;
            Say(status, "");
            bar.Visible = true;
            UpdateControls();
            var f = firmware;
            var flasher = new Flasher
            {
                Emulated = emulated,
                Log = line => BeginInvoke(new Action(() => AddLog(line))),
                Progress = (what, percent) => BeginInvoke(new Action(() => { if (busy) ShowProgress(what, percent); })),
            };
            InBackground(() => { flasher.Install(f, board.Port, keep); return true; }, ok => Finished(f), e =>
            {
                busy = bar.Visible = false;
                AddLog(e.ToString());
                Say(status, e is Problem ? e.Message : "It didn't work: " + e.Message, Tone.Bad);
            });
        }

        void ShowProgress(string what, int percent)
        {
            status.Text = percent < 0 ? what : what + " " + percent + "%";
            bar.Value = percent;
        }

        void Finished(Firmware f)
        {
            busy = bar.Visible = false;
            Say(status, "Done. Version " + f.Version + " is on the sensor, and it's starting now.", Tone.Good);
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
                    w.Say(w.status, "The board didn't answer. Hold its BOOT button (on the back), click Install, and let go once it starts installing.", Tone.Bad);
                },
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

        /// <summary>For the tests: clicks Install in the real window, with an emulated ESP32 on the port. 0 if it worked.</summary>
        public static int TestInstall(string port, string folder)
        {
            Directory.CreateDirectory(folder);
            using (var w = new MainForm(true, Theme.Light) { emulated = true })
            using (var watch = new Timer { Interval = 500 })
            {
                bool half = false;
                w.Load += (s, e) => { w.GetFirmware(); w.ShowBoards(new List<Board> { new Board { Port = port, Name = port, Likely = true } }, null); watch.Start(); };
                watch.Tick += (s, e) =>
                {
                    if (w.busy)
                    {
                        if (!half && w.bar.Value > 50 && w.status.Text.StartsWith("Installing")) { half = true; w.Use(Theme.Dark); w.SavePicture(Path.Combine(folder, "real-half-way.png")); }
                        return;
                    }
                    if (w.status.Text == "" && !w.retry.Visible) { if (w.install.Enabled) w.install.PerformClick(); return; }
                    watch.Stop();
                    w.details.Text = "Hide details";
                    w.log.Visible = true;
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
