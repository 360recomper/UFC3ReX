using System.IO.Compression;
using System.Diagnostics;
using System.Net.Http;
using System.Text.Json;

namespace UFC3Launcher;

internal static class PublicRelease
{
    internal const string Page = "https://github.com/" + Updater.Repo + "/releases/latest";
    private const string Endpoint = "https://api.github.com/repos/" + Updater.Repo + "/releases/latest";

    internal static string ReadVersion(string json)
    {
        using var doc = JsonDocument.Parse(json);
        var release = doc.RootElement;
        var tag = release.GetProperty("tag_name").GetString();
        if (release.GetProperty("draft").GetBoolean() || release.GetProperty("prerelease").GetBoolean()
            || tag == null || !tag.StartsWith('v') || !Version.TryParse(tag[1..], out var version)
            || version.Build < 0 || version.Revision != -1 || tag != "v" + version)
            throw new InvalidDataException("Expected a stable release.");
        return tag;
    }

    // Only the fixed repository's stable release can supply the archive and its digest.
    // Keep this inventory in sync with the program package at each release.
    static readonly Dictionary<string,string> Current = new(StringComparer.Ordinal)
    {
        ["TracyClientrd.dll"] = "1EAEC4EE7F7D5DB980F8AB8967E29E3F331B18F6732F33669B5D702E98843E31",
        ["XenosRecomp.exe"] = "01DA1E0C648A1CDB81CC3C62BD16C42450252F63B65514B515BC21848ED4FBEB",
        ["arena6/crown.mesh"] = "FC791155035361CBEF74AA4315B425CFE43DA00B10EBBBE1E857112F339310F0",
        ["arena6/crown.ps"] = "2D2819A4F980073CBD200AC95CEB5FA7895913BCF924E1877998CDBC5ABD4079",
        ["arena6/crown.vs"] = "516E751F39560B48354E3C004E1CFC11B8B7444021CC29C9061A2C76A6BCFC9F",
        ["arena6/deck.bin"] = "AAC9ABD41B4A59EE980FBC61BFD753B3091A5338995A6D7C6E8F5C37A48C5749",
        ["arena6/glow.ps"] = "0E4755E5AC0CD1A19AF59E8F41C713DC1D1D3C8193D26BEE866ABBE85F56162D",
        ["arena6/lighting.bin"] = "FC1643B04EB21174DA7E7BDC2E1A65DC6E497779433AC898C01E4A7C6DF164ED",
        ["arena6/linen.bin"] = "1CBCF570553C5C48CB0A426FD620ACF347F3B65F217AB6802980F7D7818C902A",
        ["arena6/octagon.mesh"] = "06C3630AB6D7B5FAE82F1C2CB3FA5E5312CEA9B1C607A3A9EEA3BCBC69B014F9",
        ["arena6/pads.bin"] = "1E11E4EF3A15AE577013837241ED67AF98A993BF0278718757BD2AA693F4B549",
        ["arena6/rig.mesh"] = "4796DBA04EB23A7297D7A2C7343204CE3FBBC53E59C4899A3B01B6BB7A9B5F5E",
        ["arena6/saitama.mesh"] = "890A5F086B68818F9D54369FFEEF3DFAC6C21BEB7DD0DD83105084D7096CE4E5",
        ["arena6/saitama.vs"] = "D42394C426B1A5D6D1A00FC72EC585CE51375CD3893561C6435443F56DFD50D2",
        ["arena6/truss.ps"] = "6E7C9B489F5269920607ED4C4F3705D3E4D5E50B5E70FC502CC58477E8289A0D",
        ["arena6/truss.vs"] = "3A1027A8E9D251BCCEB1F370490C663230C81C66C76AF370E2270870FC8ADA2D",
        ["dxcompiler.dll"] = "1220478C87AF97551D2342906C5A08D888EE9FA26F6F99B6072D674801F492D1",
        ["dxil.dll"] = "E038A9755387FC396A9A5F393D292B9318CF6AC7E520E9283BBC3088C5F8AC93",
        ["lidblend/334/lidkeys_334.txt"] = "1D1B90FAB623C57F0ED32A2228985B8995FD16252E27490CCB7B446111B3CDE5",
        ["lidblend/336/ease.txt"] = "E57F193ABD0922BD76B1AE669D801DB44D318E5FB6126F51F0964E3ABE4A9414",
        ["lidblend/336/manifest.json"] = "73A730D91ECB25B4FB9EC8734C8F1E77E033003A222666BBAA9A76D17C261921",
        ["msvcp140.dll"] = "0F885B509A685D2BBFA652FED26B5FB31D88FBDAB0A978C641D1C7B8AA460AA9",
        ["msvcp140_atomic_wait.dll"] = "640B2AEFCED484D0368EEA5BDD06ADDD0658A3A70A49256E560D6923B404A479",
        ["pipelines_seed.bin"] = "1541A192DA52FFC557A66A43B0AF5539EA114E6C14F07B2D45A6436F4F3A4B22",
        ["rexgpu-xenosrd.dll"] = "7D2483759D3A3263122F6197F1FE89EF7C9803A324F02E9872A5129FE0F94ED0",
        ["rexruntimerd.dll"] = "474B703CEE4F0A1404991A0F50D7480C74FB8E0DF19F493422365929EC8C714A",
        ["ufc3_prelink.exe"] = "64DE378AD9AEBD4A5929D8C5BD2EEE7466A9FC7BE586C442381BF137259B911C",
        ["ufc3_shader_cache.exe"] = "2E948552923AD6DD9A0914D8C84878B6DFED918BB53FD51B9E5C2005D71DEB6F",
        ["vcruntime140.dll"] = "D5E4D9A3E835FA679450145D6A7D94E36573A509317111904D9B3712C30D9066",
        ["vcruntime140_1.dll"] = "1F2D41C4AA5DB0BC33EBF7B66D72943A817D7CE6CBE880502A9403823633093F",
        ["vt_bg.bin"] = "A7FDD9E6A495E2C572BF0A1B5D95C5D99C1CC62CD3EFFD26B2068BF2683600CD",
        ["ufc3.exe"] = "0A4AD68A0B69A2312206C29063509217293E05504BB1B8ABF5D0D4C01C0251DA",
        ["UFC3 Launcher.exe"] = "",
        ["recomplauncher.json"] = "C79CA5F409E26BA75507355B9A5F997C23FAEF3997677C5E9BAF7AD6884AD1E1",
        ["README.md"] = "63EFE125C4F68C21BF9363ADB103E233AF9D61816598BB82DC7CAE2D8028F421",
        ["LICENSE.txt"] = "449008DD2C44AD8022FD8D4D14FC40C8BA7D8849B5941FA86567F3D6F9F8E69F",
        ["CREDITS.md"] = "9F6EBA4FADC296FDFEE3BB771A316793B6F869ED043B1C81CC60FF8DD2EB49DA",
    };
    internal static bool Contains(string path) => Current.ContainsKey(path);

    static void Idle()
    {
        if (RecompLauncher.Active || ModPack.Pending)
            throw new InvalidOperationException("External management or pending pack recovery.");
        Updater.RequireIdle();
    }

    /// <summary>False when the file is gone or Windows refuses to open it because an antivirus flagged it.</summary>
    static bool Readable(string path)
    {
        try { return StagedChange.Digest(path) != null; }
        catch (IOException e) when (e.HResult is unchecked((int)0x800700E1) or unchecked((int)0x800700E2)) { return false; }
        catch (UnauthorizedAccessException) { return false; }
    }

    static HttpClient Client(int seconds, long limit)
    {
        var client = new HttpClient { Timeout = TimeSpan.FromSeconds(seconds), MaxResponseContentBufferSize = limit };
        client.DefaultRequestHeaders.UserAgent.ParseAdd("UFC3-Launcher/" + AppVersion.Launcher);
        return client;
    }

    internal static async Task<string> Latest()
    {
        if (RecompLauncher.Active) throw new InvalidOperationException("Updates are managed by RecompLauncher.");
        using var client = Client(12, 2097152);
        return ReadVersion(await client.GetStringAsync(Endpoint));
    }

    internal static async Task Install(string requested)
    {
        using var feed = Client(15, 2097152);
        using var download = Client(300, 512L << 20);
        await InstallFromFeed(requested, feed, download);
    }

    internal static async Task InstallFromFeed(string requested, HttpClient feed, HttpClient download)
    {
        Idle();
        string json = await feed.GetStringAsync(Endpoint);
        string tag = ReadVersion(json);
        if (tag != requested || !AppVersion.Newer(tag, AppVersion.Launcher))
            throw new InvalidDataException("Release changed. Check for updates again.");
        using var doc = JsonDocument.Parse(json);
        string name = $"UFC3-Recomp-{tag}-windows-x64.zip";
        string url = $"https://github.com/{Updater.Repo}/releases/download/{tag}/{name}";
        var asset = doc.RootElement.GetProperty("assets").EnumerateArray()
            .Single(x => x.GetProperty("name").GetString() == name);
        long size = asset.GetProperty("size").GetInt64();
        string digest = asset.GetProperty("digest").GetString() ?? "";
        if (asset.GetProperty("browser_download_url").GetString() != url ||
            size <= 0 || size > (512L << 20) || !digest.StartsWith("sha256:", StringComparison.Ordinal) ||
            digest.Length != 71 || !digest[7..].All(Uri.IsHexDigit))
            throw new InvalidDataException("Missing verified release asset.");
        using var response = await download.GetAsync(url);
        response.EnsureSuccessStatusCode();
        using var data = await response.Content.ReadAsStreamAsync();
        if (!data.CanSeek || data.Length != size || StagedChange.Hash(data) != digest[7..].ToUpperInvariant())
            throw new InvalidDataException("Download verification failed.");
        data.Position = 0;
        using var zip = new ZipArchive(data, ZipArchiveMode.Read);
        string prefix = $"UFC3-Recomp-{tag}/";
        var entries = zip.Entries.ToDictionary(e => e.FullName, StringComparer.Ordinal);
        if (entries.Count != Current.Count + 1 || !entries.TryGetValue(prefix + "mods/", out var empty) ||
            empty.Length != 0 || Current.Keys.Any(k => !entries.ContainsKey(prefix + k)) ||
            entries.Values.Sum(e => e.Length) > (1536L << 20))
            throw new InvalidDataException("Unexpected program layout.");

        var tx = Updater.Transaction;
        var inputs = new List<StagedChange.Input>();
        foreach (var (path, pin) in Current)
        {
            string dest = tx.Resolve(path);
            if (path == ShaderCache.Translator && !Readable(dest))
            {
                // Removed or blocked by an antivirus. It only builds the shader cache, so the update goes on without it
                // and never puts the file back. Every other file is still checked.
                NativeRenderer.Log("update: " + path + " is missing or blocked (antivirus?), left as it is");
                continue;
            }
            var before = StagedChange.Digest(dest);
            if (path == Updater.LauncherName)
            {
                if (before == null || FileVersionInfo.GetVersionInfo(dest).ProductVersion != AppVersion.Launcher)
                    throw new InvalidDataException("Launcher version changed.");
            }
            else if (before != pin)
            {
                if (path is "recomplauncher.json" or "README.md" or "LICENSE.txt" or "CREDITS.md") continue;
                throw new InvalidDataException("Unexpected installed file " + path);
            }
            var entry = entries[prefix + path];
            using var stream = entry.Open();
            string after = StagedChange.Hash(stream);
            // Unchanged: keep it out of the transaction, so an antivirus can't interrupt the update over it.
            if (path == ShaderCache.Translator && after == before) continue;
            inputs.Add(new(path, before, entry.Open, after));
        }
        string marker = tx.Resolve("version.txt");
        string? prior = StagedChange.Digest(marker);
        // Unpacking a release by hand over an older folder leaves the older marker. Every file above matched this
        // release, so only a newer or unreadable marker is a conflict.
        string saved = prior == null ? AppVersion.Launcher : File.ReadAllText(marker).Trim();
        if (saved != AppVersion.Launcher && !AppVersion.Newer(AppVersion.Launcher, saved))
            throw new InvalidDataException("Conflicting installed version.");
        byte[] next = System.Text.Encoding.ASCII.GetBytes(tag[1..] + Environment.NewLine);
        inputs.Add(new("version.txt", prior, () => new MemoryStream(next)));
        tx.Apply(inputs, Idle, CancellationToken.None, (_, _) => {}, (path, file) =>
        {
            if (path == Updater.LauncherName && FileVersionInfo.GetVersionInfo(file).ProductVersion != tag[1..])
                throw new InvalidDataException("Unexpected launcher version.");
        }, beforeCommit: Idle);
    }
}
