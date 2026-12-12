// CV1 Direct menu (built a second time with /define:DISPLAY as CV1Display.exe: only the screen, view and lens settings): driver on/off, refresh rate, view size and controller options in one black window.
// Pick choices, press Apply: it runs the same scripts as before (switch.ps1, rate.ps1, widen.ps1)
// and edits steamvr.vrsettings. Build: cv1direct\menu\build.ps1 (Windows' own C# compiler). C# 5 syntax only.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;

static class Theme
{
    public static readonly Color Back = Color.FromArgb(18, 18, 18);
    public static readonly Color Side = Color.FromArgb(23, 23, 23);
    public static readonly Color Card = Color.FromArgb(33, 33, 33);
    public static readonly Color Edge = Color.FromArgb(63, 63, 63);
    public static readonly Color Cell = Color.FromArgb(23, 23, 23);
    public static readonly Color Hover = Color.FromArgb(67, 67, 67);
    public static readonly Color Text = Color.FromArgb(238, 238, 238);
    public static readonly Color Dim = Color.FromArgb(185, 185, 185);
    public static readonly Color Faint = Color.FromArgb(126, 126, 126);
    public static readonly Color Blue = Color.FromArgb(128, 128, 128);   // icon glow
    public static readonly Color On = Color.FromArgb(163, 163, 163);
    public static readonly Color Accent = Color.FromArgb(98, 98, 98);    // violet to cyan: chosen things, sliders, Apply
    public static Brush Glow(Rectangle r) { return new SolidBrush(Accent); }   // flat accent: chosen things, sliders, Apply
    public static readonly Font Symbol = new Font("Segoe MDL2 Assets", 12f * Menu.K);
    public static readonly Font Body = new Font("Segoe UI", 10.25f * Menu.K);
    public static readonly Font Choice = new Font("Segoe UI", 9.25f * Menu.K);
    public static readonly Font Small = new Font("Segoe UI Semibold", 8.5f * Menu.K);
    public const int Radius = 8;
    public static readonly Font AppTitle = new Font("Segoe UI Semibold", 19f * Menu.K);
    public static readonly Font Section = new Font("Segoe UI Semibold", 12.5f * Menu.K);
    public static readonly Font Title = new Font("Segoe UI Semibold", 17f * Menu.K);
    public static readonly Font Big = new Font("Segoe UI Semibold", 11f * Menu.K);
    public static GraphicsPath Round(Rectangle r, int rad)
    {
        var p = new GraphicsPath(); int d = rad * 2;
        p.AddArc(r.X, r.Y, d, d, 180, 90); p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90); p.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        p.CloseFigure(); return p;
    }
}

// A row of choices, all visible; the chosen one is white. Saved = what is applied now.
class Choices : Control
{
    readonly string[] names; int hover = -1;
    public readonly string[] Values; public int Index, Saved;
    // Reapply: clicking any choice, even the current one, counts as a change (refresh rate must be
    // applied again after the headset was unplugged or the PC restarted).
    public bool Reapply, Touched;
    public event EventHandler Changed;
    public Choices(string[] values, string[] names)
    {
        Values = values; this.names = names;
        DoubleBuffered = true; Height = 32; Cursor = Cursors.Hand;
        SetStyle(ControlStyles.SupportsTransparentBackColor, true);
    }
    public string Value { get { return Values[Index]; } }
    public bool Dirty { get { return Index != Saved || (Reapply && Touched); } }
    // Picks the choice nearest to a stored number, so 1 and "1.0" both match "Normal".
    public void Load(double v)
    {
        int best = 0;
        for (int i = 1; i < Values.Length; i++)
            if (Math.Abs(N(Values[i]) - v) < Math.Abs(N(Values[best]) - v)) best = i;
        Index = Saved = best; Touched = false; Invalidate();
    }
    static double N(string s) { return double.Parse(s, CultureInfo.InvariantCulture); }
    // Cols > 0 wraps the choices into rows of that many (the refresh rates no longer fit one row).
    public int Cols;
    int C { get { return Cols > 0 ? Cols : names.Length; } }
    int R { get { return (names.Length + C - 1) / C; } }
    Rectangle Cell(int i) { int c = i % C, r = i / C, h = Height / R; return new Rectangle(c * Width / C, r * h, (c + 1) * Width / C - c * Width / C, h); }
    // Slider: the choices become one track with a thumb; the label of the current choice sits on the right.
    public bool Slider;
    const int SliderLabelW = 56;
    int At(int x, int y)
    {
        if (Slider) return Math.Max(0, Math.Min(names.Length - 1, (int)Math.Round((x - 10) * (names.Length - 1) / (double)Math.Max(1, Width - SliderLabelW - 20))));
        int c = Math.Max(0, Math.Min(C - 1, x * C / Math.Max(1, Width))), r = Math.Max(0, Math.Min(R - 1, y * R / Math.Max(1, Height)));
        return Math.Min(names.Length - 1, r * C + c);
    }
    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (Slider && e.Button == MouseButtons.Left) { OnMouseDown(e); return; } // drag the thumb
        int h = At(e.X, e.Y); if (h != hover) { hover = h; Invalidate(); }
    }
    protected override void OnMouseLeave(EventArgs e) { hover = -1; Invalidate(); }
    protected override void OnMouseDown(MouseEventArgs e)
    {
        if (!Enabled) return;
        Index = At(e.X, e.Y); Touched = true; Invalidate();
        if (Changed != null) Changed(this, EventArgs.Empty);
    }
    protected override void OnEnabledChanged(EventArgs e) { base.OnEnabledChanged(e); /* base tells Windows; without it clicks never arrive */ Invalidate(); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias; g.Clear(Parent != null ? Parent.BackColor : Theme.Back);
        if (!Slider) using (var path = Theme.Round(new Rectangle(0, 0, Width - 1, Height - 1), Theme.Radius))
        using (var b = new SolidBrush(Theme.Cell)) g.FillPath(b, path);
        if (Slider)
        {
            int x0 = 10, x1 = Width - SliderLabelW - 10, mid = Height / 2;
            int tx = x0 + (x1 - x0) * Index / Math.Max(1, names.Length - 1);
            using (var p = new Pen(Theme.Hover, 5) { StartCap = LineCap.Round, EndCap = LineCap.Round }) g.DrawLine(p, x0, mid, x1, mid);
            using (var br = Theme.Glow(new Rectangle(x0, mid - 4, x1 - x0, 8))) using (var p = new Pen(br, 5) { StartCap = LineCap.Round, EndCap = LineCap.Round }) g.DrawLine(p, x0, mid, Math.Max(x0 + 1, tx), mid);
            using (var b = new SolidBrush(Enabled ? Theme.Text : Theme.Dim)) g.FillEllipse(b, tx - 6, mid - 6, 12, 12);
            TextRenderer.DrawText(g, names[Index], Theme.Choice, new Rectangle(x1, 0, SliderLabelW + 10, Height), Enabled ? Theme.Text : Theme.Faint,
                TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter);
            return;
        }
        for (int i = 0; i < names.Length; i++)
        {
            var r = Cell(i);
            if (i == Index || i == hover)
            {
                var inner = Rectangle.Inflate(r, -3, -3);
                using (var path = Theme.Round(inner, Theme.Radius))
                using (var b = i != Index ? new SolidBrush(Theme.Hover) : Enabled ? Theme.Glow(inner) : new SolidBrush(Theme.Faint)) g.FillPath(b, path);
            }
            TextRenderer.DrawText(g, names[i], Theme.Choice, r, i == Index ? Color.White : (Enabled ? (i == hover ? Theme.Text : Theme.Dim) : Theme.Faint),
                TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter | TextFormatFlags.EndEllipsis);
        }
    }
}

// Rounded button; Filled = the main action.
class Button2 : Control
{
    bool hover; public bool Filled;
    public Button2(string text, EventHandler click) { Text = text; DoubleBuffered = true; Height = 40; Cursor = Cursors.Hand; Click += click; }
    protected override void OnMouseEnter(EventArgs e) { hover = true; Invalidate(); }
    protected override void OnMouseLeave(EventArgs e) { hover = false; Invalidate(); }
    protected override void OnTextChanged(EventArgs e) { Invalidate(); }
    protected override void OnEnabledChanged(EventArgs e) { base.OnEnabledChanged(e); /* base tells Windows; without it clicks never arrive */ Cursor = Enabled ? Cursors.Hand : Cursors.Default; Invalidate(); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias; g.Clear(Parent != null ? Parent.BackColor : Theme.Back);
        var r = new Rectangle(0, 0, Width - 1, Height - 1);
        using (var path = Theme.Round(r, Theme.Radius))
        {
            using (var b = Enabled && Filled ? Theme.Glow(r) : new SolidBrush(Enabled && hover ? Theme.Hover : Theme.Cell)) g.FillPath(b, path);
            if (Enabled && Filled && hover) using (var b = new SolidBrush(Color.FromArgb(40, Color.White))) g.FillPath(b, path);
            if (!Filled) using (var p = new Pen(Theme.Edge)) g.DrawPath(p, path);
        }
        TextRenderer.DrawText(g, Text, Filled ? Theme.Big : Theme.Choice, r, !Enabled ? Theme.Faint : Color.White,
            TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter);
    }
}

// On/off switch.
class Switch : Control
{
    public bool On;
    public Switch(EventHandler click) { DoubleBuffered = true; Size = new Size(46, 26); Cursor = Cursors.Hand; Click += click; }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias; g.Clear(Theme.Back);
        using (var path = Theme.Round(new Rectangle(0, 0, Width - 1, Height - 1), (Height - 1) / 2))
        using (var b = new SolidBrush(On ? Theme.On : Theme.Faint)) g.FillPath(b, path);
        int d = Height - 6, x = On ? Width - d - 3 : 3;
        using (var b = new SolidBrush(Color.White)) g.FillEllipse(b, x, 3, d, d);
    }
}

// Small round "i": pointing at it (or clicking) shows a plain-words explanation in a dark bubble.
class Info : Control
{
    static readonly ToolTip tip = MakeTip();
    bool hover;
    static ToolTip MakeTip()
    {
        var t = new ToolTip { ShowAlways = true, OwnerDraw = true, InitialDelay = 80, AutoPopDelay = 30000, ReshowDelay = 50, UseFading = false, UseAnimation = false };
        t.Popup += (s, e) => { var sz = TextRenderer.MeasureText(t.GetToolTip(e.AssociatedControl), Theme.Choice, new Size(300, 0), TextFormatFlags.WordBreak); e.ToolTipSize = new Size(sz.Width + 24, sz.Height + 18); };
        t.Draw += (s, e) =>
        {
            e.Graphics.Clear(Theme.Hover);
            using (var p = new Pen(Theme.Faint)) e.Graphics.DrawRectangle(p, 0, 0, e.Bounds.Width - 1, e.Bounds.Height - 1);
            TextRenderer.DrawText(e.Graphics, e.ToolTipText, Theme.Choice, Rectangle.Inflate(e.Bounds, -12, -9), Theme.Text, TextFormatFlags.WordBreak);
        };
        return t;
    }
    public Info(string text)
    {
        DoubleBuffered = true; Size = new Size(18, 18); Cursor = Cursors.Help;
        tip.SetToolTip(this, text);
        MouseEnter += delegate { tip.Show(text, this, Width + 4, 0, 30000); };
        MouseLeave += delegate { tip.Hide(this); };
        Click += delegate { tip.Show(text, this, Width + 4, 0, 30000); };
    }
    protected override void OnMouseEnter(EventArgs e) { hover = true; Invalidate(); }
    protected override void OnMouseLeave(EventArgs e) { hover = false; Invalidate(); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias; g.Clear(Parent != null ? Parent.BackColor : Theme.Back);
        using (var p = new Pen(hover ? Theme.Text : Theme.Faint, 1.4f)) g.DrawEllipse(p, 1, 1, Width - 3, Height - 3);
        TextRenderer.DrawText(g, "i", Theme.Small, new Rectangle(0, 0, Width, Height - 1), hover ? Theme.Text : Theme.Dim, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
    }
}

// Neon line icons for section headers: headset, monitor, goggles. Same blue and glow as the reference icons.
class Glyph : Control
{
    readonly string kind;
    public Glyph(string kind) { this.kind = kind; DoubleBuffered = true; Size = new Size(24, 24); }
    static void RR(GraphicsPath p, float x, float y, float w, float h, float r)
    {
        float d = 2 * r;
        p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
        p.CloseFigure();
    }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias;
        g.Clear(Parent != null ? Parent.BackColor : Theme.Back);
        float s = Math.Min(Width, Height) - 4, ox = 2, oy = 2;
        using (var p = new GraphicsPath())
        {
            if (kind == "headset")
            {
                RR(p, ox + s * .08f, oy + s * .40f, s * .84f, s * .44f, s * .22f);     // visor
                p.AddArc(ox + s * .06f, oy + s * .10f, s * .88f, s * .60f, 180, 180);   // strap: dome from visor top corners over the head
            }
            else if (kind == "monitor")
            {
                RR(p, ox + s * .08f, oy + s * .12f, s * .84f, s * .58f, s * .07f);    // screen
                p.AddLine(ox + s * .50f, oy + s * .70f, ox + s * .50f, oy + s * .84f); // stand
                p.AddLine(ox + s * .30f, oy + s * .86f, ox + s * .70f, oy + s * .86f); // foot
            }
            else
            {
                RR(p, ox + s * .04f, oy + s * .36f, s * .40f, s * .32f, s * .14f);    // left lens
                RR(p, ox + s * .56f, oy + s * .36f, s * .40f, s * .32f, s * .14f);    // right lens
                p.AddBezier(ox + s * .44f, oy + s * .46f, ox + s * .47f, oy + s * .36f, ox + s * .53f, oy + s * .36f, ox + s * .56f, oy + s * .46f);
                p.AddLine(ox + s * .04f, oy + s * .46f, ox, oy + s * .40f);              // strap
                p.AddLine(ox + s * .96f, oy + s * .46f, ox + s * 1f, oy + s * .40f);
            }
            using (var pen = new Pen(Color.FromArgb(45, Color.White), 5f) { LineJoin = LineJoin.Round }) g.DrawPath(pen, p);
            using (var pen = new Pen(Color.FromArgb(120, Color.White), 2.6f) { LineJoin = LineJoin.Round }) g.DrawPath(pen, p);
            using (var pen = new Pen(Color.White, 1.5f) { LineJoin = LineJoin.Round }) g.DrawPath(pen, p);
        }
        if (kind == "headset")
        {
            // the two eyes: filled blue dots with glow
            foreach (float cx in new[] { ox + s * .32f, ox + s * .68f })
            {
                float cy = oy + s * .62f, r = s * .055f;
                using (var glow = new SolidBrush(Color.FromArgb(70, Color.White))) g.FillEllipse(glow, cx - 2.2f * r, cy - 2.2f * r, 4.4f * r, 4.4f * r);
                using (var core = new SolidBrush(Color.White)) g.FillEllipse(core, cx - r, cy - r, 2 * r, 2 * r);
            }
        }
    }
}

// Performance meter: blue gauge with needle, as in the reference.
class Gauge : Control
{
    public Gauge() { DoubleBuffered = true; Size = new Size(44, 36); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using (var arc = new Pen(Theme.Accent, 4)) { arc.StartCap = LineCap.Round; arc.EndCap = LineCap.Round; g.DrawArc(arc, 4, 6, 36, 36, 180, 180); }
        using (var needle = new Pen(Theme.Accent, 3)) { needle.EndCap = LineCap.Round; g.DrawLine(needle, 22, 26, 31, 15); }
        using (var hub = new SolidBrush(Theme.Accent)) g.FillEllipse(hub, 19, 23, 6, 6);
    }
}

class Menu : Form
{
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int value, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern uint PrivateExtractIcons(string file, int index, int cx, int cy, IntPtr[] icons, uint[] ids, uint count, uint flags);

    static readonly CultureInfo Inv = CultureInfo.InvariantCulture;
    readonly string scripts, settingsPath, vrBin, drvDir, drv;   // drv = driver name: cv1-bindings, or cv1direct on an old install
    readonly Dictionary<string, object> defaults;
    readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };

    // Refresh rates and the rate.ps1 arguments for each. Above about 92 Hz the panel's bottom rows get no signal.
    static readonly string[] RateArgs = { "-Hz 60 -Rows 1934", "-Hz 61 -Rows 1898", "-Hz 62 -Rows 1863", "-Hz 63 -Rows 1829", "-Hz 64 -Rows 1796", "-Hz 65 -Rows 1764", "-Hz 66 -Rows 1733", "-Hz 67 -Rows 1703", "-Hz 68 -Rows 1674", "-Hz 69 -Rows 1646", "-Hz 70 -Rows 1619", "-Hz 71 -Rows 1592", "-Hz 72 -Rows 1566", "-Hz 73 -Rows 1541", "-Hz 74 -Rows 1516", "-Hz 75 -Rows 1492", "-Hz 76 -Rows 1469", "-Hz 77 -Rows 1446", "-Hz 78 -Rows 1424", "-Hz 79 -Rows 1403", "-Hz 80 -Rows 1382", "-Hz 81 -Rows 1362", "-Hz 82 -Rows 1342", "-Hz 83 -Rows 1322", "-Hz 84 -Rows 1303", "-Hz 85 -Rows 1285", "-Hz 86 -Rows 1266", "-Hz 87 -Rows 1249", "-Hz 88 -Rows 1231", "-Hz 89 -Rows 1215", "-Hz 90", "-Hz 91 -FrontPorch 3 -Rows 1448 -RowShift 0", "-Hz 92 -FrontPorch 3 -Rows 1432 -RowShift 0", "-Hz 93 -FrontPorch 3 -Rows 1416 -RowShift 0", "-Hz 94 -ClockMHz 298 -FrontPorch 3 -Rows 1200 -RowShift 10", "-Hz 95 -FrontPorch 3 -Rows 1387 -RowShift 10", "-Hz 96 -FrontPorch 3 -Rows 1372 -RowShift 10", "-Hz 97 -FrontPorch 3 -Rows 1358 -RowShift 10", "-Hz 98 -FrontPorch 3 -Rows 1344 -RowShift 10", "-Hz 99 -FrontPorch 3 -Rows 1330 -RowShift 10", "-Hz 100 -FrontPorch 15 -RowShift 112", "-Hz 101 -FrontPorch 15 -Rows 1304 -RowShift 112", "-Hz 102 -FrontPorch 15 -Rows 1291 -RowShift 112", "-Hz 103 -FrontPorch 15 -Rows 1278 -RowShift 112", "-Hz 104 -FrontPorch 15 -Rows 1266 -RowShift 112", "-Hz 105 -FrontPorch 15 -RowShift 175", "-Hz 106 -FrontPorch 15 -Rows 1242 -RowShift 175", "-Hz 107 -FrontPorch 15 -Rows 1230 -RowShift 175", "-Hz 108 -FrontPorch 15 -Rows 1219 -RowShift 175", "-Hz 109 -FrontPorch 15 -Rows 1207 -RowShift 175", "-Hz 110 -ClockMHz 297.5 -FrontPorch 2 -Rows 1200 -RowShift 217", "-Hz 111 -FrontPorch 2 -Rows 1185 -RowShift 217", "-Hz 112 -FrontPorch 2 -Rows 1175 -RowShift 217", "-Hz 113 -FrontPorch 2 -Rows 1164 -RowShift 217", "-Hz 114 -FrontPorch 2 -Rows 1154 -RowShift 217", "-Hz 115 -FrontPorch 3 -Rows 1144 -RowShift 217", "-Hz 116 -FrontPorch 3 -Rows 1134 -RowShift 217", "-Hz 117 -FrontPorch 3 -Rows 1124 -RowShift 217", "-Hz 118 -FrontPorch 3 -Rows 1115 -RowShift 217", "-Hz 119 -FrontPorch 3 -Rows 1105 -RowShift 217", "-Hz 120 -ClockMHz 298 -FrontPorch 3 -Rows 1101 -RowShift 217", "-Hz 121 -FrontPorch 3 -Rows 1087 -RowShift 217", "-Hz 122 -FrontPorch 3 -Rows 1078 -RowShift 217", "-Hz 123 -FrontPorch 3 -Rows 1069 -RowShift 217", "-Hz 124 -FrontPorch 3 -Rows 1060 -RowShift 217", "-Hz 125 -FrontPorch 3 -Rows 1052 -RowShift 217", "-Hz 126 -FrontPorch 3 -Rows 1043 -RowShift 217", "-Hz 127 -FrontPorch 3 -Rows 1035 -RowShift 217", "-Hz 128 -FrontPorch 3 -Rows 1027 -RowShift 217", "-Hz 129 -FrontPorch 3 -Rows 1019 -RowShift 217", "-Hz 130 -ClockMHz 298 -FrontPorch 3 -Rows 1015 -RowShift 217", "-Hz 131 -FrontPorch 3 -Rows 1003 -RowShift 217", "-Hz 132 -FrontPorch 3 -Rows 996 -RowShift 217", "-Hz 133 -FrontPorch 3 -Rows 988 -RowShift 217", "-Hz 134 -FrontPorch 3 -Rows 981 -RowShift 217", "-Hz 135 -ClockMHz 298 -FrontPorch 3 -Rows 977 -RowShift 217", "-Hz 136 -FrontPorch 3 -Rows 966 -RowShift 217", "-Hz 137 -FrontPorch 3 -Rows 959 -RowShift 217", "-Hz 138 -FrontPorch 3 -Rows 952 -RowShift 217", "-Hz 139 -FrontPorch 3 -Rows 945 -RowShift 217", "-Hz 140 -ClockMHz 298 -FrontPorch 3 -Rows 942 -RowShift 217", "-Hz 141 -FrontPorch 3 -Rows 932 -RowShift 217", "-Hz 142 -FrontPorch 3 -Rows 925 -RowShift 217", "-Hz 143 -FrontPorch 3 -Rows 918 -RowShift 217", "-Hz 144 -ClockMHz 298 -FrontPorch 3 -Rows 916 -RowShift 217", "-Hz 145 -FrontPorch 3 -Rows 906 -RowShift 217", "-Hz 146 -FrontPorch 3 -Rows 899 -RowShift 217", "-Hz 147 -FrontPorch 3 -Rows 893 -RowShift 217", "-Hz 148 -FrontPorch 3 -Rows 887 -RowShift 217", "-Hz 149 -FrontPorch 3 -Rows 881 -RowShift 217", "-Hz 150 -FrontPorch 3 -Rows 875 -RowShift 217", "-Hz 151 -FrontPorch 3 -Rows 869 -RowShift 217", "-Hz 152 -FrontPorch 3 -Rows 864 -RowShift 217", "-Hz 153 -FrontPorch 3 -Rows 858 -RowShift 217", "-Hz 154 -FrontPorch 3 -Rows 852 -RowShift 217", "-Hz 155 -FrontPorch 3 -Rows 847 -RowShift 217", "-Hz 156 -FrontPorch 3 -Rows 841 -RowShift 217", "-Hz 157 -FrontPorch 3 -Rows 836 -RowShift 217", "-Hz 158 -FrontPorch 3 -Rows 830 -RowShift 217", "-Hz 159 -FrontPorch 3 -Rows 825 -RowShift 217", "-Hz 160 -FrontPorch 3 -Rows 820 -RowShift 217", "-Hz 161 -FrontPorch 3 -Rows 815 -RowShift 217", "-Hz 162 -FrontPorch 3 -Rows 810 -RowShift 217", "-Hz 163 -FrontPorch 3 -Rows 805 -RowShift 217", "-Hz 164 -FrontPorch 3 -Rows 800 -RowShift 217", "-Hz 165 -FrontPorch 3 -Rows 795 -RowShift 217" };
    static readonly string[] RateHints = { "Below 90 Hz: flickers.", "Below 90 Hz: flickers. Untested.", "Below 90 Hz: flickers. Untested.", "Below 90 Hz: flickers. Untested.", "Below 90 Hz: flickers. Untested.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Below 90 Hz: flickers.", "Full picture.", "Untested.", "Untested.", "Untested.", "Full picture, no line.", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Bar over the bottom 9% of the view.", "Untested.", "Untested.", "Untested.", "Untested.", "Band of about 5% low in the view, picture below it.", "Untested.", "Untested.", "Untested.", "Untested.", "Full picture with one thin line low in the view.", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (4%).", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (8%).", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (12%).", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (15%).", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (18%).", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (21%).", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (23%).", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (26%).", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (31%).", "Untested.", "Untested.", "Untested.", "Untested.", "Thin line, black strips top and bottom (33%). Highest rate." };
    // View size: degrees from straight ahead on each side (up, down, outer, inner). Stock CV1 is 42, 48, 44, 36.
    static readonly string[] FovNames = { "View up", "View down", "View outer", "View inner" };
    static readonly int[] FovMin = { 20, 20, 20, 20 }, FovMax = { 62, 68, 68, 66 };   // furthest angle any panel pixel shows (lens map); beyond it is drawn but never seen
    // The old view sizes as quick picks for the four sliders.
    static readonly int[][] FovPresets = { new[] { 42, 48, 44, 36 }, new[] { 48, 55, 51, 41 }, new[] { 52, 60, 56, 45 }, new[] { 62, 68, 56, 45 }, new[] { 62, 68, 68, 66 } };
    Choices preset;
    static double Tan(string deg) { return Math.Tan(int.Parse(deg, Inv) * Math.PI / 180); }

    readonly List<KeyValuePair<string, Choices>> options = new List<KeyValuePair<string, Choices>>();
    readonly List<Control> lockable = new List<Control>();
    Choices rate; readonly Choices[] fov = new Choices[4];
    bool FovDirty { get { return fov.Any(c => c.Dirty); } }
    Label driverText, rateHint, skipHint, status;
    Choices skipChoice; int skipRec = -1;
    Switch driver;
    Button2 apply;
    Bitmap cat, neon;   // cat: round logo from the exe icon; neon: headset without a badge, for the sidebar
    int y;
    Control host;   // the tab page, card (or the window) rows are added to
    int X0 = Pad, RowR = W - Pad;   // left edge and right edge of rows inside host
    int cardTop;
    readonly List<Label> heads = new List<Label>();   // card titles, kept above the cards after scaling
    // Laid out at 100%, then scaled by K: 1536 x 800 becomes about 1306 x 680. Three columns of cards.
#if DISPLAY
    const int Cols = 2;
#else
    const int Cols = 3;
#endif
    const int ControlHeight = 32, ControlGap = 10, CardInset = 20;
    const int SideW = 176, Pad = 24, Gap = 24, LabelW = 160, ColW = 480, W = SideW + Cols * ColW + (Cols - 1) * Gap + 2 * Pad, H = 936;
    static int S(int v) { return (int)Math.Round(v * K); }   // design units to scaled pixels
#if DISPLAY
    const string AppName = "CV1 Display";
#else
    const string AppName = "CV1 Direct";
#endif
    public const float K = 0.8f;   // overall size; fonts in Theme use it too

    Menu()
    {
        // SteamVR records where it and its settings live; Steam is not in the same place on every PC.
        var vrpaths = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"openvr\openvrpaths.vrpath");
        if (!File.Exists(vrpaths)) throw new Exception("SteamVR has never been run on this PC. Install it and start it once first.");
        var vr = Obj(json.DeserializeObject(File.ReadAllText(vrpaths)));
        settingsPath = Path.Combine(First(vr["config"]), "steamvr.vrsettings");
        vrBin = Path.Combine(First(vr["runtime"]), @"bin\win64");
        // The driver folder: next to this exe first, else wherever SteamVR has it registered, under its current
        // name (cv1-bindings) or the old one (cv1direct), so CV1Display.exe also works when sent on its own.
        var here = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "cv1direct");
        var candidates = new List<string>();
        foreach (var n in new[] { "cv1-bindings", "cv1direct" }) candidates.Add(Path.Combine(here, @"driver\" + n));
        var reg = vr.ContainsKey("external_drivers") ? vr["external_drivers"] as System.Collections.IEnumerable : null;
        if (reg != null) foreach (var o in reg) { var dir = (o as string ?? "").TrimEnd('\\'); var leaf = Path.GetFileName(dir); if (leaf == "cv1-bindings" || leaf == "cv1direct") candidates.Add(dir); }
        drvDir = candidates.FirstOrDefault(d => File.Exists(Path.Combine(d, @"resources\settings\default.vrsettings")));
        if (drvDir == null) throw new Exception("The CV1 driver is not installed on this PC. Unzip the full CV1 package and turn the driver on in CV1 Direct first.");
        drv = Path.GetFileName(drvDir);
        scripts = Path.GetDirectoryName(Path.GetDirectoryName(drvDir));
        if (!File.Exists(Path.Combine(scripts, "switch.ps1"))) throw new Exception("The CV1 driver folder is missing its scripts. Unzip the full CV1 package again.");
        defaults = Obj(Obj(json.DeserializeObject(File.ReadAllText(Path.Combine(drvDir, @"resources\settings\default.vrsettings"))))["driver_" + drv]);

        Text = AppName; BackColor = Theme.Back; ForeColor = Theme.Text; Font = Theme.Body;
        FormBorderStyle = FormBorderStyle.None; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen;
        ClientSize = new Size(W, 10);
        LoadIcon();

        // Header: cat, name, driver switch.
        y = Pad;
        var title = new Label { Text = AppName, Font = Theme.AppTitle, Location = new Point(SideW + Pad, y + 1), AutoSize = true, BackColor = Color.Transparent };
        Controls.Add(title);
        Controls.Add(new Label { Text = "Unlock the full potential of your Oculus CV1", Location = new Point(SideW + Pad, y + 43), AutoSize = true, ForeColor = Theme.Dim, BackColor = Color.Transparent });
        driver = new Switch(ToggleDriver); driver.Location = new Point(W - Pad - driver.Width, y + 12); driver.Visible = false; Controls.Add(driver);
        // Status next to the switch: "● Active" or "● Off", placed in ReadState.
        driverText = new Label { AutoSize = true, Font = Theme.Big, BackColor = Color.Transparent, Cursor = Cursors.Hand }; driverText.Padding = new Padding(S(18), 0, 0, 0);
        driverText.Paint += delegate(object sender, PaintEventArgs e) {
            int size = S(10);
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using (var dot = new SolidBrush(driver.On ? Color.FromArgb(62, 211, 126) : Color.FromArgb(244, 90, 95)))
                e.Graphics.FillEllipse(dot, 1, (driverText.Height - size) / 2, size, size);
        };
        driverText.Click += ShowDriverMenu; Controls.Add(driverText);
        // Window buttons above the status, since the Windows title bar is gone.
        WinButton("\u2013", delegate { WindowState = FormWindowState.Minimized; }, 0);
        WinButton("\u25A1", delegate { WindowState = WindowState == FormWindowState.Maximized ? FormWindowState.Normal : FormWindowState.Maximized; }, 1);
        WinButton("\u2715", delegate { Close(); }, 2);
        lockable.Add(driver);
#if DISPLAY
        driver.Visible = false;   // the display app leaves the driver switch to the main menu
#endif
        y += 64;

        for (int i = 0; i < Cols; i++) colY[i] = 176;
        // Section heading under the header rule, as in the reference.
        Controls.Add(new Label { Text = "Performance settings", Font = Theme.Title, Location = new Point(SideW + Pad, 104), AutoSize = true, BackColor = Color.Transparent });
        Controls.Add(new Label { Text = "Adjust your Rift CV1 display, Touch controllers, and tracking.", Location = new Point(SideW + Pad, 138), AutoSize = true, ForeColor = Theme.Dim, BackColor = Color.Transparent });
        host = this;

        // Column 1: the display itself.
        Card("SCREEN", 0);
        rate = Row("Refresh rate", new[] { "60", "61", "62", "63", "64", "65", "66", "67", "68", "69", "70", "71", "72", "73", "74", "75", "76", "77", "78", "79", "80", "81", "82", "83", "84", "85", "86", "87", "88", "89", "90", "91", "92", "93", "94", "95", "96", "97", "98", "99", "100", "101", "102", "103", "104", "105", "106", "107", "108", "109", "110", "111", "112", "113", "114", "115", "116", "117", "118", "119", "120", "121", "122", "123", "124", "125", "126", "127", "128", "129", "130", "131", "132", "133", "134", "135", "136", "137", "138", "139", "140", "141", "142", "143", "144", "145", "146", "147", "148", "149", "150", "151", "152", "153", "154", "155", "156", "157", "158", "159", "160", "161", "162", "163", "164", "165" }, new[] { "60", "61", "62", "63", "64", "65", "66", "67", "68", "69", "70", "71", "72", "73", "74", "75", "76", "77", "78", "79", "80", "81", "82", "83", "84", "85", "86", "87", "88", "89", "90", "91", "92", "93", "94", "95", "96", "97", "98", "99", "100", "101", "102", "103", "104", "105", "106", "107", "108", "109", "110", "111", "112", "113", "114", "115", "116", "117", "118", "119", "120", "121", "122", "123", "124", "125", "126", "127", "128", "129", "130", "131", "132", "133", "134", "135", "136", "137", "138", "139", "140", "141", "142", "143", "144", "145", "146", "147", "148", "149", "150", "151", "152", "153", "154", "155", "156", "157", "158", "159", "160", "161", "162", "163", "164", "165" },
            "How many times a second the screen updates. Higher feels smoother but needs a faster PC. Above 90 Hz the line under it says what you will see (thin lines or black strips).");
        rate.Reapply = true; rate.Slider = true;
        rateHint = Hint();
        preset = Row("FOV", new[] { "0", "1", "2", "3", "4" }, new[] { "Normal", "Medium", "Wide", "Tall", "Max" }, "Quick picks for the four sliders below.");
        preset.Changed += delegate
        {
            for (int k = 0; k < 4; k++) { fov[k].Index = FovPresets[preset.Index][k] - FovMin[k]; fov[k].Invalidate(); }
            Refresh2();
        };
        for (int k = 0; k < 4; k++)
        {
            var deg = Enumerable.Range(FovMin[k], FovMax[k] - FovMin[k] + 1).ToArray();
            fov[k] = Row(FovNames[k], deg.Select(d => d.ToString(Inv)).ToArray(), deg.Select(d => d + "\u00b0").ToArray(),
                "How far you can see on this side. Bigger shows more but makes your PC work harder. The stock CV1 view is up 42, down 48, outer 44, inner 36. Outer is toward your ears, inner toward your nose.");
            fov[k].Slider = true;
            fov[k].Changed += delegate { SyncPreset(); };
        }
        // Share of the render target the GPU skips: never-lit cells first, then the outer view inward.
        // 0 = Auto (picked by graphics card). How much is never lit depends on view size and refresh rate.
        var skipValues = new List<string>(); var skipNames = new List<string>();
        for (int p = 0; p <= 100; p++) { skipValues.Add(p.ToString(Inv)); skipNames.Add(p == 0 ? "Auto" : p + "%"); }
        Option("hidden_area_percent", "Skip edges", skipValues.ToArray(), skipNames.ToArray(),
            "Tells the game not to draw the parts the lenses hide, so it runs faster. Up to the recommended amount (shown below the slider) you lose nothing you can see. Higher starts cutting into the edge of your view. Auto picks for your graphics card. Changes apply live; restart the game to see them.");
        options[options.Count - 1].Value.Slider = true;
        skipChoice = options[options.Count - 1].Value;
        // Recommended amount: the share the lens never shows at the applied view size (see NeverLit).
        // Click to move the slider there.
        skipHint = Hint();
        skipHint.Cursor = Cursors.Hand;
        skipHint.MouseEnter += delegate { if (skipRec >= 0) skipHint.ForeColor = Theme.Text; };
        skipHint.MouseLeave += delegate { skipHint.ForeColor = Theme.Dim; };
        skipHint.Click += delegate
        {
            if (skipRec < 0 || FovDirty) return;
            skipChoice.Index = skipRec; skipChoice.Touched = true; skipChoice.Invalidate(); Refresh2();
        };
        EndCard(); Card("LENS", Cols == 2 ? 1 : 0);
        // Picture size against the lens: if a stared-at object drifts with a head turn, raise; if it drifts against it, lower.
        // 94-106 in 1% steps as a slider: 2% steps were too coarse to stop the wobble.
        var lensValues = new List<string>(); var lensNames = new List<string>();
        for (int v = 94; v <= 106; v++) { lensValues.Add(v.ToString(Inv)); lensNames.Add(v == 100 ? "Normal" : v + "%"); }
        Option("lens_scale", "Lens scale", lensValues.ToArray(), lensNames.ToArray(),
            "Stops the world wobbling when you turn your head. Stare at something and turn left and right: if it slides the same way you turn, go up 1%; if it slides the other way, go down 1%. Apply restarts SteamVR.");
        options[options.Count - 1].Value.Slider = true;
        // Lens centre, in tenths of a percent of the eye: for eyes that sit off the lens centre (IPD maxed out).
        var shiftValues = new List<string>(); var shiftNames = new List<string>();
        for (int v = -40; v <= 40; v += 2) { shiftValues.Add(v.ToString(Inv)); shiftNames.Add(v == 0 ? "Centre" : (v > 0 ? "+" : "") + (v / 10.0).ToString("0.0", Inv) + "%"); }
        Option("lens_shift_x", "Lens left/right", shiftValues.ToArray(), shiftNames.ToArray(),
            "Moves where the lens correction is centred, sideways. Helps when your eyes sit wider or narrower than the lenses (like an IPD slider at max). Plus = toward your nose. Pick the setting where the middle looks sharpest and straight lines stay straight when you turn. Apply restarts SteamVR.");
        options[options.Count - 1].Value.Slider = true;
        Option("lens_shift_y", "Lens up/down", shiftValues.ToArray(), shiftNames.ToArray(),
            "Moves where the lens correction is centred, up or down. Helps if the sharp spot sits higher or lower than your eyes. Plus = up. Apply restarts SteamVR.");
        options[options.Count - 1].Value.Slider = true;
        // Strength of the red/blue lens correction: raise it if edges show colour fringes, lower it if the fix adds its own.
        Option("color_fringe", "Colour fix", new[] { "70", "85", "100", "115", "130" }, new[] { "70%", "85%", "Normal", "115%", "130%" },
            "Removes the red and blue rainbow edges the lenses add. Raise it if you see colour fringes on bright edges; lower it if it adds fringes of its own.");
        EndCard();

#if !DISPLAY
        Card("TRACKING", 2);
        Option("predict_extra_ms", "Look-ahead", new[] { "-3.0", "0.0", "3.0", "6.0" }, new[] { "-3 ms", "Normal", "+3 ms", "+6 ms" },
            "How far ahead SteamVR guesses where your head and hands will be. More feels snappier but can overshoot on sudden stops; less feels calmer.");
        // The Oculus runtime predicts this far ahead with its own motion model (uses acceleration); SteamVR does the rest.
        Option("oculus_predict_ms", "Oculus prediction", new[] { "0", "5", "10" }, new[] { "Off", "5 ms", "10 ms" },
            "Lets the Oculus software guess your movement too, using how fast you speed up and slow down. Makes quick moves feel tighter.");
        Option("tracking_rescue", "Tracking smoothing", new[] { "0", "1" }, new[] { "Off", "On" },
            "When a controller loses tracking and comes back, it glides back into place instead of jumping.");
        EndCard();
#endif
        // Owner only: shown only on a PC whose settings already hold height_add, so a copy given to someone
        // else never has it. The names assume a real height of 5'9".
#if DISPLAY
        if (false)
#else
        if (Section(ReadVr(), "driver_" + drv).ContainsKey("height_add"))
#endif
        {
            Card("HEIGHT", 2);
            const int Lo = 60, Hi = 84;   // 5'0 to 7'0, in inches
            Func<int, string> feet = i => (i / 12) + "'" + (i % 12);
            var heights = new List<string>(); var hv = new List<string>();
            for (int i = Lo; i <= Hi; i++) { heights.Add(feet(i)); hv.Add(i.ToString(Inv)); }
            var baseline = Row("Baseline", hv.ToArray(), heights.ToArray(), "Your real height, without shoes. Set it once.");
            baseline.Slider = true;
            heights.Insert(0, "Off"); hv.Insert(0, "0");
            var profile = Row("Profile", hv.ToArray(), heights.ToArray(), "How tall you want to be in games. Off = your real height.");
            profile.Slider = true;
            var heightNote = new Label { Location = new Point(X0 + LabelW + 2, y - 4), AutoSize = true, ForeColor = Theme.Dim, Font = Theme.Choice };
            host.Controls.Add(heightNote); y += 22;
            string heightFile = LiveFile("height_add"), picksFile = Path.Combine(drvDir, "real_height.txt");
            int b0 = 69, p0 = 0;
            try { var pp = File.ReadAllText(picksFile).Split(); b0 = int.Parse(pp[0], Inv); p0 = int.Parse(pp[1], Inv); }
            catch
            {
                // first run after the change: keep what height.txt already adds, measured from 5'9
                try { double add = ToNum(File.ReadAllText(heightFile).Trim().Split()[0]); p0 = Math.Abs(add) < 0.001 ? 0 : (int)Math.Round(69 + add / 0.0254); } catch { }
            }
            baseline.Index = Math.Max(0, Math.Min(Hi - Lo, b0 - Lo));
            profile.Index = p0 < Lo || p0 > Hi ? 0 : p0 - Lo + 1;
            EventHandler save = delegate
            {
                int bl = Lo + baseline.Index, pr = profile.Index == 0 ? 0 : Lo + profile.Index - 1;
                double add = pr == 0 ? 0 : (pr - bl) * 0.0254;
                try
                {
                    File.WriteAllText(heightFile, add.ToString("0.0000", Inv) + "\r\n", new UTF8Encoding(false));
                    File.WriteAllText(picksFile, bl.ToString(Inv) + " " + pr.ToString(Inv) + "\r\n", new UTF8Encoding(false));
                    heightNote.Text = pr == 0 ? "Profile off. Real height." : "Profile " + feet(pr) + " active (" + (add >= 0 ? "+" : "-") + Math.Round(Math.Abs(add) / 0.0254) + " in).";
                }
                catch (Exception ex) { heightNote.Text = ex.Message; }
            };
            save(null, EventArgs.Empty);
            baseline.Changed += save; profile.Changed += save;
            var floorCal = new Button2("Calibrate floor (right controller flat on the floor)", delegate { });
            floorCal.SetBounds(X0, y, RowR - X0, ControlHeight);
            floorCal.Click += delegate
            {
                try { File.WriteAllText(Path.Combine(drvDir, "calibrate.txt"), "1\r\n", new UTF8Encoding(false)); status.Text = "Keep the right controller still on the floor..."; }
                catch (Exception ex) { status.Text = ex.Message; }
            };
            host.Controls.Add(floorCal); lockable.Add(floorCal); y += ControlHeight + ControlGap;
            EndCard();
        }
#if !DISPLAY

        // Controllers, then tracking.
        Card("BUTTONS", 1);
        var squeeze = new[] { "Full", "Normal", "70%", "50%", "30%" };
        Option("trigger_full_at", "Trigger strength", new[] { "2.0", "1.0", "0.7", "0.5", "0.3" }, squeeze,
            "How hard you squeeze the trigger before the game counts it as fully pressed. 30% = a light squeeze is enough. Full = only when pulled all the way.");
        Option("grip_full_at", "Grip strength", new[] { "2.0", "1.0", "0.7", "0.5", "0.3" }, squeeze,
            "How hard you squeeze the grip button before you grab. 30% = a light squeeze grabs. Full = only when squeezed all the way.");
        Option("release_at", "Early throw", new[] { "0.0", "0.35", "0.5", "0.6", "0.75", "0.8" }, new[] { "Off", "1", "2", "3", "4", "5" },
            "Lets go of what you hold a moment before your hand fully opens, so throws leave your hand on time. 1 = barely early, 5 = earliest.");
        EndCard(); Card("FEEL", 1);
        Option("steady_hands", "Steady hands", new[] { "0", "1", "2", "3" }, new[] { "Off", "Light", "Medium", "Strong" },
            "Smooths out tiny shakes while your hands are still, so aiming and pointing are steadier. Fast moves and throws are not slowed down.");
        Option("buzz_boost", "Vibration", new[] { "1.0", "2.0", "4.0", "100.0" }, new[] { "Normal", "Strong", "Stronger", "Max" },
            "How strongly the controllers rumble when a game makes them buzz.");
        EndCard(208); Card("HAND POSITION", 1);
        // Tilts the virtual hand up (+) or down (-) and slides it along the controller, for games whose hands sit wrong.
        Option("grip_pitch", "Grip angle", new[] { "-20", "-10", "-5", "0", "5", "10", "20" }, new[] { "-20°", "-10°", "-5°", "0°", "+5°", "+10°", "+20°" },
            "Tilts your virtual hands up (+) or down (-). Use it if guns or hands in a game point at a weird angle.");
        Option("grip_forward", "Grip forward", new[] { "-4", "-2", "0", "2", "4" }, new[] { "-4 cm", "-2 cm", "0", "+2 cm", "+4 cm" },
            "Slides your virtual hands forward (+) or back (-) along the controller, if they feel too far out or too close.");
        EndCard();
#endif

        // Footer: status left; restart and apply on the right.
        y = H - Pad - 44;
        int applyW = 230, resetW = 190, fx = SideW + Pad;
        apply = new Button2("Apply Settings", Apply) { Filled = true, Enabled = false };
        apply.SetBounds(W - Pad - applyW, y, applyW, 44); Controls.Add(apply);
        apply.Paint += delegate(object sender, PaintEventArgs e) {
            if (apply.Enabled) {
                e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
                e.Graphics.FillEllipse(Brushes.DarkOrange, S(14), (apply.Height - S(9)) / 2, S(9), S(9));
            }
        };
        var restore = new Button2("Restore Previous Settings", delegate {
            try {
                if (LoadSelection("previous")) status.Text = "Previous settings selected. Press Apply Settings to use them.";
                else status.Text = "No previous settings saved yet.";
            } catch (Exception ex) { status.Text = ex.Message; }
        });
        restore.SetBounds(12, H - Pad - 96, SideW - 24, 44); Controls.Add(restore); lockable.Add(restore);
        var reset = new Button2("Reset to Default", delegate {
            if (MessageBox.Show(this, "Select default settings? Press Apply Settings afterward to use them.", "Reset to Default",
                MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            try { SaveSelection("previous", Selection(false, false)); ResetDefaults(); }
            catch (Exception ex) { status.Text = ex.Message; }
        });
        reset.SetBounds(W - Pad - applyW - 16 - resetW, y, resetW, 44); Controls.Add(reset); lockable.Add(reset);
        var restart = new Button2("Restart SteamVR", delegate
        {
            RunInBackground("Restarting SteamVR...", delegate { StopVr(); StartVr(); return "SteamVR restarted."; });
        });
        restart.SetBounds(12, H - Pad - 44, SideW - 24, 44); Controls.Add(restart); lockable.Add(restart);
        status = new Label { BackColor = Color.Transparent, Location = new Point(fx, y + 13), Size = new Size(reset.Left - 16 - fx, 20), ForeColor = Theme.Dim };
        Controls.Add(status);
        ClientSize = new Size(W, H);

        ReadState(true);
        try { LoadSelection("draft"); } catch (Exception ex) { status.Text = ex.Message; }
        FormClosing += delegate(object sender, FormClosingEventArgs e) {
            if (apply.Text == "Working...") { e.Cancel = true; return; }
            try { SaveSelection("draft", Selection(false, true)); }
            catch (Exception ex) { MessageBox.Show(this, ex.Message, "Could not save selections"); }
        };
        // Auto on: turn the driver on at launch if it is off.
        if (!driver.On) ToggleDriver(null, null);
        // The driver switch refreshes whenever the window comes back, e.g. after SteamVR was changed elsewhere.
        // Laid out at 100%, then everything is scaled up: at 1:1 the menu looked small and blocky on a sharp screen.
        Scale(new SizeF(K, K));
        Load += delegate { var wa = Screen.PrimaryScreen.WorkingArea; Location = new Point(wa.X + (wa.Width - Width) / 2, wa.Y + (wa.Height - Height) / 2); };   // centred on the main screen
        foreach (var hd in heads) { hd.Height = hd.PreferredHeight + 2; hd.BringToFront(); }
        Activated += delegate { if (apply.Text == "Apply Settings") try { ReadState(false); } catch (Exception ex) { status.Text = ex.Message; } };
    }

    void LoadIcon()
    {
        // The logo is the exe's own icon; read it back at window and header sizes instead of storing it twice.
        var exe = Application.ExecutablePath;
        var h = new IntPtr[1]; var id = new uint[1];
        if (PrivateExtractIcons(exe, 0, 256, 256, h, id, 1, 0) == 1 && h[0] != IntPtr.Zero)
        {
            using (var big = Icon.FromHandle(h[0])) { cat = big.ToBitmap(); }
            Icon = Icon.ExtractAssociatedIcon(exe);
        }
        using (var st = GetType().Assembly.GetManifestResourceStream("CV1Logo.png"))
        {
            if (st != null)
            {
                using (var source = new Bitmap(st))
                {
                    neon = new Bitmap(source.Width, source.Height);
                    using (var g = Graphics.FromImage(neon))
                    using (var attributes = new System.Drawing.Imaging.ImageAttributes())
                    {
                        var gray = new System.Drawing.Imaging.ColorMatrix(new float[][] {
                            new float[] {.21f,.21f,.21f,0,0}, new float[] {.72f,.72f,.72f,0,0},
                            new float[] {.07f,.07f,.07f,0,0}, new float[] {0,0,0,1,0}, new float[] {0,0,0,0,1} });
                        attributes.SetColorMatrix(gray);
                        g.DrawImage(source, new Rectangle(0, 0, neon.Width, neon.Height), 0, 0,
                            source.Width, source.Height, GraphicsUnit.Pixel, attributes);
                    }
                }
            }
        }
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        int dark = 1; DwmSetWindowAttribute(Handle, 20, ref dark, 4);   // black title bar on Windows 10 20H1+ and 11
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias; g.InterpolationMode = InterpolationMode.HighQualityBicubic;
        int sw = S(SideW), H2 = ClientSize.Height;
        var rail = new Rectangle(0, 0, sw, Math.Max(1, H2));
        using (var finish = new LinearGradientBrush(rail, Color.FromArgb(38, 38, 38), Theme.Side, 90f))
            g.FillRectangle(finish, rail);
        var railClip = g.Save();
        g.SetClip(rail, CombineMode.Intersect);
        using (var grain = new Pen(Color.FromArgb(11, Color.White)))
            for (int top = -sw; top < H2; top += S(26))
                g.DrawLine(grain, 0, top, sw, top + sw);
        g.Restore(railClip);
        int cx = sw / 2, cy = S(90);
        var badge = new Rectangle(cx - S(68), cy - S(60), S(136), S(120));
        using (var frame = Theme.Round(badge, Theme.Radius))
        using (var enamel = new LinearGradientBrush(badge, Color.FromArgb(63, 63, 63), Color.FromArgb(27, 27, 27), 65f))
        using (var rim = new Pen(Color.FromArgb(103, 103, 103)))
        {
            g.FillPath(enamel, frame);
            g.DrawPath(rim, frame);
        }
        using (var glint = new Pen(Color.FromArgb(190, 190, 190), 2))
            g.DrawLine(glint, cx - S(18), badge.Top, cx + S(18), badge.Top);
        using (var rule = new Pen(Theme.Edge))
            g.DrawLine(rule, 0, S(155), sw, S(155));
        using (var p = new Pen(Theme.Edge)) g.DrawLine(p, sw, 0, sw, H2);
        var hdr = new Rectangle(sw + 1, 0, Math.Max(1, ClientSize.Width - sw - 1), S(98));
        PaintLensHeader(g, hdr);
        var logo = neon ?? cat;
        if (logo != null) g.DrawImage(logo, new Rectangle(S(SideW / 2 - 60), S(30), S(120), S(120)));
        // Active nav item: tinted pill with an accent bar on the left.
        var nav = new Rectangle(S(12), S(160), sw - S(24), S(44));
        using (var path = Theme.Round(nav, Theme.Radius)) using (var b = new SolidBrush(Color.FromArgb(38, Theme.Accent))) g.FillPath(b, path);
        using (var b = new SolidBrush(Theme.Accent)) g.FillRectangle(b, S(12), S(172), S(3), S(20));
        TextRenderer.DrawText(g, "Performance", Theme.Body, new Rectangle(nav.X + S(20), nav.Y, nav.Width - S(20), nav.Height), Color.White,
            TextFormatFlags.VerticalCenter | TextFormatFlags.Left);

        // Rules under the header and above the footer.
        using (var b = new SolidBrush(Color.FromArgb(68, 68, 68)))
            g.FillRectangle(b, hdr.Left, hdr.Bottom, hdr.Width, 1);
        var footer = new Rectangle(hdr.Left, S(H - Pad - 44 - 18), hdr.Width,
            Math.Max(1, ClientSize.Height - S(H - Pad - 44 - 18)));
        using (var finish = new LinearGradientBrush(footer, Color.FromArgb(42, 42, 42), Color.FromArgb(24, 24, 24), 8f))
            g.FillRectangle(finish, footer);
        var clip = g.Save();
        g.SetClip(footer, CombineMode.Intersect);
        using (var grain = new Pen(Color.FromArgb(10, 184, 184, 184)))
            for (int x = footer.Left - footer.Height; x < footer.Right; x += S(18))
                g.DrawLine(grain, x, footer.Bottom, x + footer.Height, footer.Top);
        g.Restore(clip);
        using (var edge = new SolidBrush(Theme.Edge))
            g.FillRectangle(edge, footer.Left, footer.Top, footer.Width, 1);
    }

    static void PaintLensHeader(Graphics g, Rectangle bounds)
    {
        var state = g.Save();
        g.SetClip(bounds, CombineMode.Intersect);
        g.TranslateTransform(bounds.Left, bounds.Top);
        g.ScaleTransform(bounds.Width / 1000f, bounds.Height / 100f);
        var field = new Rectangle(0, 0, 1000, 100);
        using (var baseCoat = new LinearGradientBrush(field, Color.FromArgb(25, 25, 25), Color.FromArgb(20, 20, 20), 0f))
            g.FillRectangle(baseCoat, field);

        // A shallow optical cross-section. The lower edge tapers back into the header at both ends.
        using (var glass = new GraphicsPath())
        using (var coating = new LinearGradientBrush(field, Color.FromArgb(39, 39, 39), Color.FromArgb(60, 60, 60), 90f))
        {
            glass.AddBezier(-8, 24, 165, 2, 353, 83, 527, 75);
            glass.AddBezier(527, 75, 721, 66, 842, 11, 1008, 27);
            glass.AddLine(1008, 27, 1008, -2); glass.AddLine(1008, -2, -8, -2); glass.CloseFigure();
            g.FillPath(coating, glass);
        }
        using (var reflection = new LinearGradientBrush(field, Color.Transparent, Color.Transparent, 0f))
        {
            reflection.InterpolationColors = new ColorBlend {
                Positions = new float[] { 0f, .26f, .43f, .55f, .67f, .84f, 1f },
                Colors = new Color[] { Color.FromArgb(96, 149, 149, 149), Color.FromArgb(70, 143, 143, 143), Color.FromArgb(60, 136, 136, 136),
                    Color.FromArgb(164, 192, 192, 192), Color.FromArgb(72, 140, 140, 140), Color.FromArgb(76, 153, 153, 153), Color.FromArgb(98, 154, 154, 154) }
            };
            using (var rim = new Pen(reflection, 1.2f))
            {
                for (int i = 0; i < 4; i++)
                {
                    int offset = i * 5;
                    g.DrawBezier(rim, -8, 24 + offset, 165, 2 + offset, 353, 83 + offset, 527, 75 + offset);
                    g.DrawBezier(rim, 527, 75 + offset, 721, 66 + offset, 842, 11 + offset, 1008, 27 + offset);
                    rim.Width = .55f;
                }
            }
        }
        g.Restore(state);
    }

    // ---- layout ----
    Choices Row(string label, string[] values, string[] names, string info)
    {
        host.Controls.Add(new Label { Text = label, Location = new Point(X0, y + 7), AutoSize = true });
        var tipButton = new Info(info);
        tipButton.Location = new Point(X0 + (int)(TextRenderer.MeasureText(label, Theme.Body).Width / K) + 4, y + 8);
        host.Controls.Add(tipButton);
        var c = new Choices(values, names);
        c.SetBounds(X0 + LabelW, y, RowR - X0 - LabelW, ControlHeight);
        c.Changed += delegate { Refresh2(); };
        host.Controls.Add(c); lockable.Add(c);
        y += ControlHeight + ControlGap;
        return c;
    }
    // A titled, rounded card; rows added until EndCard go inside it.
    readonly int[] colY = new int[3];   // where the next card starts in each column
    int cardCol;
    void Card(string title, int column)
    {
        cardCol = column; y = colY[column];
        int x = SideW + Pad + column * (ColW + Gap);
        var c = new Panel { BackColor = Theme.Card, Location = new Point(x, y), Width = ColW };
        Controls.Add(c);
        string symbol, heading;
        switch (title)
        {
            case "SCREEN": symbol = "\uE7F4"; heading = "Headset display"; break;
            case "LENS": symbol = "\uE890"; heading = "Lens optics"; break;
            case "BUTTONS": symbol = "\uE7FC"; heading = "Touch inputs"; break;
            case "FEEL": symbol = "\uE877"; heading = "Stability & haptics"; break;
            case "HAND POSITION": symbol = "\uE962"; heading = "Hand position"; break;
            case "TRACKING": symbol = "\uE707"; heading = "Tracking"; break;
            default: symbol = "\uE1A3"; heading = "Height & floor"; break;
        }
        c.Controls.Add(new Label { Text = symbol, Font = Theme.Symbol, ForeColor = Color.FromArgb(180, 180, 180),
            BackColor = Color.FromArgb(48, 48, 48), TextAlign = ContentAlignment.MiddleCenter,
            Location = new Point(CardInset, 11), Size = new Size(30, 30) });
        var head = new Label { Text = heading, UseMnemonic = false, Font = Theme.Section, ForeColor = Theme.Text,
            Location = new Point(CardInset + 39, 13), AutoSize = true };
        c.Controls.Add(head); heads.Add(head);
        cardTop = y; host = c; y = 54; X0 = CardInset; RowR = c.Width - CardInset;
    }
    void EndCard(int minimumHeight = 0)
    {
        var c = (Panel)host; c.Height = Math.Max(minimumHeight, (y + 2 + 7) / 8 * 8);
        c.Paint += (s2, e2) =>
        {
            var g = e2.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias; g.Clear(Theme.Back);
            using (var path = Theme.Round(new Rectangle(0, 0, c.Width - 1, c.Height - 1), Theme.Radius)) { using (var b = new SolidBrush(Theme.Card)) g.FillPath(b, path); using (var p = new Pen(Theme.Edge)) g.DrawPath(p, path); }
        };
        host = this; X0 = Pad; RowR = W - Pad;
        colY[cardCol] = cardTop + c.Height + 20;
    }
    void Option(string key, string label, string[] values, string[] names, string info) { options.Add(new KeyValuePair<string, Choices>(key, Row(label, values, names, info))); }
    Label Hint()
    {
        y -= 8;
        var l = new Label { Location = new Point(X0 + LabelW + 2, y), Size = new Size(RowR - X0 - LabelW, 18), ForeColor = Theme.Dim, Font = Theme.Choice };
        host.Controls.Add(l); y += 26;
        return l;
    }
    // Share of the picture the lens never shows for the applied view size, from never_lit.txt, which the driver
    // writes at each start ("percent up down outer inner"); -1 if missing or written for a different view size.
    int NeverLit()
    {
        try
        {
            var p = File.ReadAllText(Path.Combine(drvDir, "never_lit.txt")).Trim().Split(' ');
                        for (int k = 0; k < 4; k++) if (Math.Abs(double.Parse(p[k + 1], Inv) - Tan(fov[k].Values[fov[k].Saved])) > 0.02) return -1;
            return Math.Min(100, Math.Max(1, int.Parse(p[0], Inv)));
        }
        catch { return -1; }
    }
    // Light up the preset that matches the sliders, none for a custom view.
    void SyncPreset()
    {
        preset.Index = Array.FindIndex(FovPresets, p => Enumerable.Range(0, 4).All(k => p[k] == FovMin[k] + fov[k].Index)); preset.Invalidate();
    }
    // Sets every choice back to the stock CV1 values. Only the choices change: Apply Settings still has to be pressed.
    void ResetDefaults()
    {
        rate.Index = Array.IndexOf(rate.Values, "90"); rate.Invalidate();
        for (int k = 0; k < 4; k++) { fov[k].Index = FovPresets[0][k] - FovMin[k]; fov[k].Invalidate(); }
        SyncPreset();
        foreach (var o in options)
        {
            object v; if (!defaults.TryGetValue(o.Key, out v)) continue;
            double d = v is bool ? ((bool)v ? 1 : 0) : ToNum(Convert.ToString(v, Inv));
            int best = 0;
            for (int i = 1; i < o.Value.Values.Length; i++)
                if (Math.Abs(double.Parse(o.Value.Values[i], Inv) - d) < Math.Abs(double.Parse(o.Value.Values[best], Inv) - d)) best = i;
            o.Value.Index = best; o.Value.Invalidate();
        }
        Refresh2();
        status.Text = "Defaults set. Press Apply Settings to use them.";
    }
    // Hint text and the Apply button follow the current choices.
    void Refresh2()
    {
        rateHint.Text = RateHints[rate.Index];
        skipRec = FovDirty ? -1 : NeverLit();
        skipHint.Text = FovDirty ? "Apply the view to see its recommendation."
            : skipRec < 0 ? "Start SteamVR once on this view size for a recommendation."
            : "Recommended " + skipRec + "%, nothing visible lost. Click.";
        bool dirty = rate.Dirty || FovDirty || options.Any(o => o.Value.Dirty);
        apply.Enabled = dirty;
        if (dirty) status.Text = rate.Dirty ? "Refresh rate asks for admin and takes about a minute." : "Apply restarts SteamVR if it is open.";
    }

    Dictionary<string, Choices> SettingControls()
    {
        var controls = options.ToDictionary(o => o.Key, o => o.Value);
        controls.Add("refresh_rate", rate);
        for (int i = 0; i < fov.Length; i++) controls.Add(FovNames[i], fov[i]);
        return controls;
    }
    Dictionary<string, string> Selection(bool saved, bool dirtyOnly)
    {
        return SettingControls().Where(kv => !dirtyOnly || kv.Value.Dirty)
            .ToDictionary(kv => kv.Key, kv => saved ? kv.Value.Values[kv.Value.Saved] : kv.Value.Value);
    }
    string SelectionFile(string name)
    {
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), AppName, drv, name + ".json");
    }
    void SaveSelection(string name, Dictionary<string, string> values)
    {
        string file = SelectionFile(name);
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        string temp = file + "." + Guid.NewGuid().ToString("N");
        try {
            File.WriteAllText(temp, json.Serialize(values));
            if (File.Exists(file)) File.Replace(temp, file, null); else File.Move(temp, file);
        } finally { if (File.Exists(temp)) File.Delete(temp); }
    }
    void StageSelection(Dictionary<string, string> values, bool reapplyRate)
    {
        foreach (var kv in SettingControls()) {
            string value;
            if (!values.TryGetValue(kv.Key, out value)) continue;
            int i = Array.IndexOf(kv.Value.Values, value);
            if (i < 0) continue;
            kv.Value.Index = i;
            kv.Value.Touched = reapplyRate && kv.Value == rate;
            kv.Value.Invalidate();
        }
        SyncPreset(); Refresh2();
    }
    bool LoadSelection(string name)
    {
        string file = SelectionFile(name);
        if (!File.Exists(file)) return false;
        StageSelection(json.Deserialize<Dictionary<string, string>>(File.ReadAllText(file)), name == "draft");
        return true;
    }

    // ---- settings file ----
    static Dictionary<string, object> Obj(object o) { return o as Dictionary<string, object> ?? new Dictionary<string, object>(); }
    static string First(object o) { var a = o as object[]; return a != null ? (string)a[0] : (string)((System.Collections.ArrayList)o)[0]; }
    Dictionary<string, object> ReadVr() { return Obj(json.DeserializeObject(File.ReadAllText(settingsPath))); }
    static Dictionary<string, object> Section(Dictionary<string, object> vr, string name) { return Obj(vr.ContainsKey(name) ? vr[name] : null); }
    object Opt(Dictionary<string, object> vr, string key)
    {
        var d = Section(vr, "driver_" + drv);
        if (d.ContainsKey(key)) return d[key];
        return defaults.ContainsKey(key) ? defaults[key] : null;
    }
    static double ToNum(object o)
    {
        if (o == null) return 0;
        if (o is bool) return (bool)o ? 1 : 0;
        return Convert.ToDouble(o is string ? double.Parse((string)o, Inv) : o, Inv);
    }
    static double StoredRate(Dictionary<string, object> vr)
    {
        var s = Section(vr, "steamvr");
        return s.ContainsKey("preferredRefreshRate") ? ToNum(s["preferredRefreshRate"]) : 90;
    }

    void ReadState(bool choices)
    {
        var vr = ReadVr();
        var steamvr = Section(vr, "steamvr");
        driver.On = steamvr.ContainsKey("forcedDriver") && (steamvr["forcedDriver"] as string) == drv;
        driver.Invalidate();
        driverText.Text = (driver.On ? "Active" : "Off") + "  \u25BE";
        driverText.ForeColor = Theme.Text; driverText.Invalidate();
        driverText.Location = new Point(driver.Left - 14 - driverText.PreferredWidth + S(22), S(50));
        if (!choices) return;

        rate.Load(StoredRate(vr));
        // Line 2 of the lens table: "fov 0 up down left right"; for the left eye left is its outer side.
        var line = File.ReadLines(Path.Combine(drvDir, @"resources\distortion_table.txt")).Skip(1).First().Split(' ');
        var now = line.Skip(2).Take(4).Select(s => double.Parse(s, Inv)).ToArray();
        for (int k = 0; k < 4; k++) fov[k].Load(Math.Atan(now[k]) * 180 / Math.PI);
        SyncPreset();
        foreach (var o in options)
        {
            // A live file wins over the settings file, which only holds the value from the last full apply.
            if (LiveFiles.ContainsKey(o.Key) && File.Exists(LiveFile(o.Key))) o.Value.Load(ToNum(File.ReadAllText(LiveFile(o.Key)).Trim().Split()[0]));
            else o.Value.Load(ToNum(Opt(vr, o.Key)));
        }
        Refresh2();
        status.Text = "";
    }

    // ---- actions ----
    // Runs a script without a window and returns its last output line; throws if it failed.
    string RunScript(string file, string args)
    {
        var psi = new ProcessStartInfo("powershell", "-NoProfile -ExecutionPolicy Bypass -File \"" + Path.Combine(scripts, file) + "\" " + args)
        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
        using (var p = Process.Start(psi))
        {
            var err = p.StandardError.ReadToEndAsync();
            var outText = p.StandardOutput.ReadToEnd();
            p.WaitForExit();
            var lines = (outText + "\n" + err.Result).Split('\n').Select(l => l.Trim()).Where(l => l.Length > 0).ToArray();
            if (p.ExitCode != 0)
            {
                try { File.AppendAllText(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "cv1direct-log.txt"), DateTime.Now + " " + file + " " + args + " exit " + p.ExitCode + Environment.NewLine + outText + err.Result + Environment.NewLine); } catch { }
                // The reason is the first line PowerShell wrote as an error, not the script's normal output.
                var why = err.Result.Split('\n').Select(l => l.Trim()).FirstOrDefault(l => l.Length > 0);
                throw new Exception(why ?? (file + " failed"));
            }
            return lines.Length > 0 ? lines[lines.Length - 1] : "";
        }
    }

    // Long work runs off the window thread; controls are locked meanwhile.
    void RunInBackground(string working, Func<string> work, bool applying = false)
    {
        var pending = Selection(false, true);
        foreach (var c in lockable) c.Enabled = false;
        apply.Enabled = false; apply.Text = "Working..."; status.Text = working;
        new Thread(() =>
        {
            string msg;
            try { msg = work(); } catch (Exception ex) { msg = "Failed: " + ex.Message; }
            BeginInvoke((Action)(() =>
            {
                foreach (var c in lockable) c.Enabled = true;
                apply.Text = "Apply Settings";
                try { ReadState(true); if (!applying || msg.StartsWith("Failed:")) StageSelection(pending, true); else SaveSelection("draft", Selection(false, true)); } catch (Exception ex) { msg = ex.Message; }
                status.Text = msg;
            }));
        }) { IsBackground = true }.Start();
    }

    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern bool ReleaseCapture();
    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hWnd, int msg, IntPtr wParam, IntPtr lParam);

    // No title bar: dragging the header moves the window.
    protected override void OnMouseDown(MouseEventArgs e)
    {
        if (e.Button == MouseButtons.Left && e.Y < S(56)) { ReleaseCapture(); SendMessage(Handle, 0xA1, (IntPtr)2, IntPtr.Zero); }
        base.OnMouseDown(e);
    }

    void WinButton(string text, EventHandler click, int index)
    {
        var b = new Label { Text = text, Font = Theme.Big, ForeColor = Theme.Dim, TextAlign = ContentAlignment.MiddleCenter,
            Size = new Size(S(36), S(26)), Location = new Point(W - S(12) - S(36) * (3 - index), S(2)), Cursor = Cursors.Hand, BackColor = Color.Transparent };
        b.Click += click;
        b.MouseEnter += delegate { b.ForeColor = Theme.Text; };
        b.MouseLeave += delegate { b.ForeColor = Theme.Dim; };
        Controls.Add(b);
    }

    // Dropdown on the header status: pick Active or Off.
    void ShowDriverMenu(object sender, EventArgs e)
    {
        var menu = new ContextMenuStrip { BackColor = Theme.Card, ForeColor = Theme.Text };
        var active = new ToolStripMenuItem("● Active") { Checked = driver.On };
        var off = new ToolStripMenuItem("● Off") { Checked = !driver.On };
        active.Click += delegate { if (!driver.On) ToggleDriver(null, null); };
        off.Click += delegate { if (driver.On) ToggleDriver(null, null); };
        menu.Items.Add(active); menu.Items.Add(off);
        menu.Show(driverText, new Point(0, driverText.Height));
    }

    void ToggleDriver(object s, EventArgs e)
    {
        bool turnOff = driver.On;
        if (turnOff && StoredRate(ReadVr()) > 90) { status.Text = "Set the refresh rate to 90 Hz and apply first."; return; }
        RunInBackground(turnOff ? "Turning the driver off..." : "Turning the driver on...", delegate
        {
            RunScript("switch.ps1", turnOff ? "-Off" : "-On");
            return turnOff ? "Driver off. SteamVR is starting on the normal Oculus driver." : "Driver on. SteamVR is starting.";
        });
    }

    // Settings the driver re-reads from a file while SteamVR runs: height (metres added) and Skip edges (percent).
    static readonly Dictionary<string, string> LiveFiles = new Dictionary<string, string> { { "height_add", "height.txt" }, { "hidden_area_percent", "skip.txt" } };
    string LiveFile(string key) { return Path.Combine(drvDir, LiveFiles[key]); }

    void Apply(object s, EventArgs e)
    {
        try { SaveSelection("previous", Selection(true, false)); } catch (Exception ex) { status.Text = ex.Message; return; }
        bool rateChanged = rate.Dirty, fovChanged = FovDirty, optsChanged = options.Any(o => o.Value.Dirty);
        // Text values, like SteamVR's own settings page stores them; the driver reads either.
        var values = options.ToDictionary(o => o.Key, o => o.Key == "tracking_rescue" ? (object)(o.Value.Index == 1) : o.Value.Value);
        int rateIndex = rate.Index; var f = fov.Select(c => Tan(c.Value).ToString("0.0000", Inv)).ToArray();
        // Live settings go to their files, which the driver re-reads while SteamVR runs: no restart for them.
        var live = options.Where(o => LiveFiles.ContainsKey(o.Key) && o.Value.Dirty).ToDictionary(o => LiveFile(o.Key), o => (string)values[o.Key]);
        bool otherChanged = rateChanged || fovChanged || options.Any(o => !LiveFiles.ContainsKey(o.Key) && o.Value.Dirty);
        RunInBackground(rateChanged ? "Changing refresh rate (about a minute)..." : "Applying...", delegate
        {
            foreach (var kv in live) File.WriteAllText(kv.Key, kv.Value + "\r\n", new UTF8Encoding(false));
            if (live.Count > 0 && !otherChanged) return "Applied live. Restart the game for Skip edges.";
            // SteamVR keeps its own copy of the settings while it runs, so it is closed for the changes.
            bool running = VrRunning();
            if (running) StopVr();
            if (optsChanged)
            {
                var vr = ReadVr();
                var d = Section(vr, "driver_" + drv);
                foreach (var kv in values) d[kv.Key] = kv.Value;
                vr["driver_" + drv] = d;
                var text = Pretty(json.Serialize(vr));
                json.DeserializeObject(text);   // refuse to write anything that does not read back
                File.WriteAllText(settingsPath, text, new UTF8Encoding(false));
            }
            if (fovChanged) RunScript("widen.ps1", string.Format(Inv, "-Up {0} -Down {1} -Outer {2} -Inner {3}", f[0], f[1], f[2], f[3]));
            // rate.ps1 restarts SteamVR itself; otherwise start it again if it was open.
            if (rateChanged) RunScript("rate.ps1", RateArgs[rateIndex]);
            else if (running) StartVr();
            return "Applied." + (running || rateChanged ? " SteamVR is starting." : " Takes effect when SteamVR starts.");
        }, true);
    }

    static bool VrRunning() { return Process.GetProcessesByName("vrserver").Length > 0; }
    void StartVr() { Process.Start(Path.Combine(vrBin, "vrstartup.exe")); }
    static void StopVr()
    {
        string[] names = { "vrmonitor", "vrserver", "vrcompositor", "vrdashboard", "vrwebhelper", "vrstartup" };
        foreach (var n in names) foreach (var p in Process.GetProcessesByName(n)) try { p.Kill(); } catch { }
        for (int i = 0; i < 15 && names.Take(3).Any(n => Process.GetProcessesByName(n).Length > 0); i++) Thread.Sleep(1000);
        Thread.Sleep(2000);
    }

    // Indents compact JSON so the settings file stays readable.
    static string Pretty(string s)
    {
        var sb = new StringBuilder(); int depth = 0; bool str = false;
        for (int i = 0; i < s.Length; i++)
        {
            char c = s[i];
            if (str) { sb.Append(c); if (c == '\\') sb.Append(s[++i]); else if (c == '"') str = false; continue; }
            switch (c)
            {
                case '"': str = true; sb.Append(c); break;
                case '{': case '[': sb.Append(c).Append('\n').Append(' ', ++depth * 3); break;
                case '}': case ']': sb.Append('\n').Append(' ', --depth * 3).Append(c); break;
                case ',': sb.Append(",\n").Append(' ', depth * 3); break;
                case ':': sb.Append(" : "); break;
                default: sb.Append(c); break;
            }
        }
        return sb.ToString();
    }

    [STAThread]
    static void Main()
    {
        Application.EnableVisualStyles();
        try { Application.Run(new Menu()); }
        catch (Exception ex)
        {
            // Full error text and stack go to a log next to the exe, so a failure can be sent back.
            try { File.AppendAllText(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "cv1direct-log.txt"), DateTime.Now + " " + ex + Environment.NewLine + Environment.NewLine); } catch { }
            MessageBox.Show(ex.Message + "\n\nFull log: cv1direct-log.txt next to CV1Direct.exe", "CV1 Direct");
        }
    }
}
