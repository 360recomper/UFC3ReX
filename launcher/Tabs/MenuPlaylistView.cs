using System.Drawing.Drawing2D;
using NAudio.Wave;

namespace UFC3Launcher.Tabs;

/// <summary>Music tab, MENU PLAYLIST page (MENU-JUKEBOX-BUILD, mockup UFC-tests/menu-jukebox/mockup.png): the songs the
/// game plays in its menus. Toggles, a list with drag handles (Hide for the games' own songs, Remove for yours), Add songs
/// and Preview. Every change is saved to menu_playlist.toml at once; the game picks it up at its next song.</summary>
public sealed class MenuPlaylistView : Panel
{
    readonly ToggleRow use = new("Use my playlist in the menus"), shuffle = new("Shuffle"), includeGame = new("Include the game's own menu music");
    readonly SongList songs = new() { Dock = DockStyle.Fill };
    readonly FlatButton add, preview;
    readonly Label status = Ui.Text("", w: 620);
    readonly Label note = Ui.Text("Songs you add stay on this PC. They are never put in the mod pack.", w: 620);
    MenuPlaylist pl = new();
    string dir = "";
    bool sample, loading, readOnly;   // readOnly: the saved list could not be read, so it is never overwritten
    WaveOutEvent? player; IDisposable? playOwner;

    public MenuPlaylistView()
    {
        BackColor = Theme.Bg;
        Padding = new Padding(0, Theme.S(6), 0, 0);
        var top = new FlowLayoutPanel { Dock = DockStyle.Top, AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false, BackColor = Theme.Bg };
        top.Controls.Add(new DimLabel { Text = "MENU PLAYLIST", AutoSize = true, Font = Theme.Font(18f, true), ForeColor = Theme.Ink, Margin = new Padding(0, 0, 0, 0) });
        top.Controls.Add(new DimLabel { Text = "Songs the game plays in the menus", AutoSize = true, ForeColor = Theme.Muted, Margin = new Padding(0, 0, 0, Theme.S(8)) });
        foreach (var t in new[] { use, shuffle, includeGame }) top.Controls.Add(t);
        top.Controls.Add(new DimLabel { Text = "SONGS  (drag the handle to reorder)", AutoSize = true, Font = Theme.Semi, ForeColor = Theme.Muted, Margin = new Padding(0, Theme.S(10), 0, Theme.S(4)) });
        top.SizeChanged += (_, _) => { foreach (var t in new[] { use, shuffle, includeGame }) t.Width = Math.Max(Theme.S(300), Width - Theme.S(8)); };

        var bottom = new FlowLayoutPanel { Dock = DockStyle.Bottom, AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false, BackColor = Theme.Bg };
        var btns = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.LeftToRight, WrapContents = false, Margin = new Padding(0, Theme.S(8), 0, 0) };
        add = Ui.Primary(Ui.Btn("+ Add songs", (_, _) => AddSongs(), 200));
        preview = Ui.Btn("Preview", (_, _) => TogglePreview(), 200);
        btns.Controls.AddRange(new Control[] { add, preview, Ui.AutoBtn("Open music folder", (_, _) => Ui.OpenFolder(dir.Length > 0 ? dir : Music.Dir())) });
        bottom.Controls.Add(btns);
        bottom.Controls.Add(note);
        bottom.Controls.Add(status);

        Controls.Add(songs);
        Controls.Add(bottom);
        Controls.Add(top);

        use.Changed += () => { if (loading) return; pl.Use = use.On; Save(pl.Use ? "On: the game plays this list in its menus." : "Off: the game plays its own menu music."); };
        shuffle.Changed += () => { if (loading) return; pl.Shuffle = shuffle.On; Save(pl.Shuffle ? "Shuffle on." : "Shuffle off: the list plays top to bottom."); };
        includeGame.Changed += () => { if (loading) return; pl.IncludeGame = includeGame.On; songs.IncludeGame = pl.IncludeGame; songs.Invalidate(); Save(pl.IncludeGame ? "The game's own menu songs are in the list." : "Only your songs play."); };
        songs.Moved += () => Save("Order saved.");
        songs.ButtonClicked += OnRowButton;
        songs.SelectionChanged += () => preview.Enabled = songs.Selected != null || pl.Songs.Count > 0;
        Disposed += (_, _) => StopPreview();
    }

    /// <summary>Reads the playlist from the music folder (Music tab shown / switched to this page).</summary>
    public void Reload()
    {
        if (sample) return;
        dir = Music.Dir();
        readOnly = false;
        try { pl = MenuPlaylist.Load(dir); status.Text = pl.HasGameSongs ? "" : "The games' own menu songs are not in the music folder yet (menu_game). Your songs work without them."; }
        catch (Exception ex) { pl = new MenuPlaylist(); readOnly = true; status.Text = "Could not read menu_playlist.toml (nothing is changed until it can be read): " + ex.Message; }
        Bind(pl);
    }

    /// <summary>Screenshots: the real playlist of `realDir` when it has songs, else a made-up one like the mockup. Nothing is written.</summary>
    public void PreviewSample(string? realDir)
    {
        sample = true;
        if (realDir != null && MenuPlaylist.Load(realDir) is { Songs.Count: > 0 } real)
        {
            dir = realDir; pl = real; pl.Use = true;
        }
        else
        {
            pl = new MenuPlaylist();
            foreach (var (t, s, g) in new[] { ("Face the Pain - Stemm", "UFC 2009 menu", true), ("UFC 3 main menu song 1", "UFC 3", true), ("UFC 3 main menu song 2", "UFC 3", true),
                         ("PRIDE GP title", "PRIDE GP (PS2)", true), ("PRIDE GP main menu", "PRIDE GP (PS2)", true), ("My song", "added by you", false) })
                pl.Songs.Add(new MenuPlaylist.Song { File = t + ".m4a", Title = t, Source = s, Game = g });
        }
        Bind(pl);
        songs.Playing = pl.Songs.FirstOrDefault(s => !s.Hidden);
        songs.Selected = songs.Playing;
        songs.Invalidate();
        status.Text = "";
    }

    void Bind(MenuPlaylist p)
    {
        loading = true;
        use.On = p.Use; shuffle.On = p.Shuffle; includeGame.On = p.IncludeGame;
        loading = false;
        songs.IncludeGame = p.IncludeGame;
        if (songs.Selected != null && !p.Songs.Contains(songs.Selected)) songs.Selected = null;  // reload: no stale Preview pick
        songs.Items = p.Songs;
        songs.Invalidate();
        preview.Enabled = p.Songs.Count > 0;
    }

    bool Save(string msg)
    {
        if (sample || readOnly) return false;
        try { pl.Save(dir); status.Text = msg; return true; }
        catch (Exception ex) { status.Text = "Could not save: " + ex.Message; return false; }
    }

    void AddSongs()
    {
        if (sample || readOnly) return;
        using var d = new OpenFileDialog { Title = "Add menu songs", Multiselect = true, Filter = "Audio (*.mp3;*.m4a;*.flac;*.wav;*.wma)|*.mp3;*.m4a;*.flac;*.wav;*.wma|All files|*.*" };
        if (d.ShowDialog() != DialogResult.OK) return;
        int n = 0;
        try { foreach (var f in d.FileNames) { pl.AddUserSong(dir, f); n++; } }
        catch (Exception ex) { status.Text = "Could not add: " + ex.Message; }
        if (n == 0) return;
        bool wasOff = !pl.Use;
        if (wasOff) { pl.Use = true; loading = true; use.On = true; loading = false; }
        songs.Invalidate();
        Save($"Added {n} song{(n == 1 ? "" : "s")}." + (wasOff ? " \"Use my playlist\" is on now." : ""));
    }

    void OnRowButton(MenuPlaylist.Song s)
    {
        if (sample || readOnly) return;
        if (s.Game)
        {
            s.Hidden = !s.Hidden;
            Save(s.Hidden ? $"\"{s.Title}\" is hidden: the game skips it." : $"\"{s.Title}\" is back in the list.");
        }
        else
        {
            if (DarkBox.Show($"Remove \"{s.Title}\" from the menu playlist? Our copy in the music folder goes too; your original file is not touched.", "Ultimate Dream Battle", MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK) return;
            if (songs.Playing == s) StopPreview();
            if (songs.Selected == s) songs.Selected = null;
            var copy = pl.RemoveUserSong(dir, s);
            if (Save($"Removed \"{s.Title}\".")) MenuPlaylist.DeleteCopy(copy);
        }
        songs.Invalidate();
    }

    void TogglePreview()
    {
        if (player != null) { StopPreview(); return; }
        var s = songs.Selected ?? pl.Songs.FirstOrDefault(x => !x.Hidden);
        if (s == null || sample) return;
        try
        {
            var prov = Music.OpenStream(MenuPlaylist.FullPath(dir, s), 0, out var owner);
            var w = new WaveOutEvent();
            w.Init(prov);
            w.PlaybackStopped += (_, _) => { if (player == w) StopPreview(); };
            player = w; playOwner = owner; w.Play();
            songs.Playing = s; songs.Invalidate();
            preview.Text = "Stop preview";
            status.Text = "Playing \"" + s.Title + "\".";
        }
        catch (Exception ex) { StopPreview(); status.Text = "Could not play that file: " + ex.Message; }
    }

    public void StopPreview()
    {
        var p = player; player = null;
        try { p?.Stop(); p?.Dispose(); } catch { }
        try { playOwner?.Dispose(); } catch { }
        playOwner = null;
        songs.Playing = null; songs.Invalidate();
        preview.Text = "Preview";
    }

    /// <summary>A rounded row with a label and an on/off pill (the mockup's toggles).</summary>
    sealed class ToggleRow : Control
    {
        bool on;
        public event Action? Changed;
        public bool On { get => on; set { if (on == value) return; on = value; Invalidate(); } }

        public ToggleRow(string text)
        {
            Text = text;
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
            Height = Theme.S(48); Width = Theme.S(560);
            Margin = new Padding(0, Theme.S(3), 0, Theme.S(3));
            Font = Theme.Font(11f); Cursor = Cursors.Hand;
        }

        protected override void OnClick(EventArgs e) { on = !on; Invalidate(); Changed?.Invoke(); base.OnClick(e); }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.Clear(Theme.Bg);
            using (var path = Theme.Round(new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f), Theme.S(8)))
            using (var b = new SolidBrush(Theme.Surface)) g.FillPath(b, path);
            TextRenderer.DrawText(g, Text, Font, new Rectangle(Theme.S(16), 0, Width - Theme.S(100), Height), Theme.Ink, TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.NoPrefix);
            float pw = Theme.S(52), ph = Theme.S(26), px = Width - pw - Theme.S(16), py = (Height - ph) / 2f;
            using (var pill = Theme.Round(new RectangleF(px, py, pw, ph), ph / 2))
            using (var pb = new SolidBrush(on ? Color.FromArgb(0x3D, 0xBE, 0x6A) : Theme.Line)) g.FillPath(pb, pill);
            float k = ph - Theme.S(6), kx = on ? px + pw - k - Theme.S(3) : px + Theme.S(3);
            using var kb = new SolidBrush(Color.FromArgb(0xEE, 0xEE, 0xEE));
            g.FillEllipse(kb, kx, py + Theme.S(3), k, k);
        }
    }

    /// <summary>The song rows: drag handle, title, source, Hide / Show / Remove. Drag a row to move it; wheel scrolls.</summary>
    sealed class SongList : Control
    {
        public List<MenuPlaylist.Song> Items = new();
        public MenuPlaylist.Song? Selected, Playing;
        public bool IncludeGame = true;
        public event Action? Moved, SelectionChanged;
        public event Action<MenuPlaylist.Song>? ButtonClicked;
        int scroll, dragFrom = -1, dragTo = -1, downY;
        bool dragging;
        int RowH => Theme.S(60);
        int Gap => Theme.S(6);
        int Step => RowH + Gap;

        public SongList()
        {
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw | ControlStyles.Selectable, true);
            Font = Theme.Font(11f, true);
        }

        int MaxScroll => Math.Max(0, Items.Count * Step - Height);
        Rectangle RowRect(int i) => new(0, i * Step - scroll, Width - Theme.S(10), RowH);
        Rectangle BtnRect(int i) { var r = RowRect(i); int w = Theme.S(96), h = Theme.S(34); return new Rectangle(r.Right - w - Theme.S(12), r.Y + (RowH - h) / 2, w, h); }
        int IndexAt(int y) { int i = (y + scroll) / Step; return i >= 0 && i < Items.Count && (y + scroll) % Step < RowH ? i : -1; }

        protected override void OnMouseWheel(MouseEventArgs e) { scroll = Math.Clamp(scroll - e.Delta / 120 * Step, 0, MaxScroll); Invalidate(); base.OnMouseWheel(e); }
        protected override void OnResize(EventArgs e) { scroll = Math.Clamp(scroll, 0, MaxScroll); base.OnResize(e); }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            Focus();
            int i = IndexAt(e.Y);
            if (e.Button != MouseButtons.Left || i < 0) return;
            if (BtnRect(i).Contains(e.Location)) { ButtonClicked?.Invoke(Items[i]); return; }
            Selected = Items[i]; SelectionChanged?.Invoke();
            dragFrom = i; dragTo = i; downY = e.Y; dragging = false;
            Invalidate();
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            int i = IndexAt(e.Y);
            Cursor = i >= 0 && BtnRect(i).Contains(e.Location) ? Cursors.Hand : i >= 0 && e.X < Theme.S(48) ? Cursors.SizeNS : Cursors.Default;
            if (dragFrom < 0 || e.Button != MouseButtons.Left) return;
            if (!dragging && Math.Abs(e.Y - downY) < Theme.S(6)) return;
            dragging = true;
            dragTo = Math.Clamp((e.Y + scroll + Step / 2) / Step, 0, Items.Count);
            if (e.Y < 0) scroll = Math.Max(0, scroll - Theme.S(12));
            if (e.Y > Height) scroll = Math.Min(MaxScroll, scroll + Theme.S(12));
            Invalidate();
        }

        protected override void OnMouseUp(MouseEventArgs e)
        {
            if (dragging && dragFrom >= 0 && dragTo >= 0 && dragTo != dragFrom && dragTo != dragFrom + 1)
            {
                var s = Items[dragFrom];
                Items.RemoveAt(dragFrom);
                Items.Insert(dragTo > dragFrom ? dragTo - 1 : dragTo, s);
                Moved?.Invoke();
            }
            dragFrom = dragTo = -1; dragging = false;
            Invalidate();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.Clear(Theme.Bg);
            if (Items.Count == 0)
            {
                TextRenderer.DrawText(g, "No songs yet. Add your own with + Add songs.", Theme.Body, new Rectangle(Theme.S(8), Theme.S(8), Width, Theme.S(30)), Theme.Muted, TextFormatFlags.Left);
                return;
            }
            var small = Theme.Body; // Borrowed from the shared theme font cache.
            for (int i = 0; i < Items.Count; i++)
            {
                var r = RowRect(i);
                if (r.Bottom < 0 || r.Top > Height) continue;
                var s = Items[i];
                bool off = s.Hidden || (s.Game && !IncludeGame);
                bool playing = s == Playing;
                using (var path = Theme.Round(new RectangleF(r.X + 1, r.Y + 1, r.Width - 2, r.Height - 2), Theme.S(8)))
                {
                    using var b = new SolidBrush(s == Selected && !playing ? Theme.Surface2 : Theme.Surface);
                    g.FillPath(b, path);
                    if (playing) { using var p = new Pen(Theme.Accent, Theme.S(2)); g.DrawPath(p, path); }
                }
                // drag handle
                using (var hb = new SolidBrush(off ? Theme.Faint : Theme.Muted))
                    for (int k = 0; k < 3; k++) g.FillRectangle(hb, r.X + Theme.S(16), r.Y + RowH / 2 - Theme.S(7) + k * Theme.S(6), Theme.S(16), Theme.S(2));
                int tx = r.X + Theme.S(48), tw = BtnRect(i).X - tx - Theme.S(8);
                TextRenderer.DrawText(g, s.Title, Font, new Rectangle(tx, r.Y + Theme.S(7), tw, Theme.S(26)), off ? Theme.Faint : Theme.Ink, TextFormatFlags.Left | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
                string sub = s.Source + (s.Hidden ? "    hidden" : s.Game && !IncludeGame ? "    game music off" : "");
                var subCol = playing ? Theme.AccentText : off ? Theme.Faint : Theme.Muted;
                TextRenderer.DrawText(g, playing ? sub + "    NOW PLAYING" : sub, small, new Rectangle(tx, r.Y + Theme.S(33), tw, Theme.S(22)), subCol, TextFormatFlags.Left | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
                var br = BtnRect(i);
                using (var bp = Theme.Round(new RectangleF(br.X, br.Y, br.Width, br.Height), Theme.S(6)))
                using (var bb = new SolidBrush(Theme.Surface2)) g.FillPath(bb, bp);
                TextRenderer.DrawText(g, s.Game ? (s.Hidden ? "Show" : "Hide") : "Remove", Theme.Semi, br, Theme.Ink, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }
            if (dragging && dragTo >= 0)
            {
                int y = dragTo * Step - scroll - Gap / 2;
                using var ab = new SolidBrush(Theme.Accent);
                g.FillRectangle(ab, 0, y - Theme.S(1), Width - Theme.S(10), Theme.S(3));
            }
            if (MaxScroll > 0)
            {
                float vis = (float)Height / (Items.Count * Step);
                float th = Math.Max(Theme.S(24), Height * vis), ty = (Height - th) * scroll / MaxScroll;
                using var sb = new SolidBrush(Theme.Line);
                g.FillRectangle(sb, Width - Theme.S(5), ty, Theme.S(4), th);
            }
        }
    }
}
