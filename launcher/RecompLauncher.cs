using System.Diagnostics;
using System.Text;

namespace UFC3Launcher;

/// <summary>Running under RecompLauncher (recomplauncher.json in the release): --prepare is its windowless setup step and
/// --native its Play. It installs and updates the program files itself, so our updater, the program rollback and the support
/// file repair stay off there. Nothing here opens a window or waits for an answer.</summary>
public static class RecompLauncher
{
    /// <summary>Exit codes of <see cref="Play"/>, besides the game's own 3 and 4. recomplauncher.json has a message for each.</summary>
    public const int NotSetUpExitCode = 10, StartFailedExitCode = 11;

    // Extraction fills the bar up to here, the shader cache gets the rest.
    const double DiscShare = 0.9;

    /// <summary>Set for the setup step, the game, and this window when the player skips Easy Setup.</summary>
    public static bool Active => Environment.GetEnvironmentVariable("RECOMPLAUNCHER") == "1";

    /// <summary>Disc image -> assets\, then the shader cache. Runs again after every update, so finished work is kept: complete
    /// game files are never extracted again, and the cache is rebuilt only when its tools changed. Cancel kills the process;
    /// the next run picks up where it stopped (Xgd writes default.xex last, the cache tool moves its files in at the end).
    /// Without --game= the files already in assets\ are used. Returns the exit code.</summary>
    public static int Prepare(string[] args)
    {
        using var output = new Output();
        try
        {
            const string Game = "--game=";
            var iso = args.FirstOrDefault(a => a.StartsWith(Game, StringComparison.Ordinal))?[Game.Length..];

            // recomplauncher.json names the default places, so files kept elsewhere would never count as set up.
            if (!Same(Paths.Assets, Path.Combine(Paths.Root, "assets")))
                return output.Fail($"ufc3.toml keeps the game files in {Paths.Assets}. Remove its game_data_root line, then set up again.");
            if (!Same(ShaderCache.CacheFile, Path.Combine(Paths.Root, "shader_cache.bin")))
                return output.Fail($"ufc3.toml keeps the shader cache in {ShaderCache.CacheFile}. Remove its ufc3_shader_cache line, then set up again.");

            if (Paths.AssetsReady && ShaderCache.Current)
            {
                output.Progress(1, "Already built");
                return 0;
            }
            if (Updater.GameRunning()) return output.Fail("Close the game, then set up again.");
            if (!ClearStaleLock()) return output.Fail("Another setup or mod pack change is still running. Wait for it to finish, then set up again.");
            using var guard = StagedChange.Exclusive();

            if (!Paths.AssetsReady)
            {
                if (string.IsNullOrWhiteSpace(iso)) return output.Fail("The game files are not here yet. Choose your disc image (.iso), then set up again.");
                if (!Extract(iso, output)) return 1;
            }

            const string Building = "Building the shader cache";
            output.Progress(DiscShare, Building);
            var r = ShaderCache.EnsurePresent(Paths.Assets, new DirectProgress<string>(l => output.Progress(DiscShare, Building + ": " + l)));
            if (!r.Ok) return output.Fail("The shader cache could not be built.\n" + r.Message);
            output.Progress(1, "Ready to play");
            return 0;
        }
        catch (Exception ex) { return output.Fail(ex.Message); }
    }

    /// <summary>False when it failed, with the reason printed. Problems with the image itself send the player back to pick another.</summary>
    static bool Extract(string iso, Output output)
    {
        if (!File.Exists(iso)) { output.WrongDisc("This file is not there any more. Choose your disc image again."); return false; }
        var last = Stopwatch.StartNew();
        double shown = -1;
        var progress = new DirectProgress<(string File, double Done)>(p =>
        {
            // One line per 8 MB block is more than anyone reads. The last report has no file name.
            if (p.File.Length == 0 || shown >= 0 && last.ElapsedMilliseconds < 250) return;
            shown = Math.Clamp(p.Done, 0, 1);
            last.Restart();
            output.Progress(shown * DiscShare, shown == 0 ? "Reading the disc image" : "Copying the game files: " + p.File);
        });
        try { Setup.ImportIso(iso, Paths.Assets, progress, CancellationToken.None); return true; }
        catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException) { output.WrongDisc(ex.Message); return false; }
    }

    /// <summary>Starts the game and waits for it, like --native without its dialogs: a problem becomes an exit code that
    /// RecompLauncher shows a message for. Crash codes are passed on so it can offer its report.</summary>
    public static int Play()
    {
        try
        {
            if (!Paths.AssetsReady) return NotSetUpExitCode;
            ClearStaleLock();
            NativeRenderer.MigrateToml();
            NativeRenderer.DisableLeftoverReShade();
            if (NativeRenderer.PrepareCache() != null) return NativeRenderer.CacheMissingExitCode;
            int code = NativeRenderer.Wait(NativeRenderer.Launch());
            // The game refused the cache: without its stamp the next Play builds it again.
            if (code == NativeRenderer.CacheMissingExitCode) File.Delete(ShaderCache.StampFile);
            if (code is NativeRenderer.DeviceFailedExitCode or NativeRenderer.CacheMissingExitCode or < -1) return code;
            if (code != 0) NativeRenderer.Log($"game exit code {code}");
            return 0;
        }
        catch (Exception ex)
        {
            NativeRenderer.Log("ERROR: could not start the game: " + ex.Message);
            Console.Error.WriteLine(ex.Message);
            return StartFailedExitCode;
        }
    }

    /// <summary>A power cut can leave the operation lock behind, and every later start would fail on it. A lock that is in use
    /// can't be deleted: false.</summary>
    static bool ClearStaleLock()
    {
        try { File.Delete(Path.Combine(Paths.Root, StagedChange.LockName)); return true; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
    }

    static bool Same(string a, string b) => string.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(a)),
        Path.TrimEndingDirectorySeparator(Path.GetFullPath(b)), StringComparison.OrdinalIgnoreCase);

    /// <summary>Progress&lt;T&gt; hands reports to the thread pool, which can print them late or out of order.</summary>
    sealed class DirectProgress<T>(Action<T> show) : IProgress<T>
    {
        public void Report(T value) => show(value);
    }

    /// <summary>What RecompLauncher reads: UTF-8 lines, "progress 0.42 text", "wrong-input id reason", and the reason for a
    /// failure last. The cache tool's lines come from other threads.</summary>
    sealed class Output : IDisposable
    {
        readonly TextWriter w = TextWriter.Synchronized(
            new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });

        static string OneLine(string s) => s.ReplaceLineEndings(" ").Trim();

        public void Progress(double done, string text) => w.WriteLine(FormattableString.Invariant($"progress {done:0.###} {OneLine(text)}"));

        public void WrongDisc(string reason)
        {
            NativeRenderer.Log("prepare: disc image refused: " + OneLine(reason));
            w.WriteLine("wrong-input game " + OneLine(reason));
        }

        public int Fail(string reason)
        {
            NativeRenderer.Log("prepare FAILED: " + OneLine(reason));
            w.WriteLine(reason);
            return 1;
        }

        public void Dispose() => w.Dispose();
    }
}
