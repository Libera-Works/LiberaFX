namespace LiberaFx.Converter.Language;

/// <summary>The name that somebody probably meant.</summary>
internal static class NearNames
{
    /// <summary>" Did you mean 'clamp'?", or nothing when no name is near.</summary>
    public static string Hint(string word, IEnumerable<string> known) => Of(word, known) is { } near ? $" Did you mean {Words.Name(near)}?" : "";

    /// <summary>The nearest name: other capitals, or one or two wrong letters. Null when there is none.</summary>
    public static string? Of(string word, IEnumerable<string> known)
    {
        // Half of a short word is another word.
        var most = Math.Min(2, word.Length / 3);
        return known.Where(name => name != word && name.Length <= 128 && Math.Abs(name.Length - word.Length) <= 2).Select(name => (name, far: Far(word, name, most)))
            .Where(item => item.far <= most).OrderBy(item => item.far).ThenBy(item => item.name, StringComparer.Ordinal).Select(item => item.name).FirstOrDefault();
    }

    // Letters that are missing, too many, wrong or in the wrong order.
    private static int Far(string a, string b, int most)
    {
        if (a.Equals(b, StringComparison.OrdinalIgnoreCase)) return 0;
        if (most == 0) return 1;
        int[] before = new int[b.Length + 1], last = new int[b.Length + 1], now = new int[b.Length + 1];
        for (var j = 0; j <= b.Length; j++) last[j] = j;
        for (var i = 1; i <= a.Length; i++)
        {
            now[0] = i;
            for (var j = 1; j <= b.Length; j++)
            {
                var same = char.ToUpperInvariant(a[i - 1]) == char.ToUpperInvariant(b[j - 1]);
                now[j] = Math.Min(Math.Min(now[j - 1], last[j]) + 1, last[j - 1] + (same ? 0 : 1));
                if (i > 1 && j > 1 && char.ToUpperInvariant(a[i - 1]) == char.ToUpperInvariant(b[j - 2]) && char.ToUpperInvariant(a[i - 2]) == char.ToUpperInvariant(b[j - 1]))
                    now[j] = Math.Min(now[j], before[j - 2] + 1);
            }
            (before, last, now) = (last, now, before);
        }
        return last[b.Length];
    }
}
