using UFC3Launcher.Tabs;

namespace UFC3Launcher;

static class Program
{
    /// <summary>
    ///   (no args)              launcher window
    ///   --modpack-install &lt;zip&gt; / --modpack-uninstall x   headless pack install (tests); log in modpack-cli-log.txt
    ///   --update --zip f --sha h --tag vX [--check-only]   approved private packages only
    ///   --recover-pack / --recover-program   roll back an interrupted transaction
    ///   --setup-iso &lt;iso&gt; [--dest dir]   headless disc extract (default dest: assets\); log in setup-cli-log.txt
    ///   --setup-dlc &lt;zip|pkg|folder&gt; [--userdata dir]   headless DLC install
    ///   --shader-cache [--dest dir]   headless shader cache build, the step after --setup-iso (tests); log in setup-cli-log.txt
    ///   --native               start the game as Play does (tests): builds a missing shader cache; if that fails, or the game
    ///                          exits with 3/4 (renderer can't start), shows the renderer error dialog. Never falls back.
    ///                          Under RecompLauncher (RECOMPLAUNCHER=1): no dialogs, exit codes instead.
    ///   --prepare [--game=&lt;iso&gt;]   RecompLauncher's setup step: disc extract + shader cache, progress lines on stdout
    ///   --screenshot-all &lt;dir&gt; [percent]   write a PNG of every tab at that display scale, never starts the game (tests)
    ///   --music-selftest       headless check of the Music tab: tone -> trimmed m4a -> fighter_music.toml; log in music-selftest-log.txt
    ///   --cpu-check            which game exe this CPU gets (ufc3.exe = x86-64-v3, ufc3_compat.exe = plain); writes cpu-check.txt
    /// </summary>
    [STAThread]
    static void Main(string[] args)
    {
        if (args.Contains("--update")) { Environment.Exit(Updater.Cli(args)); return; }
        if (args.Length > 0 && args[0] == "--prepare") { Environment.Exit(RecompLauncher.Prepare(args)); return; }
        if (args.Length == 1 && args[0] is "--recover-pack" or "--recover-program")
        {
            try
            {
                if (Updater.GameRunning()) throw new InvalidOperationException("Close the game first.");
                if (args[0] == "--recover-pack") ModPack.Recover(Updater.RequireIdle); else Updater.Recover();
            }
            catch (Exception ex) { Console.Error.WriteLine(ex.Message); Environment.ExitCode = 1; }
            return;
        }
        bool recovery;
        try { recovery = Updater.NeedsRecovery; }
        catch (Exception ex)
        {
            if (args.Length == 0) MessageBox.Show(ex.Message, "Cannot check recovery");
            else Console.Error.WriteLine(ex.Message);
            Environment.ExitCode = 2;
            return;
        }
        if (recovery)
        {
            var cmd = Updater.Pending ? "--recover-program" : "--recover-pack";
            if (args.Length == 0 && MessageBox.Show(
                "An interrupted change needs review. Close the game and keep the original folder settings. " +
                "Check the recovery record and restore any interrupted changes now?",
                "Recovery required", MessageBoxButtons.YesNo, MessageBoxIcon.Warning,
                MessageBoxDefaultButton.Button2) == DialogResult.Yes)
            {
                try
                {
                    if (cmd == "--recover-program") Updater.Recover(); else ModPack.Recover(Updater.RequireIdle);
                    MessageBox.Show("Recovery finished. Reopen the launcher.", "Recovery");
                    return;
                }
                catch (Exception ex) { MessageBox.Show(ex.Message, "Keep the recovery files and backups"); }
            }
            else if (args.Length != 0) Console.Error.WriteLine("Recovery required. " + cmd);
            Environment.ExitCode = 2;
            return;
        }
        try { if (!RecompLauncher.Active) Support.Ensure(); }
        catch(Exception ex) {
            if (args.Length == 0 || args.Contains("--updated")) MessageBox.Show(ex.Message, "Game support files");
            else Console.Error.WriteLine(ex.Message);
            Environment.ExitCode = 3;
            return;
        }
        if (args.SequenceEqual(new[] {"--check-support"})) return;
        ApplicationConfiguration.Initialize();
        int si = Array.IndexOf(args, "--screenshot-all");
        int? simPct = si >= 0 && si + 2 < args.Length && int.TryParse(args[si + 2], out var sp) ? sp : null;
        Theme.Init(simPct);
        if (si >= 0 && si + 1 < args.Length) { Environment.Exit(Shots.Run(args[si + 1], simPct ?? 100)); return; }
        if (args.Contains("--setup-iso") || args.Contains("--setup-dlc") || args.Contains("--shader-cache")) { Environment.Exit(SetupCli(args)); return; }
        if (args.Contains("--music-selftest")) { Environment.Exit(Music.SelfTest()); return; }
        if (args.Contains("--cpu-check")) { File.WriteAllText(Path.Combine(Paths.Root, "cpu-check.txt"), Cpu.Describe() + Environment.NewLine); Environment.Exit(0); return; }
        if (args.Contains("--music-slots"))   // list the Music tab's fighter slots to music-slots.txt (read-only)
        {
            var slots = Roster.Load(Paths.Assets, Paths.Mods).SelectMany(Tabs.MusicTab.Slots)
                .OrderBy(f => f.Name, StringComparer.OrdinalIgnoreCase).Select(f => f.Name + "	" + string.Join(",", f.Ids));
            File.WriteAllLines(Path.Combine(Paths.Root, "music-slots.txt"), slots); Environment.Exit(0); return;
        }
        if (args.Length == 2 && (args[0] == "--modpack-install" || args[0] == "--modpack-uninstall"))
        { Environment.Exit(ModPackCli(args[0], args[1])); return; }
        if (args.Contains("--native"))
        {
            if (RecompLauncher.Active) { Environment.Exit(RecompLauncher.Play()); return; }
            try
            {
                NativeRenderer.MigrateToml();
                NativeRenderer.DisableLeftoverReShade();
                bool force = false;
                while (true)
                {
                    if (NativeRenderer.PrepareCache(force) is { } failed)
                    {
                        if (RendererError.ShowCacheFailure(failed) != DialogResult.Retry) return;
                        force = true; continue;
                    }
                    int code = NativeRenderer.Wait(NativeRenderer.Launch());
                    if (code != NativeRenderer.DeviceFailedExitCode && code != NativeRenderer.CacheMissingExitCode) return;
                    if (RendererError.ShowGameFailure(code) != DialogResult.Retry) return;
                    force = true;
                }
            }
            catch (Exception ex) { DarkBox.Show("Could not start the game: " + ex.Message, "Ultimate Dream Battle"); }
            return;
        }
        NativeRenderer.MigrateToml();   // an older launcher's ufc3_renderer = "emulated" -> native
        NativeRenderer.DisableLeftoverReShade();   // DLSS 5 (dropped) left ReShade.ini beside ufc3.exe
        Application.Run(new MainForm());
    }

    static string? Arg(string[] a, string name) { int i = Array.IndexOf(a, name); return i >= 0 && i + 1 < a.Length ? a[i + 1] : null; }

    static int SetupCli(string[] args)
    {
        var log = new List<string> { $"{DateTime.Now:s} {string.Join(' ', args)}" };
        int code = 0;
        var sw = System.Diagnostics.Stopwatch.StartNew();
        try
        {
            var none = new Progress<(string, double)>(_ => { });
            if (Arg(args, "--setup-iso") is { } iso)
            {
                var dest = Arg(args, "--dest") ?? Paths.Assets;
                Setup.ImportIso(iso, dest, none, CancellationToken.None);
                log.Add($"iso extracted to {dest} in {sw.Elapsed.TotalSeconds:0}s");
                log.Add(Setup.FinishImport(dest, none, CancellationToken.None));
            }
            else if (args.Contains("--shader-cache"))
                log.Add(Setup.FinishImport(Arg(args, "--dest") ?? Paths.Assets, none, CancellationToken.None));
            if (Arg(args, "--setup-dlc") is { } dlc)
            {
                var ud = Arg(args, "--userdata") ?? Paths.UserData;
                log.AddRange(Setup.ImportDlc(dlc, ud, none, CancellationToken.None));
            }
            log.Add("OK");
        }
        catch (Exception ex) { log.Add("FAILED: " + ex.Message); code = 1; }
        File.AppendAllLines(Path.Combine(Paths.Root, "setup-cli-log.txt"), log);
        return code;
    }

    static int ModPackCli(string cmd, string arg)
    {
        string msg; int code = 0;
        try
        {
            if (Updater.GameRunning()) throw new InvalidOperationException("Close the game first.");
            msg = cmd == "--modpack-install" ? ModPack.Install(arg, (_, _) => { }, CancellationToken.None, Updater.RequireIdle) : ModPack.Uninstall((_, _) => { }, requireIdle: Updater.RequireIdle);
        }
        catch (Exception ex) { msg = "FAILED: " + ex.Message; code = 1; }
        if (code != 0) { Console.Error.WriteLine(msg); return code; }
        File.AppendAllText(Path.Combine(Paths.Root, "modpack-cli-log.txt"), $"{DateTime.Now:s} {cmd} {msg}{Environment.NewLine}");
        return code;
    }
}

class MainForm : Form
{
    readonly List<ILauncherTab> tabs = new();
    readonly NavHost tc = new();
    readonly bool preview;

    /// <summary>--screenshot-all: never take the focus from the user.</summary>
    protected override bool ShowWithoutActivation => preview;

    internal NavHost Nav => tc;
    internal IReadOnlyList<ILauncherTab> Tabs => tabs;

    /// <param name="preview">--screenshot-all: no update check, no messages.</param>
    public MainForm(bool preview = false)
    {
        this.preview = preview;
        Text = "Ultimate Dream Battle  |  " + AppVersion.Launcher;
        AutoScaleMode = AutoScaleMode.None;   // sizes are scaled by Theme.S
        Theme.DarkWindow(this);
        var room = Screen.FromPoint(Cursor.Position).WorkingArea;
        ClientSize = new Size(Math.Min(Theme.S(1280), room.Width - Theme.S(48)),
            Math.Min(Theme.S(760), room.Height - Theme.S(72)));
        StartPosition = FormStartPosition.CenterScreen;
        MinimumSize = SizeFromClientSize(new Size(Theme.S(780), Theme.S(540)));

        var play = new PlayTab();
        var setup = new SetupTab();
        tabs.AddRange(new ILauncherTab[] { play, new FightersTab(), new MusicTab(), new ModPackTab(), setup, new SettingsTab() });
        foreach (var t in tabs) tc.Add(t.Title, Glyph(t.Title), t.View, t is not PlayTab);
        tc.SelectedIndexChanged += (_, _) => tabs[tc.SelectedIndex].OnShown();
        Controls.Add(tc);
        Theme.DarkScroll(this);
        Shown += (_, _) =>
        {
            if (preview) return;
            tc.SelectedIndex = Paths.AssetsReady ? 0 : tabs.IndexOf(setup);   // raises OnShown
        };
    }

    /// <summary>Navigation icons (Segoe Fluent Icons / MDL2 Assets, both ship with Windows).</summary>
    static string Glyph(string title) => title switch
    {
        "Play" => "",
        "Setup" => "",
        "Settings" => "",
        "Music" => "",
        "Mod Pack" => "",
        _ => "",
    };

    protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
    {
        if (keyData == (Keys.Control | Keys.Tab)) { tc.Next(1); return true; }
        if (keyData == (Keys.Control | Keys.Shift | Keys.Tab)) { tc.Next(-1); return true; }
        return base.ProcessCmdKey(ref msg, keyData);
    }
}
