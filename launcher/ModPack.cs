using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace UFC3Launcher;

/// <summary>Only digest-matched managed files can be replaced or removed.</summary>
public static class ModPack
{
    public class Manifest
    {
        public string Name { get; set; } = "";
        public string Version { get; set; } = "";
        public string Game { get; set; } = "";
        [JsonPropertyName("requires_launcher")] public string RequiresLauncher { get; set; } = "";
        public string Description { get; set; } = "";
        public int Files { get; set; }
    }

    public class Record
    {
        public string Name { get; set; } = "";
        public string Version { get; set; } = "";
        public string Installed { get; set; } = "";
        public List<string> Files { get; set; } = new();
        public Dictionary<string, string>? Digests { get; set; }
        /// <summary>Files that existed before the install and were moved to the backup folder.</summary>
        public List<string> Backed { get; set; } = new();
        public Dictionary<string, string>? BackupDigests { get; set; }
    }

    /// <summary>A pack that passed the checks: what it is and which zip entries to extract.</summary>
    public class Checked
    {
        public Manifest Info = new();
        public List<(ZipArchiveEntry Entry, string Rel)> Entries = new();
        public List<string> Warnings = new();
        internal Dictionary<string, string> VerifiedSounds = new(StringComparer.Ordinal);
    }

    static readonly JsonSerializerOptions Json = new()
    {
        PropertyNameCaseInsensitive = true, WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
    };
    const string RecordName = "modpack-installed.json";
    const string BackupName = ".modpack-backup";
    public static string RecordPath => Path.Combine(Paths.Mods, RecordName);

    /// <summary>merge7: the exe runs Blood and Guts, bare knuckle and the attire picker only with this file in the
    /// mods folder (src/mod_pack.h; every pack build writes it). First line starts with <see cref="MarkerMagic"/>.</summary>
    public const string MarkerName = "ufc3_modpack.marker";
    public const string MarkerMagic = "UFC3-MODPACK-MARKER";
    public static bool MarkerPresent
    {
        get
        {
            try
            {
                var p = Path.Combine(Paths.Mods, MarkerName);
                if (!File.Exists(p)) return false;
                using var r = new StreamReader(p);
                return (r.ReadLine() ?? "").StartsWith(MarkerMagic, StringComparison.Ordinal);
            }
            catch { return false; }
        }
    }

    public static Record? Installed()
    {
        try { return ReadRecord(Transaction(Paths.Mods).Resolve(RecordName)); }
        catch { return null; }
    }

    /// <summary>Path of a "mods/..." zip entry relative to the mods folder, "" for a folder entry, or null when the
    /// entry is not under mods/. Throws on anything that could leave the mods folder (zip-slip).</summary>
    public static string? SafeRel(string entryName)
    {
        var n = entryName.Replace('\\', '/');
        if (n.Split('/').Contains("..") || n.Contains(':') || n.StartsWith('/'))
            throw new InvalidDataException("Unsafe path in the pack: " + entryName);
        if (!n.StartsWith("mods/", StringComparison.OrdinalIgnoreCase)) return null;
        var rel = n[5..];
        if (rel.Length == 0 || rel.EndsWith('/')) return "";
        StagedChange.Validate(rel);
        var parts = rel.Split('/');
        if (parts.Any(p => p == "." || p == ""))
            throw new InvalidDataException("Unsafe path in the pack: " + entryName);
        // Resolve against one fixed root later, at the transaction boundary.
        // the launcher's own bookkeeping is not a pack's to overwrite
        if (parts[0].StartsWith(".ufc3-", StringComparison.OrdinalIgnoreCase) ||
            parts[0].Equals(BackupName, StringComparison.OrdinalIgnoreCase) ||
            parts[0].Equals(RecordName, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Unsafe path in the pack: " + entryName);
        return string.Join('/', parts);
    }

    /// <summary>Reads and checks the zip; throws InvalidDataException with a plain message when it can't be installed.</summary>
    public static Checked Check(ZipArchive zip)
    {
        if (zip.Entries.Count(e => Names.Equals(e.FullName, "modpack.json")) != 1)
            throw new InvalidDataException("This isn't the mod pack. Choose the zip named UltimateDreamBattle-ModPack and leave it zipped.");
        var mf = zip.GetEntry("modpack.json") ?? throw new InvalidDataException("This is not a mod pack for this game (modpack.json is missing).");
        var res = new Checked();
        try
        {
            using var s = mf.Open();
            res.Info = JsonSerializer.Deserialize<Manifest>(s, Json) ?? throw new InvalidDataException("empty");
        }
        catch (Exception ex) when (ex is JsonException or InvalidDataException)
        { throw new InvalidDataException("modpack.json is damaged or not valid."); }
        var m = res.Info;
        if (!Names.Equals(m.Game, "UFC3"))
            throw new InvalidDataException($"This mod pack is for \"{(m.Game == "" ? "an unknown game" : m.Game)}\", not this game.");
        if (string.IsNullOrWhiteSpace(m.Name)) throw new InvalidDataException("modpack.json has no name.");
        foreach (var e in zip.Entries)
        {
            var rel = SafeRel(e.FullName);
            if (!string.IsNullOrEmpty(rel)) res.Entries.Add((e, rel));
        }
        if (res.Entries.Count == 0) throw new InvalidDataException("The pack has no files in mods\\.");
        if (m.Files != res.Entries.Count)
            throw new InvalidDataException($"The pack should hold {m.Files} files but has {res.Entries.Count}: the download is incomplete or damaged.");
        if (m.RequiresLauncher != "" &&
            (AppVersion.Parse(m.RequiresLauncher) == null || AppVersion.Newer(m.RequiresLauncher, AppVersion.Launcher)))
            throw new InvalidDataException($"Incompatible launcher requirement {m.RequiresLauncher} (current {AppVersion.Launcher}).");
        if (res.Entries.Select(e => e.Rel).Distinct(Names).Count() != res.Entries.Count)
            throw new InvalidDataException("Duplicate pack paths.");
        var root = Paths.Mods;
        var music = MusicDir();
        foreach (var (entry, rel) in res.Entries)
        {
            string? hash = null;
            // Only read audio with the exact screened path and declared length.
            if (PackPins.Expected(rel, entry.Length) != null && !MusicLocation(root, rel, music))
            {
                using var sound = entry.Open();
                hash = StagedChange.Hash(sound);
            }
            if (Protected(root, rel, music, entry.Length, hash))
                throw new InvalidDataException("Protected music or unverified game sound " + rel);
            if (hash != null) res.VerifiedSounds.Add(rel, hash);
        }
        return res;
    }

    /// <summary>Opens the chosen zip. A download that stopped early has no end record: say so in plain words.</summary>
    static ZipArchive OpenZip(string zipPath)
    {
        try { return ZipFile.OpenRead(zipPath); }
        catch (InvalidDataException ex)
        { throw new InvalidDataException("This zip is incomplete or damaged. Download the mod pack again and wait until it finishes.", ex); }
    }

    /// <summary>Checks a zip file and returns what it holds (for showing before install).</summary>
    public static (Manifest Info, int Files, List<string> Warnings) Inspect(string zipPath)
    {
        using var z = OpenZip(zipPath);
        var c = Check(z);
        return (c.Info, c.Entries.Count, c.Warnings);
    }

    static readonly StringComparer Names = StringComparer.OrdinalIgnoreCase;
    static string? MusicDir() => new Toml().Get("ufc3_fighter_music_dir");
    internal static string MusicRoot() => MusicDir() is string dir && !string.IsNullOrWhiteSpace(dir)
        ? Path.GetFullPath(dir, Paths.Root) : Path.Combine(Paths.Mods, "music");
    static bool MusicLocation(string root, string rel, string? dir)
    {
        var name = Path.GetFileName(rel);
        return Names.Equals(rel, "DAT/chara/278/278.pac.off.npy") ||
            Names.Equals(rel, "DAT/sound/sound.pck") ||
            rel.Split('/').Contains("music", Names) ||
            Names.Equals(name, "fighter_music.toml") || Names.Equals(name, "menu_playlist.toml") ||
            (!string.IsNullOrWhiteSpace(dir) && Path.GetFullPath(rel, root).StartsWith(
                Path.GetFullPath(dir, Paths.Root).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar,
                StringComparison.OrdinalIgnoreCase));
    }

    // Metadata-only inventory checks use the same decision as inspection and installation.
    internal static bool Protected(string root, string rel, string? dir, long length, string? hash)
    {
        if (MusicLocation(root, rel, dir)) return true;
        // Only this exact packaged theme is eligible. Personal music stays protected.
        if (rel == "DAT/sound/vale_tudo/pridegp_main.m4a")
            return hash == null || GameSounds.Expected(rel, length) != hash;
        string ext = Path.GetExtension(rel);
        if (Names.Equals(ext, ".wav") || Names.Equals(ext, ".pck") || Names.Equals(ext, ".wem"))
            return hash == null || PackPins.Expected(rel, length) != hash;
        return new[] { ".m4a", ".mp3", ".flac", ".aac", ".ogg", ".wma", ".opus", ".aif", ".aiff", ".m4b", ".mp4", ".m3u", ".m3u8", ".pls", ".bnk" }.Contains(ext, Names);
    }

    static Record ReadRecord(string path)
    {
        var r = JsonSerializer.Deserialize<Record>(File.ReadAllText(path), Json);
        if (r?.Files == null || r.Backed == null) throw new InvalidDataException("Invalid pack record.");
        foreach (var list in new[] { r.Files, r.Backed })
        {
            for (int i = 0; i < list.Count; i++)
            {
                var rel = SafeRel("mods/" + list[i]);
                if (string.IsNullOrEmpty(rel)) throw new InvalidDataException("Invalid pack record path.");
                list[i] = rel;
            }
            if (list.Distinct(Names).Count() != list.Count) throw new InvalidDataException("Duplicate pack record paths.");
        }
        if (r.Digests != null && (r.Digests.Count != r.Files.Count ||
            r.Files.Any(f => !r.Digests.TryGetValue(f, out var hash) || hash?.Length != 64 || !hash.All(Uri.IsHexDigit))))
            throw new InvalidDataException("Incomplete digest record.");
        if (r.Digests != null && r.Backed.Count != 0 &&
            (r.BackupDigests == null || r.BackupDigests.Count != r.Backed.Count ||
             r.Backed.Any(f => !r.Files.Contains(f, Names) || !r.BackupDigests.TryGetValue(f, out var hash) ||
                 hash?.Length != 64 || !hash.All(Uri.IsHexDigit))))
            throw new InvalidDataException("Incomplete backup record.");
        return r;
    }

    static StagedChange Transaction(string root) => new(root, "pack", name =>
        name == RecordName || SafeRel("mods/" + name) == name);
    public static bool Pending => Transaction(Paths.Mods).Interrupted;
    public static void Recover() => Recover(null);
    internal static void Recover(Action? requireIdle) => Transaction(Paths.Mods).Recover(requireIdle);

    public static string Install(string zipPath, Action<string, double> progress, CancellationToken ct, Action? requireIdle = null)
    {
        ct.ThrowIfCancellationRequested();
        using var zip = OpenZip(zipPath);
        return Change(Check(zip), progress, ct, requireIdle);
    }

    public static string Uninstall(Action<string, double> progress, CancellationToken ct = default, Action? requireIdle = null)
        => Change(null, progress, ct, requireIdle);

    static string Change(Checked? pack, Action<string, double> progress, CancellationToken ct, Action? requireIdle)
    {
        ct.ThrowIfCancellationRequested();
        var root = Paths.Mods;
        static bool Within(string child, string parent) =>
            Names.Equals(Path.TrimEndingDirectorySeparator(child), Path.TrimEndingDirectorySeparator(parent)) ||
            child.StartsWith(parent.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
        if (Within(Paths.Root, root) || Within(root, Paths.UserData) || Within(Paths.UserData, root) ||
            Within(root, Paths.Assets) || Within(Paths.Assets, root))
            throw new IOException("Separate the mods folder from the program, saves and game assets before continuing.");
        var tx = Transaction(root);
        var music = MusicDir();
        if (tx.Interrupted) throw new IOException("Recover the pending pack first.");
        var record = tx.Resolve(RecordName);
        var prior = StagedChange.Digest(record);
        var old = prior == null ? null : ReadRecord(record);
        if (old == null && pack == null) throw new InvalidOperationException("No recorded pack to remove.");

        var next = new Record { Name = pack?.Info.Name ?? "", Version = pack?.Info.Version ?? "",
            Installed = DateTime.Now.ToString("yyyy-MM-dd HH:mm"), Digests = new() };
        var incoming = (pack?.Entries ?? new()).ToDictionary(e => e.Rel, e => e.Entry, Names);
        var changes = new List<StagedChange.Input>();
        var held = new List<string>();
        var backedPaths = (old?.Backed ?? new()).ToHashSet(Names);
        // A bare filename list is insufficient proof. Bind a released install to its
        // full marker, then verify each recorded member independently.
        bool legacy = old is { Digests: null, Version: "1.3.0" or "v1.3.0" } &&
            old.Files.Contains(MarkerName, Names) &&
            StagedChange.Digest(tx.Resolve(MarkerName)) == PackPins.Legacy(MarkerName);
        var recorded = (old?.Files ?? new()).ToHashSet(Names);
        var conflicts = new List<string>();
        var originals = new Dictionary<string, string>(Names);
        var paths = (old?.Files ?? new()).Concat(old?.Backed ?? new()).Concat(incoming.Keys).Distinct(Names);
        foreach (string rel in paths)
        {
            ct.ThrowIfCancellationRequested();
            bool backed = backedPaths.Contains(rel);
            bool replacing = incoming.TryGetValue(rel, out var entry);
            var expected = pack?.VerifiedSounds.GetValueOrDefault(rel);
            if (entry != null && Protected(root, rel, music, entry.Length, expected))
                throw new InvalidDataException("Protected file " + rel);
            string dst = tx.Resolve(rel);
            bool exists = File.Exists(dst);
            string? owned = old?.Digests?.GetValueOrDefault(rel);
            bool released = legacy && recorded.Contains(rel);
            if (released) owned = PackPins.Legacy(rel);
            // Existing, recorded v1.3.0 bank bytes may differ from incoming screened bytes.
            // Configured music roots and the two R1 holds override both catalogs.
            bool protectedFile = MusicLocation(root, rel, music) ||
                (!(released && owned != null) &&
                 Protected(root, rel, music, exists ? new FileInfo(dst).Length : -1, owned));
            if (protectedFile && exists)
            {
                if (replacing || Names.Equals(rel, MarkerName)) conflicts.Add(rel);
                else held.Add(rel);
                continue;
            }
            string? before = StagedChange.Digest(dst);
            bool managed = before != null && owned == before;
            if (Names.Equals(rel, MarkerName) && old?.Digests == null && recorded.Contains(rel) && !legacy)
                managed = before == StagedChange.Hash(new MemoryStream(System.Text.Encoding.UTF8.GetBytes(MarkerMagic)));
            if (before != null && !managed)
            {
                if (replacing || Names.Equals(rel, MarkerName)) conflicts.Add(rel);
                else held.Add(rel);
                continue;
            }
            if (backed)
            {
                // Carry the original through subsequent upgrades without consuming it.
                string backup = tx.Resolve(BackupName + "/" + rel);
                string hash = StagedChange.Digest(backup) ?? throw new IOException("Missing legacy backup for " + rel);
                if (old?.BackupDigests != null && old.BackupDigests.GetValueOrDefault(rel) != hash)
                    throw new IOException("Changed original backup for " + rel);
                originals.Add(backup, hash);
                if (!replacing)
                {
                    changes.Add(new(rel, before, () => File.OpenRead(backup), hash));
                    continue;
                }
                if (!managed) { conflicts.Add(rel); continue; }
                next.Backed.Add(rel);
                (next.BackupDigests ??= new()).Add(rel, hash);
            }
            if (protectedFile && !replacing) continue;
            if (entry != null)
            {
                changes.Add(new(rel, before, entry.Open, expected));
                next.Files.Add(rel);
            }
            else if (managed) changes.Add(new(rel, before, null));
        }
        if (conflicts.Count == 1)
            throw new IOException("Preserved a local or unverified file. Review this path before retrying. " + conflicts[0]);
        if (conflicts.Count > 1)
            throw new IOException($"Preserved {conflicts.Count} local or unverified files. " +
                "Review these paths before retrying. " + string.Join(", ", conflicts.Take(8)) +
                (conflicts.Count > 8 ? " …" : ""));
        changes.Add(new(RecordName, prior, pack == null ? null :
            () => new MemoryStream(JsonSerializer.SerializeToUtf8Bytes(next, Json))));
        void CheckState()
        {
            requireIdle?.Invoke();
            if (Updater.Pending) throw new IOException("Recover the program first.");
            foreach (var (path, hash) in originals)
                if (StagedChange.Digest(path) != hash) throw new IOException("Changed original backup " + path);
            if (!Names.Equals(root, Paths.Mods)) throw new IOException("Mods folder changed.");
            if (!Names.Equals(music, MusicDir())) throw new IOException("Music folder changed.");
        }
        void Preflight()
        {
            CheckState();
            if (StagedChange.Digest(record) != prior) throw new IOException("Pack record changed.");
        }
        string history = tx.Apply(changes, Preflight, ct, progress, (rel, path) =>
        {
            if (!incoming.ContainsKey(rel)) return;
            if (Names.Equals(rel, MarkerName))
            {
                using var reader = new StreamReader(path);
                if (reader.ReadLine()?.StartsWith(MarkerMagic, StringComparison.Ordinal) != true)
                    throw new InvalidDataException("Invalid pack marker.");
            }
            next.Digests.Add(rel, StagedChange.Digest(path)!);
        }, beforeCommit: CheckState);
        string summary = pack == null ? "Removed tracked pack files." : $"Installed {next.Name} {next.Version}.";
        return $"{summary} Preserved {held.Count} local or unverified files. History in {history}";
    }
}
