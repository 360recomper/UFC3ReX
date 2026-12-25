namespace UFC3Launcher;

/// <summary>Release version. Keep in step with Version in UFC3Launcher.csproj.</summary>
public static class AppVersion
{
    public const string Launcher = "1.4.4";

    /// <summary>Display only. Update authorization requires exact markers and component hashes.</summary>
    public static string File => Path.Combine(Paths.Root, "version.txt");

    public static string Installed
    {
        get
        {
            try { var t = System.IO.File.ReadAllText(File).Trim(); if (Parse(t) != null && !Newer(Launcher, t)) return t.TrimStart('v', 'V'); }
            catch { }
            return Launcher;
        }
    }

    /// <summary>"v1.3" / "1.4.0" -> Version; null when not a version.</summary>
    public static Version? Parse(string? s)
    {
        s = s?.Trim().TrimStart('v', 'V');
        if (string.IsNullOrEmpty(s)) return null;
        if (!s.Contains('.')) s += ".0";
        return Version.TryParse(s, out var v) ? v : null;
    }

    /// <summary>a &gt; b, treating 1.3 == 1.3.0.</summary>
    public static bool Newer(string a, string b)
    {
        var va = Parse(a); var vb = Parse(b);
        if (va == null || vb == null) return false;
        static Version N(Version v) => new(v.Major, v.Minor, Math.Max(v.Build, 0), Math.Max(v.Revision, 0));
        return N(va) > N(vb);
    }
}
