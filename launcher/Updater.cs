using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using System.IO.Compression;

namespace UFC3Launcher;

/// <summary>Offline private channel. Approval is an exact signed transition bound
/// to both builds and the archive. Feed claims, local metadata and caller hashes cannot grant trust.</summary>
public static class Updater
{
    public const string Repo = "360recomper/UFC3ReX";
    public const string LauncherName = "UFC3 Launcher.exe";
    const string Game = "ufc3.exe", Marker = "version.txt", Channel = "private";
    internal sealed record Build(string Channel, string Version, string Product, string[] Features,
        Dictionary<string, string> Components);
    internal sealed record Transition(Build From, Build To, string ArchiveHash, DateTimeOffset Expires);

    // Never take a trust key from a package, config or command line. No key provisioned here.
    static readonly string? ApprovalKey = null;
    public static bool Available => ApprovalKey != null && !RecompLauncher.Active;

    internal static Transition VerifyApproval(string path, string trustedPem)
    {
        var bytes = File.ReadAllBytes(path + ".approval.json");
        var signature = File.ReadAllBytes(path + ".sig");
        using var key = ECDsa.Create();
        key.ImportFromPem(trustedPem);
        Require(key.VerifyData(bytes, signature, HashAlgorithmName.SHA256), "Invalid private approval signature.");
        var approval = JsonSerializer.Deserialize<Transition>(bytes) ?? throw new InvalidDataException("Invalid approval.");
        Require(approval.Expires > DateTimeOffset.UtcNow, "Expired private approval.");
        return approval;
    }

    public static bool GameRunning() =>
        Process.GetProcessesByName("ufc3").Length > 0 || Process.GetProcessesByName("ufc3_compat").Length > 0;

    internal static void RequireIdle()
    {
        if (GameRunning()) throw new InvalidOperationException("Close the game first.");
    }

    static bool Component(string name) => !name.Contains('/') &&
        new[] { ".exe", ".dll", ".pdb" }.Contains(Path.GetExtension(name), StringComparer.OrdinalIgnoreCase)
        || name.Equals("pipelines_seed.bin", StringComparison.OrdinalIgnoreCase);
    internal static StagedChange Transaction => new(Paths.Root, "program", n => Component(n) || n == Marker || PublicRelease.Contains(n));
    // RecompLauncher replaces the program files itself: rolling back over them would mix two releases.
    public static bool Pending => !RecompLauncher.Active && Transaction.Interrupted;
    public static bool NeedsRecovery => Pending || ModPack.Pending;
    internal static FileStream BeginLaunch()
    {
        var guard = StagedChange.Exclusive();
        try
        {
            if (NeedsRecovery || GameRunning()) throw new InvalidOperationException("Complete recovery and close the game first.");
            return guard;
        }
        catch { guard.Dispose(); throw; }
    }

    public static void Recover()
    {
        if (RecompLauncher.Active) throw new InvalidOperationException("RecompLauncher looks after the program files here.");
        if (GameRunning()) throw new InvalidOperationException("Close the game first.");
        Transaction.Recover(RequireIdle);
    }

    static void Require(bool ok, string message)
    {
        if (!ok) throw new InvalidDataException(message);
    }

    static void CheckBuild(Build build)
    {
        Require(build.Channel == Channel && Version.TryParse(build.Version, out var v) &&
            v.Build >= 0 && v.Revision < 0 && build.Version == v.ToString() &&
            build.Product.StartsWith(build.Version + "+private.", StringComparison.Ordinal) &&
            build.Product.Length > build.Version.Length + 9, "Invalid private release identity.");
        Require(new[] { "playlist", "wav", "ps-prompts", "safe-packs" }.All(build.Features.Contains),
            "Missing private features.");
        var names = build.Components.Keys;
        Require(names.Contains(LauncherName) && names.Contains(Game) &&
            names.Distinct(StringComparer.OrdinalIgnoreCase).Count() == names.Count &&
            names.All(Component), "Incomplete component identity.");
        Require(build.Components.Values.All(h => h is { Length: 64 } && h.All(Uri.IsHexDigit) &&
            h == h.ToUpperInvariant()), "Invalid component digest.");
        foreach (var name in names) StagedChange.Validate(name);
    }

    static void CheckLauncher(string file, Build build)
    {
        var v = FileVersionInfo.GetVersionInfo(file);
        Require($"{v.FileMajorPart}.{v.FileMinorPart}.{v.FileBuildPart}.{v.FilePrivatePart}" == build.Version + ".0" &&
            v.ProductVersion == build.Product, "Launcher version or product conflicts with release.");
    }

    // Both the UI and CLI use this entry point. A forced update is never allowed.
    public static string Apply(string path, string? tag = null, string? digest = null,
        CancellationToken ct = default, bool checkOnly = false)
    {
        if (!Available) throw new InvalidOperationException("No private transition is approved.");
        if (!string.Equals(Environment.ProcessPath, Path.Combine(Paths.Root, LauncherName), StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("Unrecognized running launcher.");
        ct.ThrowIfCancellationRequested();
        return ProcessPackage(path, tag, digest, new[] { VerifyApproval(path, ApprovalKey!) }, ct, checkOnly, (_, _) => { },
            () => { if (GameRunning() || ModPack.Pending) throw new InvalidOperationException("Close the game and resolve pack recovery first."); });
    }

    internal static string ProcessPackage(string path, string? tag, string? digest,
        IReadOnlyList<Transition> approvals, CancellationToken ct, bool checkOnly,
        Action<string, double> progress, Action checkIdle)
    {
        ct.ThrowIfCancellationRequested();
        checkIdle();
        var tx = Transaction;
        Require(!ModPack.Pending, "Recover the pack first.");
        Require(!tx.Interrupted, "Recover the previous update first.");
        using var file = File.OpenRead(path);
        var hash = StagedChange.Hash(file);
        Require(digest == null || hash.Equals(digest, StringComparison.OrdinalIgnoreCase), "Archive mismatch.");
        var pin = approvals.SingleOrDefault(a => a.ArchiveHash == hash)
            ?? throw new InvalidDataException("Unknown release archive.");
        var from = pin.From;
        var to = pin.To;
        CheckBuild(from);
        CheckBuild(to);
        Require(from.Version == AppVersion.Launcher && (tag == null || tag == "v" + to.Version) &&
            AppVersion.Newer(to.Version, from.Version) && from.Features.All(to.Features.Contains),
            "Conflicting version, channel or feature downgrade.");
        Require(from.Components.Keys.ToHashSet().SetEquals(to.Components.Keys) &&
            from.Components[Game] != to.Components[Game] && from.Components[LauncherName] != to.Components[LauncherName],
            "Mixed component upgrade.");
        foreach (var name in from.Components.Keys)
            if (name.Equals("ufc3_compat.exe", StringComparison.OrdinalIgnoreCase))
                Require(from.Components[name] != to.Components[name], "Mixed compatibility executable.");
        void CheckState()
        {
            checkIdle();
            Require(!ModPack.Pending, "Recover the pack first.");
            Require(pin.Expires > DateTimeOffset.UtcNow, "Expired private approval.");
            Require(Directory.EnumerateFiles(Paths.Root).Select(p => Path.GetFileName(p)).Where(Component)
                .ToHashSet().SetEquals(from.Components.Keys), "Unknown installed component set.");
        }
        void Preflight()
        {
            CheckState();
            foreach (var (name, expected) in from.Components)
                Require(StagedChange.Digest(tx.Resolve(name)) == expected, "Installed component mismatch " + name);
            CheckLauncher(tx.Resolve(LauncherName), from);
            Require(File.ReadAllText(tx.Resolve(Marker)).Trim() == from.Version, "Conflicting installed version.");
        }
        Preflight();
        file.Position = 0;
        using var archive = new ZipArchive(file, ZipArchiveMode.Read);
        var entries = archive.Entries;
        Require(entries.Count == to.Components.Count + 1 &&
            entries.Select(e => e.FullName).ToHashSet().SetEquals(to.Components.Keys.Append(Marker)),
            "Unexpected or missing archive component.");
        var inputs = new List<StagedChange.Input>();
        foreach (var (name, expected) in to.Components)
        {
            ct.ThrowIfCancellationRequested();
            var entry = archive.GetEntry(name)!;
            using var stream = entry.Open();
            Require(StagedChange.Hash(stream) == expected, "Wrong release component " + name);
            inputs.Add(new(name, from.Components[name], entry.Open, expected));
        }
        var marker = archive.GetEntry(Marker)!;
        using (var reader = new StreamReader(marker.Open()))
            Require(reader.ReadToEnd().Trim() == to.Version, "Conflicting archive version.");
        using (var bytes = marker.Open())
            inputs.Add(new(Marker, StagedChange.Digest(tx.Resolve(Marker)), marker.Open, StagedChange.Hash(bytes)));
        return tx.Apply(inputs, Preflight, ct, progress, (name, temp) =>
        {
            if (name == LauncherName) CheckLauncher(temp, to);
        }, checkOnly, beforeCommit: CheckState);
    }

    public static int Cli(string[] args)
    {
        // Reject mixed switches, live checks and --force before inspecting files.
        if (!Available || args.Length is not (7 or 8) || args[0] != "--update" ||
            args[1] != "--zip" || args[3] != "--sha" || args[5] != "--tag" ||
            (args.Length == 8 && args[7] != "--check-only")) return 2;
        try { Apply(args[2], args[6], args[4], checkOnly: args.Length == 8); return 0; }
        catch (Exception ex) { Console.Error.WriteLine(ex.Message); return 1; }
    }
}
