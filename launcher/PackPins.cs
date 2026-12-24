namespace UFC3Launcher;

// Only the reviewed launcher assembly supplies these hashes. Never read pins from a pack.
internal static class PackPins
{
    static readonly Dictionary<string, string> Released = new(StringComparer.OrdinalIgnoreCase);
    static readonly Dictionary<string, (long Bytes, string Hash)> Banks = new(StringComparer.Ordinal);

    static PackPins()
    {
        using var data = typeof(PackPins).Assembly.GetManifestResourceStream("PackPins.tsv")
            ?? throw new InvalidDataException("Missing pack catalog.");
        using var reader = new StreamReader(data);
        while (reader.ReadLine() is string line)
        {
            var row = line.Split('\t');
            if (row[1] != "") Released.Add(row[0], row[1]);
            if (row[3] != "") Banks.Add(row[0], (long.Parse(row[2]), row[3]));
        }
        if (Released.Count != 2129 || Banks.Count != 831)
            throw new InvalidDataException("Incomplete pack catalog.");
    }

    internal static string? Legacy(string path) => Released.GetValueOrDefault(path);
    internal static string? Expected(string path, long length) =>
        Banks.TryGetValue(path, out var pin) && pin.Bytes == length
            ? pin.Hash : GameSounds.Expected(path, length);
}
