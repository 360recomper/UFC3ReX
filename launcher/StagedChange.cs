using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace UFC3Launcher;

/// <summary>One writer. Publish the complete undo plan before changing any destination.
/// Moving pending to history commits. A pending plan always rolls back, never forward.</summary>
internal sealed class StagedChange
{
    internal sealed record Step(string Path, string? Before, string? After);
    internal sealed record Input(string Path, string? Before, Func<Stream>? Open, string? Expected = null);
    sealed record Journal(string Root, string Kind, string Id, string? Music, List<Step> Steps);
    string? Music => kind == "pack" ? ModPack.MusicRoot() : null;
    readonly string root, prefix, kind, receipt;
    readonly Func<string, bool> allowed;
    readonly StringComparer names = StringComparer.OrdinalIgnoreCase;
    string Pending => prefix + "pending";
    static bool Exists(string path)
    {
        NoLinks(path);
        return Directory.Exists(path) || File.Exists(path);
    }
    // Keep an independent witness at the launcher root. A moved mods_root or a
    // replayed history directory must not silently bypass or initiate rollback.
    internal bool Interrupted => Exists(receipt) || Exists(Pending);

    internal StagedChange(string folder, string kind, Func<string, bool> permitted)
    {
        this.kind = kind;
        receipt = Path.Combine(Paths.Root, ".ufc3-" + kind + "-active");
        root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder));
        prefix = Path.Combine(root, ".ufc3-" + kind + "-");
        allowed = permitted;
    }

    internal static void Validate(string rel)
    {
        foreach (var p in rel.Split('/'))
            if (p.Length == 0 || p.EndsWith('.') || p.EndsWith(' ') || p.Contains('~') ||
                p.Contains('\\') || p.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                Regex.IsMatch(p, @"^(CON|NUL|AUX|PRN|COM[0-9¹²³]|LPT[0-9¹²³]) *(?:\.|$)", RegexOptions.IgnoreCase))
                throw new InvalidDataException("Unsafe path " + rel);
    }

    static void NoLinks(string path)
    {
        for (string? p = Path.GetFullPath(path); p != null; p = Path.GetDirectoryName(p))
        {
            try
            {
                if ((File.GetAttributes(p) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidDataException("Linked path requires manual review " + p);
            }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { }
        }
    }

    internal string Resolve(string rel)
    {
        Validate(rel);
        string p = Path.Combine(root, rel);
        NoLinks(p);
        if (Directory.Exists(p)) throw new IOException("Expected a file at " + p);
        return p;
    }

    internal static string Hash(Stream stream) => Convert.ToHexString(SHA256.HashData(stream));
    internal static string? Digest(string p)
    {
        NoLinks(p);
        try { using var f = File.OpenRead(p); return Hash(f); }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
    }

    static void Match(string p, string? expected)
    {
        if (Digest(p) != expected) throw new IOException("Changed file requires review " + p);
    }

    internal const string LockName = ".ufc3-operation-lock";
    internal static FileStream Exclusive()
    {
        NoLinks(Paths.Root);
        return new FileStream(Path.Combine(Paths.Root, LockName), FileMode.CreateNew,
            FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
    }

    FileStream Lock()
    {
        NoLinks(root);
        Directory.CreateDirectory(root);
        return new FileStream(prefix + "lock", FileMode.CreateNew, FileAccess.ReadWrite,
            FileShare.None, 1, FileOptions.DeleteOnClose);
    }

    void ValidatePaths(IEnumerable<string> paths)
    {
        var seen = new HashSet<string>(names);
        foreach (var rel in paths)
        {
            Resolve(rel);
            if (!allowed(rel) || !seen.Add(rel)) throw new InvalidDataException("Unexpected or duplicate path " + rel);
        }
        foreach (var rel in seen)
            for (int i = rel.IndexOf('/'); i >= 0; i = rel.IndexOf('/', i + 1))
                if (seen.Contains(rel[..i])) throw new InvalidDataException("Conflicting paths " + rel);
    }

    static void Stage(Stream src, string path, CancellationToken ct)
    {
        using var dst = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        var buffer = new byte[65536];
        int n;
        while ((n = src.Read(buffer)) > 0)
        {
            ct.ThrowIfCancellationRequested();
            dst.Write(buffer, 0, n);
        }
        dst.Flush(true);
    }

    // The final input is the record or version marker. Recheck compatibility under the lock.
    internal string Apply(List<Input> inputs, Action preflight, CancellationToken ct,
        Action<string, double> progress, Action<string,string>? validateStaged = null, bool checkOnly = false, Action? beforeCommit = null)
    {
        ct.ThrowIfCancellationRequested();
        if (Interrupted) throw new IOException("Recovery required at " + Pending);
        ValidatePaths(inputs.Select(x => x.Path));
        preflight();
        ct.ThrowIfCancellationRequested();
        using var exclusive = Exclusive();
        using var guard = Lock();
        if (Interrupted) throw new IOException("Recovery required at " + Pending);
        var id = Guid.NewGuid().ToString("N");
        var music = Music;
        var stage = prefix + "stage-" + id;
        var history = prefix + "history-" + id;
        Directory.CreateDirectory(stage);
        var plan = new List<Step>();
        var scratch = new List<string>();
        string token;
        try
        {
            foreach (var input in inputs)
            {
                ct.ThrowIfCancellationRequested();
                progress("Staging " + input.Path, .5 * plan.Count / inputs.Count);
                Match(Resolve(input.Path), input.Before);
                string? after = null;
                if (input.Open != null)
                {
                    string temp = Path.Combine(stage, "new-" + plan.Count);
                    scratch.Add(temp);
                    using var src = input.Open();
                    Stage(src, temp, ct);
                    after = Digest(temp) ?? throw new IOException("Missing staged bytes");
                    if (input.Expected != null && after != input.Expected) throw new InvalidDataException("Unverified " + input.Path);
                    validateStaged?.Invoke(input.Path, temp);
                    if (after == input.Before) File.Delete(temp);
                }
                plan.Add(new(input.Path, input.Before, after));
            }
            byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(new Journal(root, kind, id, music, plan));
            var journal = Path.Combine(stage, Convert.ToHexString(SHA256.HashData(bytes)) + ".json");
            token = id + Path.GetFileNameWithoutExtension(journal);
            scratch.Add(journal);
            Stage(new MemoryStream(bytes), journal, ct);
            preflight();
            ct.ThrowIfCancellationRequested();
            if (checkOnly) return "Verified. No changes applied.";
            // Publish the witness before any destination write. Both directories
            // stay on their own volumes, even with a relocated mods folder.
            string witness = receipt + "-" + id;
            try
            {
                Stage(new MemoryStream(System.Text.Encoding.ASCII.GetBytes(token)), witness, ct);
                File.Move(witness, receipt);
            }
            finally { if (File.Exists(witness)) File.Delete(witness); }
            Directory.Move(stage, Pending);
        }
        finally
        {
            if (Directory.Exists(stage) && !File.Exists(receipt))
            {
                foreach (var p in scratch) File.Delete(p);
                Directory.Delete(stage);
            }
        }
        try
        {
            for (int i = 0; i < plan.Count; i++)
            {
                var s = plan[i];
                progress("Applying " + s.Path, .5 + .5 * i / plan.Count);
                ct.ThrowIfCancellationRequested();
                string dest = Resolve(s.Path), old = Backup(s.Path, i, id);
                string next = Path.Combine(Pending, "new-" + i);
                Match(dest, s.Before);
                if (s.Before == s.After) continue;
                Match(next, s.After);
                Match(old, null);
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                if (s.After == null) File.Move(dest, old);
                else if (s.Before == null) File.Move(next, dest);
                else File.Replace(next, dest, old);
                Match(dest, s.After);
                Match(old, s.Before);
            }
            progress("Verifying", 1);
            foreach (var s in plan) Match(Resolve(s.Path), s.After);
            ct.ThrowIfCancellationRequested();
            if (File.ReadAllText(receipt) != token) throw new IOException("Recovery receipt changed.");
            Match(Path.Combine(Pending, token[32..] + ".json"), token[32..]);
            beforeCommit?.Invoke();
            ct.ThrowIfCancellationRequested();
            Directory.Move(Pending, history);
        }
        catch (Exception failure)
        {
            try { Undo(); }
            catch (Exception undo)
            {
                throw new IOException("Recovery required at " + Pending + ". " + undo.Message, failure);
            }
            throw;
        }
        // A failed receipt cleanup after commit must never reverse an accepted update.
        File.Delete(receipt);
        return history;
    }

    internal void Recover(Action? requireIdle = null)
    {
        if (!Interrupted) throw new InvalidOperationException("No pending transaction.");
        using var exclusive = Exclusive();
        using var guard = Lock();
        requireIdle?.Invoke();
        Undo();
    }

    // A mapped Windows executable prevents its parent directory being renamed.
    // Keep the running image beside the journal so the final rename remains atomic.
    bool Launcher(string path) => kind == "program" && path == Updater.LauncherName;
    string Backup(string path, int i, string id)
    {
        string legacy = Path.Combine(Pending, "old-" + i);
        return Launcher(path) && !Exists(legacy) ? prefix + "launcher-" + id + ".bak" : legacy;
    }
    string Withdrawn(string path, int i, string id) => Launcher(path)
        ? prefix + "withdrawn-" + id + ".bak" : Path.Combine(Pending, "withdrawn-" + i);

    void Undo()
    {
        NoLinks(receipt);
        string token = File.ReadAllText(receipt);
        if (token.Length != 96 || !token.All(Uri.IsHexDigit)) throw new InvalidDataException("Invalid recovery receipt.");
        string id = token[..32], hash = token[32..];
        string[] candidates = { Pending, prefix + "stage-" + id, prefix + "history-" + id, prefix + "rolled-back-" + id };
        string location = candidates.Where(Exists).SingleOrDefault()
            ?? throw new IOException("Check the original transaction folder and mods_root. Keep the recovery receipt.");
        string p = Path.Combine(location, hash + ".json");
        NoLinks(p);
        byte[] data = File.ReadAllBytes(p);
        if (Convert.ToHexString(SHA256.HashData(data)) != hash) throw new InvalidDataException("Recovery journal mismatch.");
        var journal = JsonSerializer.Deserialize<Journal>(data) ?? throw new InvalidDataException("Unreadable recovery plan.");
        if (!names.Equals(root, journal.Root) || kind != journal.Kind || id != journal.Id)
            throw new InvalidDataException("Different recovery target.");
        var plan = journal.Steps;
        ValidatePaths(plan.Select(s => s.Path));
        static bool Valid(string? h) => h == null || h.Length == 64 && h.All(Uri.IsHexDigit);
        if (plan.Count == 0 || plan[^1].Path != (kind == "program" ? "version.txt" : "modpack-installed.json") ||
            plan.Any(s => !Valid(s.Before) || !Valid(s.After)) ||
            (kind == "program" && (!plan.Any(s => s.Path == Updater.LauncherName) ||
                !plan.Any(s => s.Path == "ufc3.exe") || plan.Any(s => (s.Before == null && s.Path != "version.txt") || s.After == null))))
            throw new InvalidDataException("Incomplete recovery plan.");
        if (location != Pending)
        {
            // Interrupted just before publication or after the final rename.
            bool committed = location == prefix + "history-" + id;
            foreach (var s in plan) Match(Resolve(s.Path), committed ? s.After : s.Before);
            File.Delete(receipt);
            return;
        }
        if (!names.Equals(journal.Music, Music))
            throw new IOException("Restore the original music folder setting before recovery.");
        // Verify the whole rollback before touching any destination. In particular
        // do not downgrade a launcher if a different game image appeared.
        for (int i = 0; i < plan.Count; i++)
        {
            var s = plan[i];
            string dest = Resolve(s.Path);
            var current = Digest(dest);
            if (current == s.Before) continue;
            if (current != null && (current != s.After || Exists(Path.Combine(Pending, "new-" + i))))
                throw new IOException("Keep external edit at " + dest);
            Match(Backup(s.Path, i, id), s.Before);
            Match(Withdrawn(s.Path, i, id), null);
        }
        // Republish the source version or record only after its contents are restored.
        for (int i = 0; i < plan.Count; i++)
        {
            var s = plan[i];
            string dest = Resolve(s.Path), old = Backup(s.Path, i, id);
            string saved = Withdrawn(s.Path, i, id);
            var current = Digest(dest);
            if (current == s.Before) continue;
            if (current != null && s.Before == null && File.Exists(Path.Combine(Pending, "new-" + i)))
                throw new IOException("Unmanaged file appeared at " + dest);
            if (current != null && current != s.After) throw new IOException("Keep external edit at " + dest);
            Match(old, s.Before);
            Match(saved, null);
            if (Launcher(s.Path))
            {
                // Windows can read a running backup but cannot replace from it.
                string restore = Path.Combine(Pending, "restore-" + Guid.NewGuid().ToString("N"));
                File.Copy(old, restore);
                Match(restore, s.Before);
                old = restore;
            }
            if (current == null) File.Move(old, dest);
            else if (s.Before == null) File.Move(dest, saved);
            else File.Replace(old, dest, saved);
            Match(dest, s.Before);
        }
        foreach (var s in plan) Match(Resolve(s.Path), s.Before);
        Directory.Move(Pending, prefix + "rolled-back-" + id);
        File.Delete(receipt);
    }
}
