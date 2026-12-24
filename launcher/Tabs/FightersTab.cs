namespace UFC3Launcher.Tabs;

/// <summary>Fighter ratings and CPU style, edited per fighter. Writes <user data>\fighter_edits\&lt;id&gt;.toml (one file per
/// game id of the fighter, plus the 1000-1199 alternate records that wear his look); the game (src/legacy_roster.h) applies
/// the ratings in memory when the fighter table loads and never writes them into the save, and gives the CPU the AI rows of
/// the "fights like" fighter (ai_from). "Reset to stock" deletes the files. Same fighter list and slots as the Music tab.</summary>
public class FightersTab : ILauncherTab
{
    sealed class Row
    {
        public RosterFighter F = null!;
        public List<int> Alts = new();   // 1000-1199 records of the same fighter that wear this slot's look
        public bool Edited;
        public IEnumerable<int> AllIds => F.Ids.Concat(Alts);
        public override string ToString() => F.Name + (Edited ? "  *" : "");
    }

    // Order of the rating bytes at plpm +0x30 (FINDINGS-ratings.md).
    static readonly string[] Names =
    {
        "Cardio", "Speed", "Strength", "Footwork",
        "Standing punches offense", "Standing punches defense", "Standing kicks offense", "Standing kicks defense",
        "Clinch striking offense", "Clinch striking defense", "Ground striking offense", "Ground striking defense",
        "Clinch grapple offense", "Clinch grapple defense", "Takedown offense", "Takedown defense",
        "Ground top offense", "Ground top defense", "Ground bottom offense", "Ground bottom defense",
        "Submission offense", "Submission defense",
    };

    readonly Panel root = new() { BackColor = Theme.Bg, Padding = new Padding(Theme.S(28), Theme.S(4), Theme.S(28), Theme.S(16)) };
    readonly TextBox search = new() { Dock = DockStyle.Top, BackColor = Theme.Surface, ForeColor = Theme.Ink, BorderStyle = BorderStyle.FixedSingle, Font = Theme.Body };
    readonly DarkCheck onlyEdited = new() { Text = "Only edited fighters", AutoSize = true, Dock = DockStyle.Bottom };
    readonly DarkList list = new() { Dock = DockStyle.Fill };
    readonly Label name = new DimLabel { AutoSize = true, Font = Theme.Font(14f, true), ForeColor = Theme.Ink, MaximumSize = new Size(Theme.S(560), 0), Margin = new Padding(0, 0, 0, Theme.S(2)) };
    readonly Label overall = Ui.Text("", true, 560);
    readonly Label status = Ui.Text("", w: 560);
    readonly FlowLayoutPanel detail = new() { Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown, WrapContents = false, AutoScroll = true, Padding = new Padding(Theme.S(20), 0, 0, 0), BackColor = Theme.Bg };
    readonly NumericUpDown[] boxes = new NumericUpDown[Names.Length];
    readonly Label[] stockLabels = new Label[Names.Length];
    readonly FlatButton save, reset;
    readonly DarkCombo ai = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = Theme.S(320), Margin = new Padding(0, Theme.S(2), 0, Theme.S(2)) };
    readonly Label aiNote = Ui.Text("", w: 560);

    sealed record AiPick(int Id, string Label) { public override string ToString() => Label; }

    List<Row> rows = new();
    Dictionary<int, byte[]> stock = new();
    HashSet<int> aiIds = new();
    string? rosterError;
    bool loading;

    public string Title => "Fighters";
    public Control View => root;

    static string EditDir => Path.Combine(Paths.UserData, "fighter_edits");

    public FightersTab()
    {
        var left = new Panel { Dock = DockStyle.Left, Width = Theme.S(300), BackColor = Theme.Bg, Padding = new Padding(0, 0, Theme.S(6), 0) };
        var listHost = new Panel { Dock = DockStyle.Fill, BackColor = Theme.Surface, Padding = new Padding(1) };
        listHost.Controls.Add(list);
        var searchRow = new Panel { Dock = DockStyle.Top, Height = Theme.S(58), BackColor = Theme.Bg };
        searchRow.Controls.Add(search);
        searchRow.Controls.Add(new DimLabel { Text = "Search fighters", Dock = DockStyle.Top, Height = Theme.S(24), ForeColor = Theme.Muted });
        onlyEdited.Height = Theme.S(30);
        left.Controls.Add(listHost);
        left.Controls.Add(onlyEdited);
        left.Controls.Add(searchRow);
        search.Margin = Padding.Empty;

        detail.Controls.Add(Ui.Head("Ratings"));
        detail.Controls.Add(name);
        detail.Controls.Add(overall);
        for (int i = 0; i < Names.Length; i++)
        {
            var box = new NumericUpDown { Minimum = 0, Maximum = 100, Width = Theme.S(70), BackColor = Theme.Surface, ForeColor = Theme.Ink, BorderStyle = BorderStyle.FixedSingle, Font = Theme.Body };
            box.ValueChanged += (_, _) => { if (!loading) UpdateOverall(); };
            boxes[i] = box;
            stockLabels[i] = new DimLabel { AutoSize = false, Width = Theme.S(110), Height = Theme.S(26), ForeColor = Theme.Muted, TextAlign = ContentAlignment.MiddleLeft };
            var row = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.LeftToRight, WrapContents = false, Margin = new Padding(0, Theme.S(1), 0, Theme.S(1)) };
            row.Controls.Add(new DimLabel { Text = Names[i], AutoSize = false, Width = Theme.S(210), Height = Theme.S(26), ForeColor = Theme.Ink, TextAlign = ContentAlignment.MiddleLeft });
            box.Margin = new Padding(0, Theme.S(1), Theme.S(10), 0);
            row.Controls.Add(box);
            row.Controls.Add(stockLabels[i]);
            detail.Controls.Add(row);
        }
        detail.Controls.Add(Ui.Head("CPU style"));
        detail.Controls.Add(new DimLabel { Text = "Fights like (when the computer controls him)", AutoSize = true, ForeColor = Theme.Ink, Margin = new Padding(0, Theme.S(2), 0, 0) });
        detail.Controls.Add(ai);
        detail.Controls.Add(aiNote);
        var btns = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.LeftToRight, WrapContents = true, Margin = new Padding(0, Theme.S(8), 0, 0) };
        save = Ui.Primary(Ui.Btn("Save", (_, _) => Save(), 90));
        reset = Ui.Btn("Reset to stock", (_, _) => Reset(), 130);
        btns.Controls.AddRange(new Control[] { save, reset });
        detail.Controls.Add(btns);
        detail.Controls.Add(status);
        detail.Controls.Add(Ui.Text("Edits apply from the next fight. They are kept next to your save, never inside it, and the mod pack can be updated without losing them. Offline modes only.", w: 560));
        detail.HorizontalScroll.Enabled = false; detail.HorizontalScroll.Visible = false;
        root.Controls.Add(detail);
        root.Controls.Add(left);

        search.TextChanged += (_, _) => Refill();
        onlyEdited.CheckedChanged += (_, _) => Refill();
        list.SelectedIndexChanged += (_, _) => { if (!loading) { status.Text = ""; ShowSelected(); } };
        ShowSelected();
    }

    Row? Selected => list.SelectedItem as Row;

    public void OnShown()
    {
        rosterError = null;
        var keep = Selected?.F.Name;
        try
        {
            if (!Paths.AssetsReady) throw new FileNotFoundException("Set up the game files first (Setup tab): the fighter list is read from them.");
            var roster = Roster.Load(Paths.Assets, Paths.Mods, userData: Paths.UserData);
            stock = Roster.StockRatings(Paths.Assets, Paths.Mods, Paths.UserData);
            var models = Roster.AltModels(Paths.Assets, Paths.Mods);
            rows = new();
            foreach (var f in roster)
            {
                var slots = MusicTab.Slots(f).Select(s => new Row { F = s }).ToList();
                if (slots.Count == 0) continue;
                // An alternate record goes with the slot whose look it wears, else the fighter's main slot.
                foreach (var alt in f.Ids.Where(i => i >= 1000 && i <= 1199))
                {
                    var owner = models.TryGetValue(alt, out var mdl) ? slots.FirstOrDefault(s => s.F.Ids.Contains(mdl)) : null;
                    (owner ?? slots.FirstOrDefault(s => s.F.Name == f.Name) ?? slots[0]).Alts.Add(alt);
                }
                rows.AddRange(slots);
            }
            rows = rows.OrderBy(r => r.F.Name, StringComparer.OrdinalIgnoreCase).ToList();
            aiIds = Roster.AiIds(Paths.Assets, Paths.Mods);
        }
        catch (Exception ex) { rows = new(); aiIds = new(); rosterError = ex.Message; }
        foreach (var r in rows) r.Edited = r.AllIds.Any(i => File.Exists(EditFile(i)));
        FillAi();
        Refill(keep);
    }

    static string EditFile(int id) => Path.Combine(EditDir, id + ".toml");

    void Refill(string? keep = null)
    {
        keep ??= Selected?.F.Name;
        loading = true;
        var q = search.Text.Trim();
        list.BeginUpdate();
        list.Items.Clear();
        foreach (var r in rows)
        {
            if (onlyEdited.Checked && !r.Edited) continue;
            if (q.Length > 0 && !(r.F.Name.Contains(q, StringComparison.OrdinalIgnoreCase) || r.F.Ids.Any(i => i.ToString().Contains(q)))) continue;
            list.Items.Add(r);
        }
        list.EndUpdate();
        int idx = keep == null ? -1 : list.Items.Cast<Row>().ToList().FindIndex(r => r.F.Name == keep);
        if (idx >= 0) list.SelectedIndex = idx;
        loading = false;
        ShowSelected();
    }

    /// <summary>The ratings the game uses without an edit for this slot (the first of its ids that has a record).</summary>
    byte[]? StockOf(Row r) => r.F.Ids.Select(i => stock.GetValueOrDefault(i)).FirstOrDefault(s => s != null);

    /// <summary>The slot's saved edit: the first id with a readable file (no ratings = an AI-only edit).</summary>
    static (int[]? Ratings, int AiFrom)? ReadEdit(Row r)
    {
        foreach (var id in r.AllIds)
        {
            var f = EditFile(id);
            if (!File.Exists(f)) continue;
            try
            {
                var lines = File.ReadAllLines(f);
                var line = lines.FirstOrDefault(l => l.TrimStart().StartsWith("ratings"));
                var nums = line?.Substring(line.IndexOf('[') + 1).TrimEnd(']', ' ').Split(',').Select(s => Math.Clamp(int.Parse(s.Trim()), 0, 100)).ToArray();
                var aiLine = lines.FirstOrDefault(l => l.TrimStart().StartsWith("ai_from"));
                int from = aiLine == null ? -1 : int.Parse(aiLine.Substring(aiLine.IndexOf('=') + 1).Split('#')[0].Trim());
                if (nums is { Length: 22 } || from > 0) return (nums is { Length: 22 } ? nums : null, from);
            }
            catch (Exception ex) when (ex is IOException or FormatException or ArgumentException or OverflowException) { }
        }
        return null;
    }

    /// <summary>"His own style" plus every fighter that has CPU rows, by name.</summary>
    void FillAi()
    {
        var names = new Dictionary<int, string>();
        foreach (var r in rows) foreach (var i in r.F.Ids) names.TryAdd(i, r.F.Name);
        ai.BeginUpdate();
        ai.Items.Clear();
        ai.Items.Add(new AiPick(-1, "His own style"));
        foreach (var p in aiIds.Where(names.ContainsKey).Select(i => new AiPick(i, $"{names[i]} ({i})")).OrderBy(p => p.Label, StringComparer.OrdinalIgnoreCase))
            ai.Items.Add(p);
        ai.EndUpdate();
        ai.SelectedIndex = 0;
    }

    void ShowSelected()
    {
        var r = Selected;
        var st = r == null ? null : StockOf(r);
        bool has = r != null && st != null;
        if (r == null) name.Text = rosterError ?? (rows.Count == 0 ? "No fighters found." : "Pick a fighter on the left.");
        else name.Text = r.F.Name;
        loading = true;
        var cur = r == null ? null : ReadEdit(r);
        for (int i = 0; i < boxes.Length; i++)
        {
            boxes[i].Enabled = has;
            boxes[i].Value = has ? (cur?.Ratings?[i] ?? st![i]) : 0;
            stockLabels[i].Text = has ? "stock " + st![i] : "";
        }
        int from = cur?.AiFrom ?? -1;
        // A saved donor the current ai.pac has no rows for is shown for this fighter only.
        for (int i = ai.Items.Count - 1; i > 0; i--) if (ai.Items[i] is AiPick option && !aiIds.Contains(option.Id)) ai.Items.RemoveAt(i);
        int pick = ai.Items.Cast<AiPick>().ToList().FindIndex(p => p.Id == from);
        if (pick < 0 && from > 0) pick = ai.Items.Add(new AiPick(from, $"Fighter {from}"));
        if (ai.Items.Count > 0) ai.SelectedIndex = Math.Max(pick, 0);
        ai.Enabled = r != null && ai.Items.Count > 1;
        aiNote.Text = r == null ? "" : r.F.Ids.Any(aiIds.Contains)
            ? "The computer uses the picked fighter's personality and game plan instead of his own."
            : "He has no CPU style of his own (the game falls back to a default striker), so picking one usually helps.";
        loading = false;
        save.Enabled = r != null;
        reset.Enabled = r != null && r.AllIds.Any(i => File.Exists(EditFile(i)));
        if (r != null && st == null) status.Text = "This fighter has no ratings record here.";
        UpdateOverall();
    }

    /// <summary>Same rule the game uses when the file has no overall: stock overall + 1.135 x the change in the mean.</summary>
    int OverallNow(byte[] st)
    {
        int a = 0, b = 0;
        for (int i = 0; i < boxes.Length; i++) { a += (int)boxes[i].Value; b += st[i]; }
        return Math.Clamp(st[22] + (int)Math.Round(1.135 * (a - b) / boxes.Length, MidpointRounding.AwayFromZero), 0, 100);
    }

    void UpdateOverall()
    {
        var r = Selected;
        var st = r == null ? null : StockOf(r);
        overall.Text = st == null ? "" : $"Overall {OverallNow(st)} (stock {st[22]}), worked out for you";
    }

    void Save()
    {
        var r = Selected;
        if (r == null) return;
        var st = StockOf(r);
        var vals = boxes.Select(b => (int)b.Value).ToArray();
        bool rated = st != null && !vals.Select((v, i) => v == st[i]).All(x => x);
        int from = (ai.SelectedItem as AiPick)?.Id ?? -1;
        if (r.F.Ids.Count == 1 && r.F.Ids[0] == from) from = -1;   // "fights like himself" = no edit (a slot with several ids may pick a sibling)
        if (!rated && from < 0) { Reset(); return; }
        try
        {
            Directory.CreateDirectory(EditDir);
            var text = $"# {r.F.Name}: edited in the launcher (Fighters tab). Delete this file to go back to stock.\n";
            if (rated) text += $"ratings = [{string.Join(", ", vals)}]\noverall = {OverallNow(st!)}\n";
            if (from > 0) text += $"ai_from = {from}\n";
            foreach (var id in r.AllIds) File.WriteAllText(EditFile(id), text);
            r.Edited = true;
            status.Text = "Saved. It applies from the next fight.";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { status.Text = "Could not save: " + ex.Message; }
        Refill(r.F.Name);
    }

    void Reset()
    {
        var r = Selected;
        if (r == null) return;
        try
        {
            foreach (var id in r.AllIds) if (File.Exists(EditFile(id))) File.Delete(EditFile(id));
            r.Edited = false;
            status.Text = "Back to stock. It applies from the next fight.";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { status.Text = "Could not reset: " + ex.Message; }
        Refill(r.F.Name);
    }
}
