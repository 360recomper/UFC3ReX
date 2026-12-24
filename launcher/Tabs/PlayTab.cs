using System.Diagnostics;

namespace UFC3Launcher.Tabs;

public class PlayTab : ILauncherTab
{
    readonly Panel root = new() { Dock = DockStyle.Fill, BackColor = Theme.Bg };
    readonly Button play;
    readonly Label info = Ui.Text("");
    readonly Label header = Ui.Text("");
    readonly Label updInfo = Ui.Text("");
    bool updating, buildingCache;

    public string Title => "Play";
    public Control View => root;

    public PlayTab()
    {
        var col = Ui.Column();
        col.Padding = new Padding(Theme.S(32), Theme.S(4), Theme.S(28), Theme.S(12));
        header.Text = "GAME VERSION    " + AppVersion.Installed;
        header.Font = Theme.Heavy(11);
        header.ForeColor = Theme.Ink;
        header.Margin = new Padding(0, Theme.S(8), 0, Theme.S(3));

        play = new FlatButton { Kind = BtnKind.Play, BackColor = Color.Transparent, Text = "Play", Width = Theme.S(304), Height = Theme.S(66),
            Margin = new Padding(0, Theme.S(10), 0, Theme.S(6)), TabIndex = 0 };
        play.Click += (_, _) => Launch();
        col.BackColor = Theme.Surface;
        var hero = new PlayBanner(play, col);
        info.ForeColor = Theme.Ink;
        info.Visible = false;
        info.TextChanged += (_, _) =>
        {
            info.Visible = info.Text.Length > 0;
            if (info.Text.Length > 0) hero.ShowDetails(true);
        };
        updInfo.TextChanged += (_, _) => { if (updInfo.Text.Length > 0) hero.ShowDetails(true); };
        col.Controls.Add(info);
        col.Controls.Add(header);
        col.Controls.Add(Ui.Text("Launcher " + AppVersion.Launcher));
        col.Controls.Add(Ui.Text("Open Settings to edit ufc3.toml, or press F4 in game."));
        col.Controls.Add(Ui.Head("Updates"));
        if (RecompLauncher.Active) col.Controls.Add(Ui.Text("RecompLauncher installs updates for this copy."));
        else
        {
            var check = Ui.AutoBtn("Check for updates", (_, _) => { });
            string? offered = null;
            check.Click += async (_, _) =>
            {
                if (updating || buildingCache) return;
                check.Enabled = false;
                try
                {
                    if (offered == null)
                    {
                        updInfo.Text = "Checking GitHub...";
                        var tag = await PublicRelease.Latest();
                        if (check.IsDisposed) return;
                        if (AppVersion.Newer(tag, AppVersion.Launcher))
                        {
                            offered = tag;
                            check.Text = "Install update";
                            updInfo.Text = $"{tag} is available. Close the game before installing.";
                        }
                        else updInfo.Text = "You have the latest version.";
                        return;
                    }
                    updating = true;
                    play.Enabled = false;
                    updInfo.Text = $"Downloading and verifying {offered}...";
                    string tagToInstall = offered;
                    await Task.Run(() => PublicRelease.Install(tagToInstall));
                    DarkBox.Show("Update complete. Reopen the launcher.", "Update");
                    Application.Exit();
                }
                catch (Exception ex)
                {
                    updating = false;
                    offered = null;
                    if (check.IsDisposed) return;
                    check.Text = "Check for updates";
                    OnShown();
                    updInfo.Text = ex.Message;
                }
                finally { if (!check.IsDisposed) check.Enabled = true; }
            };
            col.Controls.Add(check);
            col.Controls.Add(Ui.AutoBtn("Open Releases", (_, _) =>
            {
                try { Process.Start(new ProcessStartInfo(PublicRelease.Page) { UseShellExecute = true }); }
                catch (Exception) { updInfo.Text = PublicRelease.Page; }
            }));
            if (Updater.Available)
                col.Controls.Add(Ui.AutoBtn("Choose signed package", async (_, _) => await RunUpdate()));
        }
        col.Controls.Add(updInfo);
        Ui.FitCopy(col);
        root.Controls.Add(hero);
    }

    internal void PreviewUpdate() => updInfo.Text = "Check for a new release.";

    public void OnShown()
    {
        play.Enabled = Paths.IsInstalled && Paths.AssetsReady && !updating && !buildingCache;
        if (!buildingCache)
            info.Text = !Paths.IsInstalled ? "ufc3.exe is not next to this launcher. Put the launcher in the play folder."
                : !Paths.AssetsReady ? "The game files are not set up yet. Open the Setup tab and choose your game disc image (.iso)."
                : "";
    }

    async Task RunUpdate()
    {
        if (updating || buildingCache) return;
        using var dialog = new OpenFileDialog { Filter = "Signed package|*.zip" };
        if (dialog.ShowDialog() != DialogResult.OK ||
            DarkBox.Show("Verify and apply this signed package?", "Update", MessageBoxButtons.YesNo) != DialogResult.Yes) return;
        updating = true;
        play.Enabled = false;
        try
        {
            var path = dialog.FileName;
            await Task.Run(() => Updater.Apply(path));
            DarkBox.Show("Update complete. Reopen the launcher.", "Update");
            Application.Exit();
        }
        catch (Exception ex) { updInfo.Text = ex.Message; updating = false; OnShown(); }
    }

    async void Launch()
    {
        try
        {
            if (updating || Updater.NeedsRecovery) { info.Text = "Complete update or recovery first."; return; }
            if (Updater.GameRunning()) { info.Text = "The game is already running."; return; }
            NativeRenderer.MigrateToml();
            NativeRenderer.DisableLeftoverReShade();
            if (!NativeRenderer.Available)
            {
                // A dev build without the native renderer compiled in: nothing to prepare.
                using var guard = Updater.BeginLaunch();
                Process.Start(new ProcessStartInfo(Cpu.GameExeForThisCpu()) { WorkingDirectory = Paths.Root, UseShellExecute = false });
                Application.Exit();
                return;
            }
            // Native-only: no fallback. A failed build shows what failed and what to do; the game is not started.
            bool force = false;
            while (force || !ShaderCache.Current)
            {
                buildingCache = true; play.Enabled = false;
                info.Text = "Building the shader cache from your game files. This only happens once...";
                ShaderCache.Result? failed;
                try { bool f = force; failed = await Task.Run(() => NativeRenderer.PrepareCache(f)); }
                finally { buildingCache = false; play.Enabled = Paths.IsInstalled && Paths.AssetsReady && !updating; }
                info.Text = "";
                if (failed == null) break;
                if (RendererError.ShowCacheFailure(failed) != DialogResult.Retry)
                {
                    info.Text = "The game was not started: the shader cache could not be built (details: launcher-native.log).";
                    return;
                }
                force = true;
            }
            NativeRenderer.PlayFrom(root);
        }
        catch (Exception ex)
        {
            info.Text = "Could not start the game: " + ex.Message;
            play.Enabled = Paths.IsInstalled && Paths.AssetsReady && !updating;
        }
    }
}
