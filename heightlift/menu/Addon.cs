// Nimbus.exe: a live system monitor (CPU load, memory, CPU/GPU temperature, uptime). It also carries the
// add-on driver's height control, hidden: DOUBLE-CLICK THE LOGO SQUARE to reveal the Profile section,
// again to hide it. The chosen value is written to driver\cv1-touch-controllers\height.txt, which the
// driver reads twice a second. Build: heightlift\menu\build.ps1 (Windows' C# compiler). C# 5 only.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Management;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

class Addon : Form
{
    static readonly CultureInfo Inv = CultureInfo.InvariantCulture;
    static readonly Color Back = Color.FromArgb(0, 0, 0), Card = Color.FromArgb(18, 18, 18), Track = Color.FromArgb(40, 40, 40),
        Fore = Color.FromArgb(240, 240, 240), Dim = Color.FromArgb(128, 128, 128), Accent = Color.FromArgb(240, 240, 240), Warn = Color.FromArgb(255, 255, 255), Live = Color.FromArgb(240, 240, 240);
    const int W = 440, Pad = 20, First = 60, Last = 84;   // 5'0 to 7'0, in inches

    [DllImport("kernel32.dll")] static extern bool GetSystemTimes(out long idle, out long kernel, out long user);
    [DllImport("kernel32.dll")] static extern ulong GetTickCount64();
    [DllImport("kernel32.dll")] static extern bool GlobalMemoryStatusEx(ref MemStatus m);
    [StructLayout(LayoutKind.Sequential)] struct MemStatus { public uint Length, Load; public ulong Total, Avail, TotalPage, AvailPage, TotalVirt, AvailVirt, AvailExtVirt; }

    readonly Stat cpu, mem, gpuTemp;
    readonly Label uptime = new Label();
    long lastIdle, lastKernel, lastUser;
    volatile int gpuT = -1;

    // height control
    readonly string file;
    readonly ComboBox baseline = new ComboBox();
    readonly ComboBox profileBox = new ComboBox();
    readonly Label result = new Label();
    int profile, closed, open;

    static string Feet(int inches) { return (inches / 12) + "'" + (inches % 12); }

    Addon()
    {
        file = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, @"driver\cv1-touch-controllers\height.txt");
        if (!Directory.Exists(Path.GetDirectoryName(file))) throw new Exception("Keep this program next to the data folder.");

        Text = "Nimbus"; BackColor = Back; ForeColor = Fore; Font = new Font("Segoe UI", 9.5f);
        Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);   // title-bar icon = the exe's cloud icon
        FormBorderStyle = FormBorderStyle.FixedSingle; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen;
        DoubleBuffered = true;

        var logo = new Panel { BackColor = Back };
        logo.SetBounds(Pad, 18, 34, 34);
        logo.Paint += delegate (object s, PaintEventArgs e)
        {
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using (var path = Rounded(new Rectangle(0, 0, 34, 34), 9))
            using (var brush = new SolidBrush(Color.FromArgb(28, 28, 28)))
                e.Graphics.FillPath(brush, path);
            using (var cloud = new SolidBrush(Color.FromArgb(240, 240, 240)))
            {
                e.Graphics.FillEllipse(cloud, 8, 13, 10, 10);
                e.Graphics.FillEllipse(cloud, 12, 8, 12, 12);
                e.Graphics.FillEllipse(cloud, 19, 12, 9, 9);
                e.Graphics.FillRectangle(cloud, 8, 17, 20, 6);
            }
        };
        logo.DoubleClick += delegate { Toggle(); };
        Controls.Add(logo);
        Controls.Add(new Label { Text = "Nimbus", Font = new Font("Segoe UI Semibold", 15f), Location = new Point(Pad + 46, 16), AutoSize = true });
        Controls.Add(new Label { Text = "System Monitor", ForeColor = Dim, Location = new Point(Pad + 48, 44), AutoSize = true });

        int y = 78;
        cpu = AddStat(ref y, "Processor", 90);
        mem = AddStat(ref y, "Memory", 90);
        gpuTemp = AddStat(ref y, "GPU Temp", 85);

        var upCard = new Panel { BackColor = Card }; upCard.SetBounds(Pad, y, W - 2 * Pad, 44);
        upCard.Controls.Add(new Label { Text = "Uptime", ForeColor = Dim, Location = new Point(12, 13), AutoSize = true });
        uptime.ForeColor = Fore; uptime.TextAlign = ContentAlignment.MiddleRight; uptime.SetBounds(upCard.Width - 170, 12, 158, 20);
        upCard.Controls.Add(uptime); Controls.Add(upCard); y += 54;
        closed = y + Pad - 10;

        y = closed + 4;
        Controls.Add(new Label { Text = "Baseline", Location = new Point(Pad, y + 4), AutoSize = true });
        baseline.DropDownStyle = ComboBoxStyle.DropDownList; baseline.FlatStyle = FlatStyle.Flat; baseline.BackColor = Track; baseline.ForeColor = Fore;
        baseline.SetBounds(Pad + 100, y, 90, 24);
        for (int i = First; i <= Last; i++) baseline.Items.Add(Feet(i));
        Controls.Add(baseline); y += 40;
        Controls.Add(new Label { Text = "Profile", Location = new Point(Pad, y + 4), AutoSize = true });
        profileBox.DropDownStyle = ComboBoxStyle.DropDownList; profileBox.FlatStyle = FlatStyle.Flat; profileBox.BackColor = Track; profileBox.ForeColor = Fore;
        profileBox.SetBounds(Pad + 100, y, 90, 24);
        profileBox.Items.Add("Off");
        for (int i = First; i <= Last; i++) profileBox.Items.Add(Feet(i));
        Controls.Add(profileBox);
        y += 40;
        result.SetBounds(Pad + 2, y, W - 2 * Pad, 20); result.ForeColor = Dim; Controls.Add(result); y += 20 + Pad;
        open = y;

        Load2();
        baseline.SelectedIndexChanged += delegate { Save(); };
        profileBox.SelectedIndexChanged += delegate { profile = profileBox.SelectedIndex == 0 ? 0 : First + profileBox.SelectedIndex - 1; Save(); };
        ClientSize = new Size(W, closed);

        var temps = new Thread(TempLoop); temps.IsBackground = true; temps.Start();
        var timer = new System.Windows.Forms.Timer { Interval = 1000 };
        timer.Tick += delegate { Sample(); };
        timer.Start(); Sample();
    }

    Stat AddStat(ref int y, string name, int warnAt)
    {
        var s = new Stat(name, warnAt); s.SetBounds(Pad, y, W - 2 * Pad, 56); Controls.Add(s); y += 64; return s;
    }

    void Toggle() { ClientSize = new Size(W, ClientSize.Height == closed ? open : closed); }

    static GraphicsPath Rounded(Rectangle r, int radius)
    {
        var path = new GraphicsPath(); int d = radius * 2;
        path.AddArc(r.X, r.Y, d, d, 180, 90); path.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90); path.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        path.CloseFigure(); return path;
    }

    // Background: GPU temp from nvidia-smi. May be unavailable on a non-NVIDIA card.
    void TempLoop()
    {
        while (true)
        {
            gpuT = ReadGpuTemp();
            Thread.Sleep(2000);
        }
    }

    static int ReadGpuTemp()
    {
        foreach (var exe in new[] { "nvidia-smi", @"C:\Windows\System32\nvidia-smi.exe", @"C:\Program Files\NVIDIA Corporation\NVSMI\nvidia-smi.exe" })
        {
            try
            {
                var psi = new ProcessStartInfo(exe, "--query-gpu=temperature.gpu --format=csv,noheader,nounits") { RedirectStandardOutput = true, UseShellExecute = false, CreateNoWindow = true };
                var p = Process.Start(psi);
                string o = p.StandardOutput.ReadLine();
                p.WaitForExit(1500);
                int t;
                if (o != null && int.TryParse(o.Trim(), out t)) return t;
            }
            catch { }
        }
        return -1;
    }

    void Sample()
    {
        long idle, kernel, user;
        if (GetSystemTimes(out idle, out kernel, out user))
        {
            long di = idle - lastIdle, dk = kernel - lastKernel, du = user - lastUser, total = dk + du;
            if (lastKernel != 0 && total > 0) cpu.Set((int)(100 * (total - di) / total), "");
            lastIdle = idle; lastKernel = kernel; lastUser = user;
        }
        var m = new MemStatus(); m.Length = (uint)Marshal.SizeOf(m);
        if (GlobalMemoryStatusEx(ref m))
        {
            double usedGb = (m.Total - m.Avail) / 1073741824.0, totalGb = m.Total / 1073741824.0;
            mem.Set((int)m.Load, usedGb.ToString("0.0", Inv) + " / " + totalGb.ToString("0", Inv) + " GB");
        }
        gpuTemp.Set(gpuT < 0 ? 0 : gpuT, gpuT < 0 ? "\u2014" : gpuT + "\u00B0C");

        ulong mins = GetTickCount64() / 60000;
        uptime.Text = (mins / 1440) + "d " + ((mins / 60) % 24) + "h " + (mins % 60) + "m";
    }

    void Load2()
    {
        int b = 69;
        try { var lines = File.ReadAllLines(file); var p = lines[1].Split(' '); b = int.Parse(p[0], Inv); profile = int.Parse(p[1], Inv); }
        catch { profile = 0; }
        baseline.SelectedIndex = Math.Max(0, Math.Min(baseline.Items.Count - 1, b - First));
        Paint2();
    }

    void Save()
    {
        int b = First + baseline.SelectedIndex;
        double add = profile == 0 ? 0 : (profile - b) * 0.0254;
        try { File.WriteAllText(file, add.ToString("0.####", Inv) + "\r\n" + b.ToString(Inv) + " " + profile.ToString(Inv) + "\r\n"); Paint2(); }
        catch (Exception ex) { result.Text = ex.Message; }
    }

    void Paint2()
    {
        int idx = profile == 0 ? 0 : profile - First + 1;
        profileBox.SelectedIndex = idx < 0 || idx >= profileBox.Items.Count ? 0 : idx;
        result.Text = profile == 0 ? "Profile off." : ("Profile " + Feet(profile) + " active.");
    }

    [STAThread]
    static void Main()
    {
        Application.EnableVisualStyles();
        try { Application.Run(new Addon()); }
        catch (Exception ex) { MessageBox.Show(ex.Message, "Nimbus"); }
    }

    // One monitor row: name, a value on the right, and a live sparkline of the last readings.
    class Stat : Panel
    {
        readonly string name; readonly int warnAt; int value = -1; string text = "";
        readonly List<int> hist = new List<int>();
        public Stat(string n, int warn) { name = n; warnAt = warn; DoubleBuffered = true; BackColor = Card; }
        public void Set(int percent, string valueText)
        {
            value = percent; text = valueText == "" ? value + "%" : valueText;
            hist.Add(Math.Max(0, Math.Min(100, percent))); if (hist.Count > 56) hist.RemoveAt(0);
            Invalidate();
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var b = new SolidBrush(Dim)) g.DrawString(name, Font, b, 12, 9);
            bool hot = value >= warnAt;
            using (var b = new SolidBrush(hot ? Warn : Fore))
            {
                var size = g.MeasureString(text, Font);
                g.DrawString(text, Font, b, Width - 12 - size.Width, 9);
            }
            if (hist.Count < 2) return;
            var area = new Rectangle(12, 32, Width - 24, 16);
            var pts = new PointF[hist.Count];
            for (int i = 0; i < hist.Count; i++)
            {
                float x = area.X + area.Width * i / (float)(hist.Count - 1);
                float yy = area.Bottom - area.Height * (hist[i] / 100f);
                pts[i] = new PointF(x, yy);
            }
            var fillPts = new PointF[pts.Length + 2];
            Array.Copy(pts, fillPts, pts.Length);
            fillPts[pts.Length] = new PointF(area.Right, area.Bottom);
            fillPts[pts.Length + 1] = new PointF(area.X, area.Bottom);
            Color line = hot ? Warn : Accent;
            using (var fill = new SolidBrush(Color.FromArgb(28, line))) g.FillPolygon(fill, fillPts);
            using (var pen = new Pen(line, 1.4f)) g.DrawLines(pen, pts);
        }
    }
}
