using System.Text;

namespace UFC3Launcher;

/// <summary>The menu playlist (Music tab, MENU PLAYLIST): &lt;music folder&gt;\menu_playlist.toml, read by the game
/// (src/menu_jukebox.h). Songs the player adds are copied to &lt;music folder&gt;\menu\; the games' own menu songs are
/// the files in &lt;music folder&gt;\menu_game\ listed by its songs.toml (decoded from the player's own game files by
/// mods_src/menu_music/menu_jukebox_songs.py). The whole music folder stays on this PC: the pack builder skips it.</summary>
public sealed class MenuPlaylist
{
    public sealed class Song
    {
        public string File = "";      // relative to the music folder (or absolute)
        public string Title = "";
        public string Source = "";
        public bool Game;             // one of the games' own menu songs
        public bool Hidden;
    }

    public bool Use = true, Shuffle = true, IncludeGame = true;
    public double Volume = 0.8;
    public List<Song> Songs = new();

    public static string FileIn(string dir) => Path.Combine(dir, "menu_playlist.toml");
    public static string GameDir(string dir) => Path.Combine(dir, "menu_game");
    public static string UserDir(string dir) => Path.Combine(dir, "menu");

    public static string FullPath(string dir, Song s) => Path.IsPathRooted(s.File) ? s.File : Path.GetFullPath(Path.Combine(dir, s.File));

    /// <summary>The saved playlist, with every game song from menu_game\songs.toml that is not in it yet appended
    /// (a fresh install starts with the whole built-in list, in songs.toml order).</summary>
    public static MenuPlaylist Load(string dir)
    {
        var p = new MenuPlaylist();
        var file = FileIn(dir);
        bool saved = System.IO.File.Exists(file);
        if (saved)
        {
            var (top, songs) = Parse(System.IO.File.ReadAllLines(file));
            p.Use = Bool(top, "use", true);
            p.Shuffle = Bool(top, "shuffle", true);
            p.IncludeGame = Bool(top, "include_game", true);
            if (top.TryGetValue("volume", out var v) && double.TryParse(v, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var d)) p.Volume = Math.Clamp(d, 0, 2);
            foreach (var s in songs)
                if (s.TryGetValue("file", out var f) && f.Length > 0)
                    p.Songs.Add(new Song { File = f, Title = s.GetValueOrDefault("title", ""), Source = s.GetValueOrDefault("source", ""),
                        Game = Bool(s, "game", false), Hidden = Bool(s, "hidden", false) });
        }
        var gameList = Path.Combine(GameDir(dir), "songs.toml");
        if (System.IO.File.Exists(gameList))
        {
            var known = new HashSet<string>(p.Songs.Select(s => s.File.Replace('\\', '/')), StringComparer.OrdinalIgnoreCase);
            foreach (var s in Parse(System.IO.File.ReadAllLines(gameList)).Songs)
            {
                if (!s.TryGetValue("file", out var f) || f.Length == 0) continue;
                var rel = "menu_game/" + f;
                if (!known.Add(rel)) continue;
                p.Songs.Add(new Song { File = rel, Title = s.GetValueOrDefault("title", f), Source = s.GetValueOrDefault("source", ""), Game = true });
            }
        }
        if (!saved) p.Use = false; // Adding a song or opting in enables menu playback.
        return p;
    }

    public bool HasGameSongs => Songs.Any(s => s.Game);

    /// <summary>Written to a temp file and renamed (the game may read it at any moment).</summary>
    public void Save(string dir)
    {
        Directory.CreateDirectory(dir);
        var sb = new StringBuilder();
        sb.Append("# Menu playlist, written by the launcher's Music tab. The game reads it (menu jukebox).\n");
        sb.Append("# Songs you add are copies in menu\\, the games' own menu songs are in menu_game\\. Local only: never in the mod pack.\n");
        sb.Append($"use = {B(Use)}\nshuffle = {B(Shuffle)}\ninclude_game = {B(IncludeGame)}\n");
        sb.Append("volume = " + Volume.ToString("0.##", System.Globalization.CultureInfo.InvariantCulture) + "\n");
        foreach (var s in Songs)
        {
            sb.Append("\n[[song]]\n");
            sb.Append($"file = {Q(s.File.Replace('\\', '/'))}\ntitle = {Q(s.Title)}\nsource = {Q(s.Source)}\n");
            if (s.Game) sb.Append("game = true\n");
            if (s.Hidden) sb.Append("hidden = true\n");
        }
        var file = FileIn(dir);
        var tmp = file + ".tmp";
        System.IO.File.WriteAllText(tmp, sb.ToString(), new UTF8Encoding(false));
        System.IO.File.Move(tmp, file, true);
    }

    /// <summary>Copies the player's file into menu\ (never moves or changes the original). Same name already there
    /// from another file: a number is added.</summary>
    public Song AddUserSong(string dir, string source)
    {
        var to = UserDir(dir);
        Directory.CreateDirectory(to);
        var name = Path.GetFileName(source);
        var dest = Path.Combine(to, name);
        // A file picked from menu\ itself gets its own copy too, so removing the row never deletes the picked file.
        bool inside = Path.GetFullPath(source).Equals(Path.GetFullPath(dest), StringComparison.OrdinalIgnoreCase);
        for (int n = 2; System.IO.File.Exists(dest) && (inside || !SameFile(dest, source)); n++)
            dest = Path.Combine(to, Path.GetFileNameWithoutExtension(name) + $" ({n})" + Path.GetExtension(name));
        if (!System.IO.File.Exists(dest)) System.IO.File.Copy(source, dest);
        var s = new Song { File = "menu/" + Path.GetFileName(dest), Title = Path.GetFileNameWithoutExtension(source), Source = "added by you" };
        Songs.Add(s);
        return s;
    }

    /// <summary>Takes a player song off the list. Returns our copy in menu\ when no other row uses it (null otherwise):
    /// the caller deletes it with DeleteCopy only after the playlist is saved, so a failed save never points at a deleted file.</summary>
    public string? RemoveUserSong(string dir, Song s)
    {
        if (s.Game) return null;
        Songs.Remove(s);
        var full = FullPath(dir, s);
        bool ours = Path.GetDirectoryName(full)?.TrimEnd('\\').Equals(Path.GetFullPath(UserDir(dir)).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase) == true;
        return ours && !Songs.Any(o => FullPath(dir, o).Equals(full, StringComparison.OrdinalIgnoreCase)) ? full : null;
    }

    public static void DeleteCopy(string? full)
    {
        if (full != null) try { System.IO.File.Delete(full); } catch { }
    }

    static bool SameFile(string a, string b)
    {
        if (new FileInfo(a).Length != new FileInfo(b).Length) return false;
        using var fa = System.IO.File.OpenRead(a);
        using var fb = System.IO.File.OpenRead(b);
        var ba = new byte[1 << 16]; var bb = new byte[1 << 16];
        while (true)
        {
            int na = fa.ReadAtLeast(ba, ba.Length, false), nb = fb.ReadAtLeast(bb, bb.Length, false);
            if (na != nb || !ba.AsSpan(0, na).SequenceEqual(bb.AsSpan(0, nb))) return false;
            if (na == 0) return true;
        }
    }

    static string B(bool v) => v ? "true" : "false";
    static string Q(string v) => "\"" + v.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\n", "\\n").Replace("\r", "\\r").Replace("\t", "\\t") + "\"";
    static bool Bool(Dictionary<string, string> d, string k, bool def) => d.TryGetValue(k, out var v) ? v == "true" : def;

    /// <summary>Just enough TOML for these two files: top-level key = value lines and [[song]] tables of them.</summary>
    internal static (Dictionary<string, string> Top, List<Dictionary<string, string>> Songs) Parse(IEnumerable<string> lines)
    {
        var top = new Dictionary<string, string>();
        var songs = new List<Dictionary<string, string>>();
        Dictionary<string, string>? cur = null;
        foreach (var raw in lines)
        {
            var l = raw.Trim();
            if (l.Length == 0 || l.StartsWith('#')) continue;
            if (l.StartsWith("[[")) { cur = l.StartsWith("[[song]]") ? new() : null; if (cur != null) songs.Add(cur); else cur = new(); continue; }
            if (l.StartsWith('[')) { cur = new(); continue; }   // another table: ignored
            int eq = l.IndexOf('=');
            if (eq <= 0) continue;
            var key = l[..eq].Trim();
            var val = Value(l[(eq + 1)..].Trim());
            (cur ?? top)[key] = val;
        }
        return (top, songs);
    }

    static string Value(string v)
    {
        if (v.StartsWith('"'))
        {
            var sb = new StringBuilder();
            for (int i = 1; i < v.Length; i++)
            {
                char c = v[i];
                if (c == '"') break;
                if (c == '\\' && i + 1 < v.Length) { char n = v[++i]; sb.Append(n switch { 'n' => '\n', 'r' => '\r', 't' => '\t', _ => n }); continue; }
                sb.Append(c);
            }
            return sb.ToString();
        }
        int hash = v.IndexOf('#');
        return (hash >= 0 ? v[..hash] : v).Trim();
    }
}
