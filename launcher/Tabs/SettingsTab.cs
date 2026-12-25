namespace UFC3Launcher.Tabs;

/// <summary>Every game option that lives in ufc3.toml. Each change rewrites only its own line.</summary>
public class SettingsTab : ILauncherTab
{
    readonly FlowLayoutPanel col = Ui.Column();
    readonly Label status = Ui.Text("");
    bool loading;

    readonly DarkCombo scale = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = Theme.S(260) };
    // NR-12c: graphics card. gpuValues[i] is what item i writes ("" = Automatic).
    readonly DarkCombo gpu = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = Theme.S(260) };
    readonly List<string> gpuValues = new();
    readonly NumericUpDown cap = new() { Minimum = 0, Maximum = 4096, Width = Theme.S(80), BackColor = Theme.Surface, ForeColor = Theme.Ink };
    readonly Dictionary<string, DarkCheck> checks = new();
    // merge7: the Gameplay rows only work with the mod pack (its marker file in the mods folder).
    readonly List<Control> packOnly = new();
    readonly Label packHint = Ui.Text("");

    public string Title => "Settings";
    public Control View => col;

    static readonly string[] ScaleNames = { "1x (native 720p)", "2x (1440p)", "3x (4K)", "4x (5K+)" };
    static readonly string[] GlovedNames = { "Stock", "Slightly more", "More", "Lots" };
    static readonly string[] GlovedValues = { "1.0", "1.5", "2.0", "4.0" };
    static readonly string[] BkNames = { "Stock", "Some", "More", "Lots", "Most" };
    static readonly string[] BkValues = { "1.0", "1.5", "2.0", "3.0", "5.0" };
    readonly Dictionary<string, (DarkCombo box, string[] values, string def)> choices = new();

    public SettingsTab()
    {
        col.Controls.Add(Ui.Text("Changes save to ufc3.toml and take effect next time you start the game. Other settings stay unchanged."));

        col.Controls.Add(Ui.Head("Graphics"));
        scale.Items.AddRange(ScaleNames);
        scale.SelectedIndexChanged += (_, _) => { if (!loading) Write(t => t.Set("resolution_scale", scale.SelectedIndex + 1)); };
        col.Controls.Add(Row("Render scale", scale));
        // Native-only (FINDINGS-native-only.md): no Renderer or Graphics backend rows; the game always draws with Direct3D 12.
        gpu.SelectedIndexChanged += (_, _) =>
        {
            if (loading || gpu.SelectedIndex < 0) return;
            var v = gpuValues[gpu.SelectedIndex];
            Write(t => t.SetStr(Gpu.TomlKey, v));
        };
        col.Controls.Add(Row("Graphics card", gpu));
        var gpuHint = Ui.Text("Automatic prefers the dedicated GPU on laptops. Choose a card to override it. Windows graphics preferences can take priority.");
        gpuHint.ForeColor = Theme.Muted;
        col.Controls.Add(gpuHint);
        // NR-13: present pass (ufc3_native_upscale); a picture as big as the window is never changed.
        col.Controls.Add(Choice("ufc3_native_upscale", "Upscaling", new[] { "Bilinear (default)", "AMD FSR 1" },
            new[] { "bilinear", "auto" }, "bilinear", raw: false));
        var upscaleHint = Ui.Text("AMD FSR 1 sharpens the image when scaling up. At or above the window resolution, both options look the same.");
        upscaleHint.ForeColor = Theme.Muted;
        col.Controls.Add(upscaleHint);
        col.Controls.Add(Check("fullscreen", "Fullscreen (borderless)", true, "Also F11 in game. Alt-tab is instant: the picture stays while another window has focus."));
        col.Controls.Add(Check("pause_on_focus_loss", "Mute while in the background", false, "Sound stops while another window has focus. The game keeps running either way; the controller is ignored until you come back."));
        col.Controls.Add(Check("ufc3_no_bloom", "Bloom off", false, "Has no visible effect: fights in this game don't use bloom."));
        col.Controls.Add(Check("ufc3_no_dof", "Depth of field off", false, "Removes the background blur."));
        col.Controls.Add(Check("ufc3_cutscene_60", "60 fps walkouts, intros and replays", false, "The game runs these at 30 fps. Experimental."));
        col.Controls.Add(Check("ufc3_steady_skin_light", "Steady skin lighting", true, "Skin keeps its stand-up tone on clinch and ground cameras. Off = the original game's darker top-down look."));

        col.Controls.Add(Ui.Head("Controller"));
        col.Controls.Add(Choice("ufc3_button_icons", "Button prompts",
            new[] { "Automatic (at startup)", "Xbox", "PlayStation" },
            new[] { "auto", "xbox", "playstation" }, "auto", raw: false));
        col.Controls.Add(Ui.Text("Automatic checks for a PlayStation controller when the game starts. PlayStation prompts need the icons_playstation files in your mods folder. Some screens still show Xbox buttons. This changes the icons only."));

        col.Controls.Add(Ui.Head("Photo mode"));
        col.Controls.Add(Check("ufc3_photo_mode", "Photo mode", false,
            "In a fight, click both sticks (L3 + R3) or press F6: the fight freezes, the HUD hides and you fly a free camera. A or F12 saves a full-resolution PNG to Pictures\\Undisputed Ultimate Edition. B, L3 + R3 or Esc goes back to the fight. The controls are shown on screen (X or F1 hides them)."));

        col.Controls.Add(Ui.Head("Gameplay"));
        col.Controls.Add(Ui.Text("These change how fights play out, not only how they look. Stock = the original game."));
        col.Controls.Add(Check("ufc3_size_matters", "Size matters in Open Weight", true,
            "The bigger fighter hits harder and is harder to take down. Only when the two fighters are from different weight classes. Off = the original game."));
        packHint.ForeColor = Theme.Muted;
        col.Controls.Add(packHint);
        packOnly.Add(Choice("ufc3_cut_rate", "Gloved cuts", GlovedNames, GlovedValues, "1.5", raw: true));
        packOnly.Add(Choice("ufc3_bleed_rate", "Gloved bleeding", GlovedNames, GlovedValues, "1.5", raw: true));
        packOnly.Add(Choice("ufc3_bk_cut_rate", "Bare knuckle cuts", BkNames, BkValues, "3.0", raw: true));
        packOnly.Add(Choice("ufc3_bk_bleed_rate", "Bare knuckle bleeding", BkNames, BkValues, "1.5", raw: true));
        foreach (var c in packOnly) col.Controls.Add(c);

        col.Controls.Add(Ui.Head("Unlocks"));
        col.Controls.Add(Check("ufc3_unlock_all", "Unlock everything", false, "Every fighter and unlock-shop item counts as unlocked. Your save is not changed."));
        col.Controls.Add(Check("ufc3_free_unlock_points", "Unlock shop items are free", false, "Buying does not spend unlock points."));
        col.Controls.Add(Check("ufc3_caf_max_points", "Max stats for created fighters", false, "Create-A-Fighter: raising attributes and skills costs no points, so every stat can go up to its limit for the weight class. Not in career mode. Your save stays valid."));
        col.Controls.Add(Check("ufc3_career_auto_training", "Career: AUTO training gets the top grade", false, "Career training sessions played on AUTO give the same stat rises as the best manual result, so you don't have to play every drill and sparring session."));
        col.Controls.Add(Choice("ufc3_career_fights", "Career length (fights)", new[] { "48 (stock)", "96", "144", "192" },
            new[] { "48", "96", "144", "192" }, "48", raw: true));
        var careerHint = Ui.Text("Stock is 48. A career saved past 48 fights retires at the next fight if set back to 48.");
        careerHint.ForeColor = Theme.Muted;
        col.Controls.Add(careerHint);

        col.Controls.Add(Ui.Head("Mods"));
        cap.ValueChanged += (_, _) => { if (!loading) Write(t => t.Set("ufc3_roster_cap", (int)cap.Value)); };
        col.Controls.Add(Row("Roster size (fighters)", cap));
        col.Controls.Add(Ui.Text("Room for added fighters. Default 1024; 0 = off (the game's own 600)."));
        col.Controls.Add(Check("ufc3_fighter_music", "Fighter walkout music", false,
            "Plays your own music files for fighters' walkouts. Put the files in the music folder and list them in fighter_music.toml there (fighter number = file name)."));
        var music = Ui.AutoBtn("Open music folder", (_, _) => Ui.OpenFolder(MusicDir()));
        col.Controls.Add(music);

        col.Controls.Add(status);
        Ui.FitCopy(col);
    }

    /// <summary>Automatic, then every card Windows lists. A saved name that isn't listed (another PC, a
    /// removed card) is kept as its own item, so opening Settings never changes it.</summary>
    void LoadGpus(Toml t)
    {
        var saved = t.GetStr(Gpu.TomlKey, "");
        gpu.Items.Clear();
        gpuValues.Clear();
        gpu.Items.Add("Automatic (default)");
        gpuValues.Add("");
        foreach (var n in Gpu.AdapterNames()) { gpu.Items.Add(n); gpuValues.Add(n); }
        if (saved.Length > 0 && !gpuValues.Contains(saved)) { gpu.Items.Add(saved + " (not found)"); gpuValues.Add(saved); }
        gpu.SelectedIndex = Math.Max(0, gpuValues.IndexOf(saved));
    }

    static string MusicDir() => Music.Dir();

    static Control Row(string label, Control c)
    {
        var p = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.LeftToRight, WrapContents = false, Margin = new Padding(0, Theme.S(2), 0, Theme.S(2)) };
        p.Controls.Add(new DimLabel { Text = label, AutoSize = false, Width = Theme.S(178), Height = Theme.S(30), Font = Theme.Semi, ForeColor = Theme.Ink, TextAlign = ContentAlignment.MiddleLeft });
        p.Controls.Add(c);
        return p;
    }

    Control Check(string key, string text, bool def, string hint)
    {
        var cb = new DarkCheck { Text = text, AutoSize = true, Tag = def };
        cb.CheckedChanged += (_, _) => { if (!loading) Write(t => t.Set(key, cb.Checked)); };
        checks[key] = cb;
        var p = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false, Margin = new Padding(0, Theme.S(2), 0, Theme.S(4)) };
        p.Controls.Add(cb);
        var h = Ui.Text(hint); h.ForeColor = Theme.Muted; h.Margin = new Padding(Theme.S(24), 0, 0, 0);
        p.Controls.Add(h);
        return p;
    }

    Control Choice(string key, string label, string[] names, string[] values, string def, bool raw)
    {
        var box = new DarkCombo { DropDownStyle = ComboBoxStyle.DropDownList, Width = Theme.S(260) };
        box.Items.AddRange(names);
        box.SelectedIndexChanged += (_, _) =>
        {
            if (loading) return;
            var v = values[box.SelectedIndex];
            Write(t => { if (raw) t.Set(key, v); else t.SetStr(key, v); });
        };
        choices[key] = (box, values, def);
        return Row(label, box);
    }

    void Write(Action<Toml> edit)
    {
        try
        {
            if (Updater.GameRunning()) { status.Text = "The game is running: changes apply at the next start."; }
            var t = new Toml(); edit(t); t.Save();
            if (!Updater.GameRunning()) status.Text = "Saved.";
        }
        catch (Exception ex) { status.Text = "Could not save ufc3.toml: " + ex.Message; }
    }

    public void OnShown()
    {
        loading = true;
        var t = new Toml();
        foreach (var (k, cb) in checks) cb.Checked = t.GetBool(k, (bool)cb.Tag!);
        scale.SelectedIndex = Math.Clamp(t.GetInt("resolution_scale", 1), 1, 4) - 1;
        LoadGpus(t);
        foreach (var (k, c) in choices)
        {
            int i = Array.IndexOf(c.values, t.GetStr(k, c.def));
            c.box.SelectedIndex = i >= 0 ? i : Array.IndexOf(c.values, c.def);
        }
        bool pack = ModPack.MarkerPresent;
        foreach (var c in packOnly) c.Enabled = pack;
        packHint.Text = pack
            ? "Mod pack installed: bare knuckle (R3 on Select Fighter), the attire picker (L3) and Blood and Guts are on."
            : "Needs the mod pack (Mod Pack tab): without it the game plays stock, with stock cuts and blood, and no bare knuckle or attire picker.";
        cap.Value = Math.Clamp(t.GetInt("ufc3_roster_cap", 1024), 0, 4096);
        status.Text = File.Exists(Paths.Toml) ? "" : "ufc3.toml does not exist yet: it is created when you change something here.";
        loading = false;
    }
}
