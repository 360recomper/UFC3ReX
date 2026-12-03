using System.Text.Json;

namespace UFC3Launcher;

/// <summary>All paths are relative to the folder holding the launcher exe (the play folder with ufc3.exe).</summary>
public static class Paths
{
    public static readonly string Root =
        Path.GetDirectoryName(Environment.ProcessPath) ?? AppContext.BaseDirectory;
    public static string GameExe => Path.Combine(Root, "ufc3.exe");
    /// <summary>The plain x86-64 build in releases that ship two exes (Cpu.GameExeForThisCpu picks one).</summary>
    public static string CompatExe => Path.Combine(Root, "ufc3_compat.exe");
    public static string Config => Path.Combine(Root, "launcher.json");

    public static string Toml => Path.Combine(Root, "ufc3.toml");
    public static bool IsInstalled => File.Exists(GameExe);

    static string TomlPath(string key, string fallback)
    {
        try { var m = new UFC3Launcher.Toml().Get(key); if (!string.IsNullOrWhiteSpace(m)) return Path.GetFullPath(m, Root); }
        catch { }
        return fallback;
    }

    /// <summary>The game files (the extracted disc): game_data_root from ufc3.toml, else assets\ next to the exe.</summary>
    public static string Assets => TomlPath("game_data_root", Path.Combine(Root, "assets"));
    /// <summary>Saves and DLC: user_data_root from ufc3.toml, else userdata\ next to the exe.</summary>
    public static string UserData => TomlPath("user_data_root", Path.Combine(Root, "userdata"));
    /// <summary>Setup is done once the disc's default.xex is in the game files.</summary>
    public static bool AssetsReady => File.Exists(Path.Combine(Assets, "default.xex"));

    /// <summary>The game's mods folder: mods_root from ufc3.toml when set, else mods\ next to the exe.</summary>
    public static string Mods
    {
        get
        {
            try { var m = new UFC3Launcher.Toml().Get("mods_root"); if (!string.IsNullOrWhiteSpace(m)) return Path.GetFullPath(m, Root); }
            catch { }
            return Path.Combine(Root, "mods");
        }
    }
}

/// <summary>launcher.json next to the exe: launcher-only state (the game's own settings live in ufc3.toml).</summary>
public class Config
{
    // DLSS 5 was dropped with the emulated renderer (FINDINGS-native-only.md step 1b); its old launcher.json keys
    // (PlayWithDlss5, Dlss5Scale, ...) are ignored when read and dropped on the next save.

    /// <summary>Ask GitHub for a newer release when the launcher starts.</summary>
    public bool CheckForUpdates { get; set; } = true;

    static readonly JsonSerializerOptions Opts = new() { WriteIndented = true };

    public static Config Load()
    {
        try { return JsonSerializer.Deserialize<Config>(File.ReadAllText(Paths.Config)) ?? new(); }
        catch { return new(); }
    }

    public void Save() => File.WriteAllText(Paths.Config, JsonSerializer.Serialize(this, Opts));
}
