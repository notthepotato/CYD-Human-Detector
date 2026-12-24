using System;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using Microsoft.Win32;

namespace HeartbeatFlasher
{
    /// <summary>The window's colors, light and dark. It follows Windows until it's switched in the window.</summary>
    class Theme
    {
        public bool IsDark;
        public Color Back, Field, Text, Soft, Link, Good, Bad, Button, ButtonOff, ButtonOffText, Line;

        public static readonly Theme Light = new Theme
        {
            Back = Color.White, Field = Color.White, Text = Color.FromArgb(20, 26, 34), Soft = Color.FromArgb(95, 105, 118),
            Link = Color.FromArgb(0, 122, 135), Good = Color.FromArgb(22, 120, 60), Bad = Color.FromArgb(176, 50, 30),
            Button = Color.FromArgb(0, 122, 135), ButtonOff = Color.FromArgb(215, 220, 225), ButtonOffText = Color.FromArgb(110, 120, 130),
            Line = Color.FromArgb(205, 211, 217),
        };
        public static readonly Theme Dark = new Theme
        {
            IsDark = true,
            Back = Color.FromArgb(28, 33, 40), Field = Color.FromArgb(40, 47, 56), Text = Color.FromArgb(232, 236, 240), Soft = Color.FromArgb(160, 170, 182),
            Link = Color.FromArgb(77, 208, 225), Good = Color.FromArgb(102, 210, 140), Bad = Color.FromArgb(255, 140, 120),
            Button = Color.FromArgb(0, 128, 142), ButtonOff = Color.FromArgb(48, 56, 66), ButtonOffText = Color.FromArgb(130, 140, 152),
            Line = Color.FromArgb(70, 80, 92),
        };

        static string File => Path.Combine(Downloads.Folder, "theme.txt");

        /// <summary>What was chosen in the window before, or else what Windows uses for its apps.</summary>
        public static Theme Start()
        {
            try
            {
                if (System.IO.File.Exists(File)) return System.IO.File.ReadAllText(File).Trim() == "dark" ? Dark : Light;
                using (var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize"))
                    return key?.GetValue("AppsUseLightTheme") is int light && light == 0 ? Dark : Light;
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is System.Security.SecurityException) { return Light; }
        }

        public void Remember()
        {
            try { Directory.CreateDirectory(Downloads.Folder); System.IO.File.WriteAllText(File, IsDark ? "dark" : "light"); }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }
        }

        [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr window, int what, ref int value, int size);
        [DllImport("uxtheme.dll", CharSet = CharSet.Unicode)] static extern int SetWindowTheme(IntPtr window, string app, string ids);

        /// <summary>The parts Windows draws. An older Windows 10 leaves them light.</summary>
        public void TitleBar(Form f) { int on = IsDark ? 1 : 0; DwmSetWindowAttribute(f.Handle, 20, ref on, 4); }
        public void ScrollBars(Control c) => SetWindowTheme(c.Handle, IsDark ? "DarkMode_Explorer" : "Explorer", null);
    }

    /// <summary>Progress, in the window's own colors. Value -1: busy, no telling how long.</summary>
    class Bar : Control
    {
        readonly Timer move = new Timer { Interval = 30 };
        int value, at;
        public Color Line;

        public Bar()
        {
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint | ControlStyles.ResizeRedraw, true);
            move.Tick += (s, e) => { at = (at + 2) % 130; Invalidate(); };
        }

        public int Value
        {
            get => value;
            set { this.value = value; move.Enabled = value < 0 && Visible; Invalidate(); }
        }

        protected override void OnVisibleChanged(EventArgs e) { base.OnVisibleChanged(e); move.Enabled = value < 0 && Visible; }
        protected override void Dispose(bool disposing) { if (disposing) move.Dispose(); base.Dispose(disposing); }

        protected override void OnPaint(PaintEventArgs e)
        {
            int from = value < 0 ? at - 30 : 0, to = value < 0 ? at : value;
            using (var line = new SolidBrush(Line)) e.Graphics.FillRectangle(line, ClientRectangle);
            using (var fill = new SolidBrush(ForeColor)) e.Graphics.FillRectangle(fill, Width * from / 100, 0, Width * (to - from) / 100, Height);
        }
    }

    /// <summary>A button in just the colors it's given: Windows writes a disabled one in black, dark or not.</summary>
    class PlainButton : Button
    {
        bool over;
        protected override void OnMouseEnter(EventArgs e) { over = true; base.OnMouseEnter(e); Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { over = false; base.OnMouseLeave(e); Invalidate(); }

        protected override void OnPaint(PaintEventArgs e)
        {
            using (var b = new SolidBrush(over && Enabled ? ControlPaint.Light(BackColor, 0.2f) : BackColor)) e.Graphics.FillRectangle(b, ClientRectangle);
            TextRenderer.DrawText(e.Graphics, Text, Font, ClientRectangle, ForeColor, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
            if (Focused && ShowFocusCues) ControlPaint.DrawFocusRectangle(e.Graphics, Rectangle.Inflate(ClientRectangle, -4, -4), ForeColor, BackColor);
        }
    }

    /// <summary>A list to pick from that can be dark: Windows draws its own one light.</summary>
    class Picker : ComboBox
    {
        public Color Line, Soft;

        public Picker()
        {
            DropDownStyle = ComboBoxStyle.DropDownList;
            FlatStyle = FlatStyle.Flat;
            DrawMode = DrawMode.OwnerDrawFixed;
        }

        protected override void OnDrawItem(DrawItemEventArgs e)
        {
            bool marked = (e.State & DrawItemState.Selected) != 0 && (e.State & DrawItemState.ComboBoxEdit) == 0;
            using (var b = new SolidBrush(marked ? Line : BackColor)) e.Graphics.FillRectangle(b, e.Bounds);
            if (e.Index >= 0) TextRenderer.DrawText(e.Graphics, GetItemText(Items[e.Index]), Font, e.Bounds, ForeColor, TextFormatFlags.Left | TextFormatFlags.VerticalCenter);
        }

        protected override void WndProc(ref Message m)
        {
            base.WndProc(ref m);
            if (m.Msg != 0x000F && m.Msg != 0x0317 && m.Msg != 0x0318) return;       // painted (0x0317 and 0x0318: for a picture)
            using (var g = m.Msg == 0x000F ? Graphics.FromHwnd(Handle) : Graphics.FromHdc(m.WParam)) Draw(g);
        }

        void Draw(Graphics g)
        {
            using (var b = new SolidBrush(BackColor)) g.FillRectangle(b, ClientRectangle);
            using (var p = new Pen(Focused && Enabled ? Soft : Line)) g.DrawRectangle(p, 0, 0, Width - 1, Height - 1);
            var text = new Rectangle(4, 0, Width - Height - 4, Height);
            if (SelectedIndex >= 0) TextRenderer.DrawText(g, GetItemText(SelectedItem), Font, text, Enabled ? ForeColor : Soft, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
            int x = Width - Height / 2 - 2, y = Height / 2, r = Math.Max(3, Height / 7);
            g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
            using (var p = new Pen(Soft, 1.6f)) g.DrawLines(p, new[] { new Point(x - r, y - r / 2), new Point(x, y + r / 2 + 1), new Point(x + r, y - r / 2) });
        }
    }
}
