namespace UFC3Launcher.Tabs;

public class ModPackTab : ILauncherTab
{
    readonly FlowLayoutPanel col = Ui.Column();
    readonly Label installed = Ui.Text("");
    readonly Label picked = Ui.Text("");
    readonly Label status = Ui.Text("");
    readonly Button install, uninstall, choose;
    readonly ProgressBar bar = new AccentBar { Width = Theme.S(540), Height = Theme.S(16), Visible = false };
    string? zip;
    bool busy;

    public string Title => "Mod Pack";
    public Control View => col;

    public ModPackTab()
    {
        col.Controls.Add(Ui.Head("Mod pack"));
        col.Controls.Add(Ui.Text("Download the mod pack (.zip) from the link you were given, then choose it here or drag the zip onto this window. " +
            "Don't unzip it. Only verified pack files are replaced or removed. Local edits and music are preserved."));
        col.Controls.Add(Ui.Head("Installed"));
        col.Controls.Add(installed);
        uninstall = Ui.Btn("Uninstall", (_, _) => Uninstall(), 120);
        col.Controls.Add(uninstall);

        col.Controls.Add(Ui.Head("Install a pack"));
        choose = Ui.Btn("Choose mod pack zip...", (_, _) => Choose(), 200);
        col.Controls.Add(choose);
        col.Controls.Add(picked);
        install = Ui.Btn("Install", (_, _) => Install(), 120);
        col.Controls.Add(install);
        col.Controls.Add(bar);
        col.Controls.Add(status);
        col.Controls.Add(Ui.Btn("Open mods folder", (_, _) => Ui.OpenFolder(Paths.Mods), 150));

        col.AllowDrop = true;
        col.DragEnter += (_, e) => { if (e.Data?.GetDataPresent(DataFormats.FileDrop) == true) e.Effect = DragDropEffects.Copy; };
        col.DragDrop += (_, e) =>
        {
            if (e.Data?.GetData(DataFormats.FileDrop) is string[] f && f.Length > 0) Pick(f[0]);
        };
    }

    public void OnShown()
    {
        var r = ModPack.Installed();
        installed.Text = r == null
            ? (ModPack.MarkerPresent
                ? "Mod pack marker found. There is no readable installation record, so the launcher cannot uninstall this pack."
                : "No mod pack installed.")
            : $"{r.Name}  {r.Version}  ({r.Files.Count} files, installed {r.Installed})";
        if (r?.Files?.Any(f => f.Replace('\\', '/').StartsWith("music/", StringComparison.OrdinalIgnoreCase)) == true)
            installed.Text += "\nLegacy music is protected. Unknown files may require manual review.";
        if (r is { Digests: null })
            installed.Text += "\nOnly matching release files can be migrated. Keep the backup folder for recovery.";
        uninstall.Enabled = r != null && !busy;
        install.Enabled = zip != null && !busy;
        install.Text = r != null && zip != null ? "Reinstall / update" : "Install";
        choose.Enabled = !busy;
    }

    void Choose()
    {
        using var d = new OpenFileDialog { Title = "Choose the mod pack", Filter = "Mod pack (*.zip)|*.zip|All files|*.*" };
        if (d.ShowDialog() == DialogResult.OK) Pick(d.FileName);
    }

    void Pick(string path)
    {
        if (busy) return;
        zip = null; status.Text = "";
        try
        {
            var (info, files, warns) = ModPack.Inspect(path);
            zip = path;
            picked.Text = $"{info.Name}  {info.Version}  ({files} files)\n{info.Description}";
            if (warns.Count > 0) status.Text = string.Join("\n", warns);
        }
        catch (Exception ex) { picked.Text = ""; status.Text = ex.Message; }
        OnShown();
    }

    bool GameOpen()
    {
        if (Updater.NeedsRecovery) { status.Text = "Close and reopen the launcher for recovery instructions."; return true; }
        if (!Updater.GameRunning()) return false;
        status.Text = "The game is running: close it first.";
        return true;
    }

    async void Install()
    {
        if (zip == null || busy || GameOpen()) return;
        var prev = ModPack.Installed();
        if (prev != null && DarkBox.Show($"\"{prev.Name}\" is installed. Replace verified files with this pack?",
                "Ultimate Dream Battle", MessageBoxButtons.YesNo) != DialogResult.Yes) return;
        string selected = zip;
        await Run(() => ModPack.Install(selected, Progress, CancellationToken.None, Updater.RequireIdle));
    }

    async void Uninstall()
    {
        if (busy || GameOpen()) return;
        if (DarkBox.Show("Remove verified files and restore available originals? Local edits, music and unverified files stay in place.",
                "Ultimate Dream Battle", MessageBoxButtons.YesNo) != DialogResult.Yes) return;
        await Run(() => ModPack.Uninstall(Progress, requireIdle: Updater.RequireIdle));
    }

    void Progress(string text, double frac)
    {
        if (col.IsHandleCreated) col.BeginInvoke(() => { bar.Value = (int)Math.Clamp(frac * 100, 0, 100); status.Text = text; });
    }

    async Task Run(Func<string> work)
    {
        busy = true; bar.Value = 0; bar.Visible = true; OnShown();
        try { var msg = await Task.Run(work); status.Text = msg; }
        catch (Exception ex) { status.Text = "Failed: " + ex.Message; }
        busy = false; bar.Visible = false; OnShown();
    }
}
