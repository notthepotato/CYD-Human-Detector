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
        static readonly Color Dark = Color.FromArgb(20, 26, 34), Accent = Color.FromArgb(0, 122, 135), Soft = Color.FromArgb(95, 105, 118),
            Good = Color.FromArgb(22, 120, 60), Bad = Color.FromArgb(176, 50, 30);

        readonly ComboBox boards = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Dock = DockStyle.Fill, FlatStyle = FlatStyle.System };
        readonly Label boardNote = Note(), firmwareNote = Note(), status = Note();
        readonly LinkLabel driver = new LinkLabel { AutoSize = true, Visible = false, LinkColor = Accent, Margin = new Padding(3, 0, 3, 4) };
        readonly LinkLabel retry = new LinkLabel { Text = "Try again", AutoSize = true, Visible = false, LinkColor = Accent };
        readonly CheckBox erase = new CheckBox { Text = "Erase everything first (settings, zones, Wi-Fi and calibration)", AutoSize = true };
        readonly Button install = new Button { Text = "Install", Size = new Size(150, 42), FlatStyle = FlatStyle.Flat, BackColor = Accent, ForeColor = Color.White };
        readonly ProgressBar bar = new ProgressBar { Dock = DockStyle.Fill, Height = 14, Visible = false, Margin = new Padding(3, 4, 3, 4) };
        readonly LinkLabel details = new LinkLabel { Text = "Show details", AutoSize = true, LinkColor = Soft };
        readonly TextBox log = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Dock = DockStyle.Fill, Visible = false, Font = new Font("Consolas", 8.5f) };
        readonly Timer look = new Timer { Interval = 1500 };

        Firmware firmware;
        string missingDriver;
        bool busy, looking, emulated;

        static Label Note() => new Label { AutoSize = true, ForeColor = Soft, MaximumSize = new Size(560, 0), Margin = new Padding(3, 3, 3, 6) };
        static Label Heading(string text) => new Label { Text = text, AutoSize = true, Font = new Font("Segoe UI Semibold", 11f), ForeColor = Dark, Margin = new Padding(3, 12, 3, 3) };

        MainForm(bool preview)
        {
            Text = "Heartbeat Sensor Flasher";
            Font = new Font("Segoe UI", 10f);
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = new Size(620, 500);
            MinimumSize = new Size(560, 500);
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Color.White;

            var top = new Label { Text = "Heartbeat Sensor Flasher", Dock = DockStyle.Top, Height = 58, BackColor = Dark, ForeColor = Color.White, Font = new Font("Segoe UI Semibold", 15f), TextAlign = ContentAlignment.MiddleLeft, Padding = new Padding(20, 0, 0, 0) };
            var grid = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, Padding = new Padding(20, 4, 20, 12) };
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            install.FlatAppearance.BorderSize = 0;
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
            AcceptButton = install;

            install.Click += (s, e) => Install();
            boards.SelectedIndexChanged += (s, e) => UpdateControls();
            retry.LinkClicked += (s, e) => GetFirmware();
            driver.LinkClicked += (s, e) => { if (missingDriver != null) Process.Start(Board.DriverPage(missingDriver)); };
            details.LinkClicked += (s, e) => { log.Visible = !log.Visible; details.Text = log.Visible ? "Hide details" : "Show details"; };
            look.Tick += (s, e) => FindBoards();
            FormClosing += (s, e) =>
            {
                if (!busy) return;
                e.Cancel = true;
                MessageBox.Show(this, "It's still installing. Wait for it to finish: it takes about a minute.", Text);
            };
            if (!preview) Load += (s, e) => { GetFirmware(); FindBoards(); look.Start(); };
            UpdateControls();
        }

        public MainForm() : this(false) { }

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
                e => { looking = false; AddLog("Looking for boards: " + e.Message); look.Stop(); boardNote.Text = "Windows couldn't list its USB devices. Close this and open it again."; });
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
            firmwareNote.ForeColor = Soft;
            firmwareNote.Text = "Looking for the newest version on GitHub...";
            InBackground(() => Firmware.Newest(null), ShowFirmware, e =>
            {
                AddLog(e.ToString());
                firmwareNote.ForeColor = Bad;
                firmwareNote.Text = e is Problem ? e.Message : "Couldn't get the firmware: " + e.Message;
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
            boards.Enabled = erase.Enabled = !busy;
            install.Enabled = !busy && firmware != null && board != null;
            install.BackColor = install.Enabled ? Accent : Color.FromArgb(170, 180, 188);
        }

        void Install()
        {
            var board = (Board)boards.SelectedItem;
            bool keep = !erase.Checked;
            if (!keep && MessageBox.Show(this, "This erases the settings, zones, Wi-Fi password and calibration on the sensor. Go on?", Text,
                MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            busy = true;
            status.ForeColor = Soft;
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
                status.ForeColor = Bad;
                status.Text = e is Problem ? e.Message : "It didn't work: " + e.Message;
            });
        }

        void ShowProgress(string what, int percent)
        {
            status.Text = percent < 0 ? what : what + " " + percent + "%";
            bar.Style = percent < 0 ? ProgressBarStyle.Marquee : ProgressBarStyle.Continuous;
            if (percent >= 0) bar.Value = percent;
        }

        void Finished(Firmware f)
        {
            busy = bar.Visible = false;
            status.ForeColor = Good;
            status.Text = "Done. Version " + f.Version + " is on the sensor, and it's starting now.";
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
                    w.ShowFirmware(f); w.ShowBoards(board, null); w.status.ForeColor = Bad;
                    w.status.Text = "The board didn't answer. Hold its BOOT button (on the back), click Install, and let go once it starts installing.";
                },
            };
            foreach (var state in states)
                using (var w = new MainForm(true))
                {
                    w.Show();
                    state.Value(w);
                    w.UpdateControls();
                    w.PerformLayout();
                    Application.DoEvents();
                    w.SavePicture(Path.Combine(folder, state.Key + ".png"));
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
            using (var w = new MainForm(true) { emulated = true })
            using (var watch = new Timer { Interval = 500 })
            {
                bool half = false;
                w.Load += (s, e) => { w.GetFirmware(); w.ShowBoards(new List<Board> { new Board { Port = port, Name = port, Likely = true } }, null); watch.Start(); };
                watch.Tick += (s, e) =>
                {
                    if (w.busy)
                    {
                        if (!half && w.bar.Value > 50) { half = true; w.SavePicture(Path.Combine(folder, "real-half-way.png")); }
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
                return half && w.status.ForeColor == Good ? 0 : 1;
            }
        }
    }
}
