using System.Drawing.Drawing2D;
using System.Drawing.Text;

namespace UFC3Launcher.Tabs;

/// <summary>Top navigation + page area. SelectedIndex / SelectedIndexChanged work like the old TabControl's.</summary>
public sealed class NavHost : Control
{
    readonly SidePanel side = new();
    readonly Panel content = new() { Dock = DockStyle.Fill, BackColor = Theme.Bg };
    readonly List<NavItem> items = new();
    readonly List<Control> pages = new();
    int sel = -1;

    public event EventHandler? SelectedIndexChanged;

    public NavHost()
    {
        Dock = DockStyle.Fill;
        BackColor = Theme.Bg;
        TabStop = false;
        side.TabIndex = 0;
        content.TabIndex = 1;
        side.Height = Theme.S(72);
        side.SizeChanged += (_, _) => LayoutItems();
        Controls.Add(content);
        Controls.Add(side);
    }

    public int Count => pages.Count;

    public int SelectedIndex
    {
        get => sel;
        set
        {
            if (value < 0 || value >= pages.Count || value == sel) return;
            content.SuspendLayout();
            pages[value].Visible = true;
            pages[value].BringToFront();
            for (int i = 0; i < pages.Count; i++) if (i != value) pages[i].Visible = false;
            content.ResumeLayout();
            sel = value;
            side.Home = value == 0;
            side.Invalidate(true);
            for (int i = 0; i < items.Count; i++) items[i].Selected = i == value;
            SelectedIndexChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    /// <param name="glyph">A Segoe Fluent Icons / MDL2 code point.</param>
    /// <param name="pageTitle">Draw the page title above the view (Play and Attire have their own headers).</param>
    public void Add(string title, string glyph, Control view, bool pageTitle)
    {
        var page = new Panel { Dock = DockStyle.Fill, Visible = false, BackColor = Theme.Bg };
        view.Dock = DockStyle.Fill;
        page.Controls.Add(view);
        if (pageTitle) page.Controls.Add(new PageTitle(title));
        content.Controls.Add(page);
        pages.Add(page);
        int idx = items.Count;
        var item = new NavItem(title == "Play" ? "\uE80F" : title == "Fighters" ? "\uE77B" : glyph, title == "Play" ? "Home" : title) { TabIndex = idx };
        item.KeyDown += (_, e) =>
        {
            if (e.Modifiers != Keys.None || e.KeyCode is not (Keys.Left or Keys.Right)) return;
            int next = (idx + (e.KeyCode == Keys.Left ? -1 : 1) + items.Count) % items.Count;
            items[next].Focus();
            e.SuppressKeyPress = true;
        };
        item.Click += (_, _) => SelectedIndex = idx;
        items.Add(item);
        side.Controls.Add(item);
        LayoutItems();
    }

    void LayoutItems()
    {
        int pad = Width / 26;
        float scale = Math.Clamp(Width / (float)Theme.S(1120), .79f, 1.12f);
        int left = pad;
        foreach (var item in items)
        {
            int width = Theme.S((item.Text.Length * 11 + (item.Text == "Settings" ? 58 : 44)) * scale);
            if (item.Text == "Settings") left = Width - pad - width;
            item.SetBounds(left, 0, width, side.Height);
            left += width;
        }
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        if (side == null) return;
        side.Height = Math.Clamp((int)(Height * .116f), Theme.S(54), Theme.S(92));
        LayoutItems();
        side.Invalidate(true);
    }

    public void Next(int step)
    {
        if (pages.Count == 0) return;
        SelectedIndex = ((sel < 0 ? 0 : sel) + step + pages.Count) % pages.Count;
        items[sel].Focus();
    }

    sealed class SidePanel : Panel
    {
        public bool Home;
        public SidePanel()
        {
            Dock = DockStyle.Top;
            DoubleBuffered = ResizeRedraw = true;
        }
        protected override void OnPaintBackground(PaintEventArgs e)
        {
            if (Home && Parent != null) Poster.Scene(e.Graphics, Parent.ClientSize);
            else e.Graphics.Clear(Theme.Side);
            using var line = new Pen(Color.FromArgb(62, Color.White));
            e.Graphics.DrawLine(line, Width / 21, Height - 1, Width - Width / 21, Height - 1);
        }
    }
}

sealed class NavItem : Control
{
    readonly string glyph;
    bool hover, selected;

    public NavItem(string glyph, string title)
    {
        SetStyle(ControlStyles.SupportsTransparentBackColor, true);
        BackColor = Color.Transparent;
        this.glyph = glyph;
        Text = title;
        AccessibleName = title;
        AccessibleRole = AccessibleRole.PageTab;
        TabStop = true;
        Cursor = Cursors.Hand;
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer |
                 ControlStyles.ResizeRedraw | ControlStyles.Selectable, true);
    }

    public bool Selected { get => selected; set { if (selected != value) { selected = value; Invalidate(); } } }

    protected override void OnMouseEnter(EventArgs e) { hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { hover = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
    protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
    protected override void OnMouseDown(MouseEventArgs e) { Focus(); base.OnMouseDown(e); }
    protected override bool IsInputKey(Keys keyData) =>
        keyData is Keys.Left or Keys.Right or Keys.Enter || base.IsInputKey(keyData);

    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (e.KeyCode is Keys.Enter or Keys.Space) { OnClick(EventArgs.Empty); e.SuppressKeyPress = true; }
        base.OnKeyDown(e);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        var color = selected || hover ? Color.White : Theme.Muted;
        var font = Theme.Font(Parent!.Width < Theme.S(980) ? 9 : 11, true);
        int icon = Text == "Settings" ? Theme.S(23) : 0;
        var flags = TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter | TextFormatFlags.NoPadding;
        if (icon > 0) TextRenderer.DrawText(g, glyph, Theme.Icon(12),
            new Rectangle(Theme.S(8), 0, icon, Height), color, flags);
        TextRenderer.DrawText(g, Text.ToUpperInvariant(), font,
            new Rectangle(icon, 0, Width - icon, Height), color, flags);
        if (selected)
        {
            using var mark = new SolidBrush(Poster.Red);
            g.FillRectangle(mark, Width / 6, Height - Theme.S(4), Width * 2 / 3, Theme.S(4));
        }
        if (Focused && ShowFocusCues)
        {
            using var pen = new Pen(Theme.Ink, Theme.S(2));
            g.DrawRectangle(pen, 3, 4, Width - 7, Height - 10);
        }
    }
}

/// <summary>Big page title with a short red underline.</summary>
sealed class PageTitle : Control
{
    public PageTitle(string title)
    {
        Text = title;
        TabStop = false;
        Dock = DockStyle.Top;
        Height = Theme.S(74);
        BackColor = Theme.Bg;
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.Clear(Theme.Bg);
        var f = Theme.Heavy(21f, FontStyle.Italic);
        var sz = TextRenderer.MeasureText(Text, f);
        int x = Theme.S(26), y = Theme.S(16);
        TextRenderer.DrawText(g, Text.ToUpperInvariant(), f, new Point(x, y), Theme.Ink, TextFormatFlags.NoPadding);
        g.SmoothingMode = SmoothingMode.AntiAlias;
        var line = new RectangleF(x + Theme.S(1), y + sz.Height + Theme.S(2), Theme.S(56), Theme.S(3));
        using var b = new LinearGradientBrush(new RectangleF(line.X - 1, line.Y, line.Width + 2, line.Height), Theme.Accent, Theme.Primary, LinearGradientMode.Horizontal);
        using var p = Theme.Round(line, line.Height / 2);
        g.FillPath(b, p);
    }
}

static class Poster
{
    internal static readonly Color Red = Color.FromArgb(237, 25, 51);
    static readonly Lazy<Bitmap> arena = new(() =>
    {
        using var stream = typeof(Poster).Assembly.GetManifestResourceStream("Art.Arena.png")!;
        using var source = new Bitmap(stream);
        return new Bitmap(source);
    });

    public static void Scene(Graphics g, Size size)
    {
        int w = size.Width, h = size.Height;
        if (w < 2 || h < 2) return;
        var photo = arena.Value;
        float k = Math.Max(w / (float)photo.Width, h / (float)photo.Height);
        float pw = photo.Width * k, ph = photo.Height * k;
        g.InterpolationMode = InterpolationMode.HighQualityBilinear;
        g.DrawImage(photo, (w - pw) * .64f, (h - ph) * .54f, pw, ph);
        void Shade(Rectangle rect, int a, int b, float angle)
        {
            using var fill = new LinearGradientBrush(rect, Color.FromArgb(a, Theme.Side),
                Color.FromArgb(b, Theme.Side), angle) { WrapMode = WrapMode.TileFlipXY };
            g.FillRectangle(fill, rect);
        }
        Shade(new Rectangle(0,0,(int)(w*.84),h),237,0,0);
        Shade(new Rectangle(0,0,w,Math.Max(1,h/4)),221,0,90);
        Shade(new Rectangle(0,h*2/3,w,h-h*2/3),0,233,90);
    }

    // Fit by ink bounds, including the slant, so fallback fonts share the same footprint.
    public static void Type(Graphics g, string text, float x, float y, float w, float h, Color color)
    {
        using var letters = new GraphicsPath();
        var family = Theme.Poster(32).FontFamily;
        letters.AddString(text, family, 0, 120, PointF.Empty, StringFormat.GenericTypographic);
        using var skew = new Matrix();
        skew.Shear(-.16f, 0);
        letters.Transform(skew);
        var ink = letters.GetBounds();
        float sx = w / ink.Width, sy = h / ink.Height;
        using var fit = new Matrix(sx, 0, 0, sy, x - ink.X * sx, y - ink.Y * sy);
        letters.Transform(fit);
        using var brush = new SolidBrush(color);
        g.FillPath(brush, letters);
    }
}

public sealed class PlayBanner : Panel
{
    readonly Button play, details;
    readonly Control panel;
    int TopBar => Parent?.Parent?.Parent?.Parent is NavHost host ? host.Height - Height : 0;
    float Unit => Math.Min(Width / 1280f, (Height + TopBar) / 760f);
    int MarginX => Width / 20;

    public PlayBanner(Button action, Control updates)
    {
        Dock = DockStyle.Fill;
        DoubleBuffered = ResizeRedraw = true;
        play = action;
        panel = updates;
        panel.Visible = false;
        panel.Dock = DockStyle.None;
        details = new FlatButton { Text = "Version and updates", TabIndex = 1 };
        details.Click += (_, _) => ShowDetails(!panel.Visible);
        panel.TabIndex = 2;
        Controls.AddRange(new Control[] { panel, play, details });
        SizeChanged += (_, _) => Arrange();
        ParentChanged += (_, _) => Arrange();
    }

    public void ShowDetails(bool open)
    {
        panel.Visible = open;
        details.Text = open ? "Close details" : "Version and updates";
        if (open) panel.BringToFront();
        Invalidate();
    }

    void Arrange()
    {
        int footer = Math.Max(Theme.S(56), (int)((Height + TopBar) * .1f));
        int y = Height - footer;
        details.SetBounds(Width - MarginX - Theme.S(176), y + (footer - Theme.S(34)) / 2,
            Theme.S(176), Theme.S(34));
        float u = Unit;
        play.SetBounds(MarginX, (int)((Height + TopBar) * .676f) - TopBar,
            Math.Max(Theme.S(170), (int)(264*u)), Math.Max(Theme.S(44), (int)(65*u)));
        int width = Math.Min(Theme.S(490), Width / 2);
        int height = Math.Min(Theme.S(334), Math.Max(1,y - Theme.S(12)));
        panel.SetBounds(Width - MarginX - width, y - height, width, height);
    }

    protected override void OnPaintBackground(PaintEventArgs e)
    {
        if (Width < 8 || Height < 8) return;
        var g = e.Graphics;
        int bar = TopBar, h = Height + bar;
        var state = g.Save();
        g.TranslateTransform(0,-bar);
        Poster.Scene(g, new Size(Width,h));
        float u = panel.Visible ? Math.Min(Unit, (panel.Left - MarginX * 1.4f) / 640f) : Unit;
        float x = MarginX, y = h * .266f + (Unit - u) * 105;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        Poster.Type(g, "ULTIMATE", x+23*u, y, 337*u, 81*u, Poster.Red);
        Poster.Type(g, "DREAM BATTLE", x, y+92*u, 640*u, 131*u, Theme.Ink);
        g.Restore(state);
        int footer = Math.Max(Theme.S(56), (int)(h*.1f));
        using var line = new Pen(Color.FromArgb(62,Color.White));
        g.DrawLine(line, MarginX, Height-footer, Width-MarginX, Height-footer);
        TextRenderer.DrawText(g, "CTRL + TAB     Switch page", Theme.Font(9,true),
            new Rectangle(MarginX,Height-footer,Width/2,footer), Theme.Muted,
            TextFormatFlags.Left | TextFormatFlags.VerticalCenter);
    }
}

/// <summary>The launcher's own message box, in the theme. Same arguments and results as DarkBox.Show.</summary>
public static class DarkBox
{
    public static DialogResult Show(string text, string caption, MessageBoxButtons buttons = MessageBoxButtons.OK, MessageBoxIcon icon = MessageBoxIcon.None)
    {
        var owner = Form.ActiveForm is { Visible: true } a ? a : Application.OpenForms.Cast<Form>().FirstOrDefault(f => f.Visible);
        using var f = Create(text, caption, buttons, icon, owner != null);
        return f.ShowDialog(owner);
    }

    public static Form Create(string text, string caption, MessageBoxButtons buttons, MessageBoxIcon icon, bool hasOwner = true)
    {
        var spec = buttons switch
        {
            MessageBoxButtons.OKCancel => new[] { ("OK", DialogResult.OK), ("Cancel", DialogResult.Cancel) },
            MessageBoxButtons.YesNo => new[] { ("Yes", DialogResult.Yes), ("No", DialogResult.No) },
            MessageBoxButtons.YesNoCancel => new[] { ("Yes", DialogResult.Yes), ("No", DialogResult.No), ("Cancel", DialogResult.Cancel) },
            MessageBoxButtons.RetryCancel => new[] { ("Retry", DialogResult.Retry), ("Cancel", DialogResult.Cancel) },
            _ => new[] { ("OK", DialogResult.OK) },
        };
        return Create(text, caption, icon, spec.Select(b => new BoxButton(b.Item1, b.Item2)).ToArray(), hasOwner);
    }

    /// <summary>A footer button. <paramref name="Click"/> set and Result = None: runs it and keeps the box open
    /// (open a web page, a folder); otherwise the box closes with Result. The first button is the primary one.</summary>
    public sealed record BoxButton(string Label, DialogResult Result, Action? Click = null);

    public static DialogResult Show(string text, string caption, MessageBoxIcon icon, params BoxButton[] buttons)
    {
        var owner = Form.ActiveForm is { Visible: true } a ? a : Application.OpenForms.Cast<Form>().FirstOrDefault(f => f.Visible);
        using var f = Create(text, caption, icon, buttons, owner != null);
        return f.ShowDialog(owner);
    }

    public static Form Create(string text, string caption, MessageBoxIcon icon, BoxButton[] spec, bool hasOwner = true)
    {
        var f = new Form
        {
            Text = caption, FormBorderStyle = FormBorderStyle.FixedDialog, MaximizeBox = false, MinimizeBox = false,
            ShowInTaskbar = !hasOwner, StartPosition = hasOwner ? FormStartPosition.CenterParent : FormStartPosition.CenterScreen,
            KeyPreview = true, AutoScaleMode = AutoScaleMode.None, TopMost = !hasOwner,
        };
        Theme.DarkWindow(f);

        (string glyph, Color col) = icon switch
        {
            MessageBoxIcon.Question => ("\uE9CE", Theme.Gold),
            MessageBoxIcon.Warning => ("\uE7BA", Theme.AccentText),
            MessageBoxIcon.Error => ("\uEA39", Theme.AccentText),
            MessageBoxIcon.Information => ("\uE946", Theme.Gold),
            _ => ("", Theme.Ink),
        };
        int pad = Theme.S(24), iconW = glyph.Length > 0 ? Theme.S(44) : 0, gap = glyph.Length > 0 ? Theme.S(16) : 0;
        int maxW = Theme.S(560), maxH = Theme.S(420);
        var flags = TextFormatFlags.WordBreak | TextFormatFlags.TextBoxControl | TextFormatFlags.NoPrefix;
        var sz = TextRenderer.MeasureText(text, Theme.Body, new Size(maxW, int.MaxValue), flags);
        int msgW = Math.Max(sz.Width + Theme.S(4), Theme.S(240)), msgH = sz.Height;
        bool scroll = msgH > maxH;

        var msg = new Label { Text = text, AutoSize = false, UseMnemonic = false, ForeColor = Theme.Ink, Font = Theme.Body, Size = new Size(msgW, msgH) };
        Control msgHost = msg;
        if (scroll)
        {
            var sp = new Panel { AutoScroll = true, Size = new Size(msgW + SystemInformation.VerticalScrollBarWidth + Theme.S(4), maxH), BackColor = Theme.Bg };
            sp.Controls.Add(msg);
            Theme.DarkScroll(sp);
            msgHost = sp;
            msgH = maxH;
        }
        int bodyH = Math.Max(msgH, iconW) + pad * 2;
        msgHost.Location = new Point(pad + iconW + gap, pad);
        f.Controls.Add(msgHost);
        if (glyph.Length > 0)
            f.Controls.Add(new GlyphBadge(glyph, col) { Location = new Point(pad, pad - Theme.S(2)), Size = new Size(iconW, iconW) });

        var foot = new Panel { Dock = DockStyle.Bottom, Height = Theme.S(62), BackColor = Theme.Side };
        var row = new FlowLayoutPanel { Dock = DockStyle.Right, FlowDirection = FlowDirection.RightToLeft, AutoSize = true, WrapContents = false,
                                        Padding = new Padding(0, Theme.S(13), Theme.S(16), 0), BackColor = Theme.Side };
        var made = new List<FlatButton>();
        foreach (var bs in spec)
        {
            int w = Math.Max(Theme.S(96), TextRenderer.MeasureText(bs.Label, Theme.Semi).Width + Theme.S(28));
            var b = new FlatButton
            {
                Text = bs.Label, DialogResult = bs.Click != null && bs.Result == DialogResult.None ? DialogResult.None : bs.Result,
                Kind = made.Count == 0 ? BtnKind.Primary : BtnKind.Normal,
                Size = new Size(w, Theme.S(36)), Margin = new Padding(Theme.S(8), 0, 0, 0),
            };
            if (bs.Click is { } act) b.Click += (_, _) => { try { act(); } catch { } };
            made.Add(b);
        }
        for (int i = made.Count - 1; i >= 0; i--) row.Controls.Add(made[i]);   // RightToLeft: last added = leftmost
        foot.Controls.Add(row);
        f.Controls.Add(foot);
        f.AcceptButton = made[0];
        f.CancelButton = made.Count > 1 ? made[^1] : made[0];
        f.ActiveControl = made[0];
        int btnW = made.Sum(b => b.Width + Theme.S(8)) + Theme.S(32);
        f.ClientSize = new Size(Math.Max(pad + iconW + gap + msgHost.Width + pad, btnW), bodyH + foot.Height);
        f.KeyDown += (_, e) =>
        {
            if (e.Control && e.KeyCode == Keys.C) { try { Clipboard.SetText(caption + "\r\n\r\n" + text); } catch { } e.Handled = true; }
        };
        return f;
    }

    sealed class GlyphBadge : Control
    {
        readonly string glyph; readonly Color col;
        public GlyphBadge(string glyph, Color col)
        {
            SetStyle(ControlStyles.SupportsTransparentBackColor, true);
        BackColor = Color.Transparent;
        this.glyph = glyph; this.col = col;
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true);
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.Clear(Theme.Bg);
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var b = new SolidBrush(Color.FromArgb(40, col))) g.FillEllipse(b, 0, 0, Width - 1, Height - 1);
            using (var p = new Pen(Color.FromArgb(120, col), Theme.S(1.2f))) g.DrawEllipse(p, 0.5f, 0.5f, Width - 2, Height - 2);
            TextRenderer.DrawText(g, glyph, Theme.Icon(16f), new Rectangle(0, 0, Width, Height), col,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
        }
    }
}
