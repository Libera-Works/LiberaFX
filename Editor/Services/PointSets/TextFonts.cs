using System.Buffers.Binary;
using System.Globalization;
using System.Text;
using Avalonia.Platform;
using LiberaFx.Converter.Cpu;
using SkiaSharp;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// Takes letters out of fonts for a Text card (#116, docs/design/text-points.md §4). The only place that opens a font: the card,
/// the converter and the game work with the curves. A font is the name of an installed family, a font file, or empty for the
/// font of the editor.
/// </summary>
public static class TextFonts
{
    public static IReadOnlyList<string> FileTypes { get; } = [".ttf", ".otf", ".ttc", ".otc"];
    private static readonly int[] EditorWeights = [100, 300, 400, 500, 600, 700];
    private const int LongestNote = 600;

    /// <summary>A file, not a family: "Fonts/Title.otf", or "Fonts/Two.ttc#1" for the second face of a collection.</summary>
    public static bool IsFile(string font) => FileTypes.Contains(Path.GetExtension(Split(font).Path), StringComparer.OrdinalIgnoreCase);

    /// <summary>What the dialog and the card call the font.</summary>
    public static string DisplayName(string font) => font.Length == 0 ? "Inter" : IsFile(font) ? Path.GetFileName(font) : font;

    /// <summary>A file in the folder of the project is remembered from there, so that the project can move with its fonts.</summary>
    public static string FileName(string path, string? projectFile)
    {
        var full = Path.GetFullPath(path);
        if (projectFile is not null && Path.GetDirectoryName(projectFile) is { Length: > 0 } folder)
        {
            var near = Path.GetRelativePath(folder, full);
            if (!Path.IsPathRooted(near) && !near.StartsWith("..", StringComparison.Ordinal)) return near.Replace('\\', '/');
        }
        return full;
    }

    /// <summary>The weights that a font has, as far as the system can tell; a file has its own one.</summary>
    public static IReadOnlyList<int> Weights(string font, string? projectFile)
    {
        if (font.Length == 0) return EditorWeights;
        if (IsFile(font))
        {
            using var face = Open(font, 400, projectFile);
            return face is null ? [] : [face.FontWeight];
        }
        using var styles = SKFontManager.Default.GetFontStyles(font);
        return [.. styles.Select(style => style.Weight).Where(weight => weight is > 0 and <= 1000).Distinct().Order()];
    }

    /// <summary>True when the font can be opened on this PC.</summary>
    public static bool IsHere(string font, string? projectFile)
    {
        using var face = Open(font, 400, projectFile);
        return face is not null;
    }

    /// <summary>What the font file carries about its maker and its licence, or null when it is not here.</summary>
    public static TextCurves.FontNote? Note(string font, string? projectFile)
    {
        using var face = Open(font, 400, projectFile);
        return face is null ? null : Note(face, font);
    }

    /// <summary>
    /// The letters of a text. Those that <paramref name="before"/> holds from the same fonts are kept as they are, so an open
    /// project does not change when a font does, and a text can be edited where the font is missing; only a new letter needs it.
    /// </summary>
    public static TextCurves Read(string text, string font, string secondFont, int weight, TextCurves? before, string? projectFile)
    {
        text = TextCurves.OneText(text);
        var same = before is not null && before.Font == font && before.SecondFont == secondFont && before.Weight == weight ? before : null;
        var known = same?.Letters.Where(letter => letter.State != TextLetterState.NoFont).ToDictionary(letter => letter.Name, StringComparer.Ordinal) ?? [];
        SKTypeface? first = null, second = null;
        var opened = false;
        try
        {
            var letters = new List<TextCurves.Letter>();
            var places = new Dictionary<string, int>(StringComparer.Ordinal);
            var lines = new List<IReadOnlyList<int>>();
            foreach (var words in text.Split('\n'))
            {
                var line = new List<int>();
                var cluster = StringInfo.GetTextElementEnumerator(words);
                while (cluster.MoveNext())
                {
                    var name = ((string)cluster.Current).Normalize(NormalizationForm.FormC);
                    if (!places.TryGetValue(name, out var place))
                    {
                        if (!known.TryGetValue(name, out var letter))
                        {
                            Faces();
                            letter = Letter(name, first, second, secondFont.Length > 0);
                        }
                        places.Add(name, place = letters.Count);
                        letters.Add(letter);
                    }
                    line.Add(place);
                }
                lines.Add(line);
            }
            if (same is null) Faces();
            return new(text, font, secondFont, weight)
            {
                Letters = letters, Lines = lines,
                CapHeight = same?.CapHeight ?? Capital(first),
                Fonts = same?.Fonts ?? [.. new[] { (Face: first, Font: font), (Face: second, Font: secondFont) }.Where(item => item.Face is not null)
                    .Select(item => Note(item.Face!, item.Font))]
            };
        }
        finally
        {
            first?.Dispose();
            second?.Dispose();
        }

        void Faces()
        {
            if (opened) return;
            opened = true;
            first = Open(font, weight, projectFile);
            if (secondFont.Length > 0) second = Open(secondFont, weight, projectFile);
        }
    }

    private static (string Path, int Face) Split(string font)
    {
        var mark = font.LastIndexOf('#');
        return mark > 0 && int.TryParse(font.AsSpan(mark + 1), NumberStyles.None, CultureInfo.InvariantCulture, out var face) ? (font[..mark], face) : (font, 0);
    }

    private static SKTypeface? Open(string font, int weight, string? projectFile)
    {
        if (font.Length == 0)
        {
            var near = EditorWeights.MinBy(item => Math.Abs(item - weight));
            var name = near switch { 100 => "Thin", 300 => "Light", 400 => "Regular", 500 => "Medium", 600 => "SemiBold", _ => "Bold" };
            using var stream = AssetLoader.Open(new Uri($"avares://Avalonia.Fonts.Inter/Assets/Inter-{name}.ttf"));
            using var data = SKData.Create(stream);
            return SKTypeface.FromData(data);
        }
        if (!IsFile(font)) return SKFontManager.Default.MatchFamily(font, new SKFontStyle(weight, (int)SKFontStyleWidth.Normal, SKFontStyleSlant.Upright));
        var (path, face) = Split(font);
        if (!Path.IsPathRooted(path))
        {
            if (projectFile is null || Path.GetDirectoryName(projectFile) is not { Length: > 0 } folder) return null;
            path = Path.Combine(folder, path);
        }
        return File.Exists(path) ? SKTypeface.FromFile(path, face) : null;
    }

    private static SKFont Drawing(SKTypeface face) => new(face, TextCurves.Em) { Hinting = SKFontHinting.None, Subpixel = true, LinearMetrics = true, Edging = SKFontEdging.Antialias };

    private static int Capital(SKTypeface? face)
    {
        if (face is null) return TextCurves.Em * 7 / 10;
        using var font = Drawing(face);
        var height = (int)Math.Round(font.Metrics.CapHeight);
        return height is > 0 and <= TextCurves.Em * 2 ? height : TextCurves.Em * 7 / 10;
    }

    private static TextCurves.Letter Letter(string name, SKTypeface? first, SKTypeface? second, bool twoFonts)
    {
        TextCurves.Letter Without(TextLetterState state) => new(name, state, 0, []);
        // A form selector and a joiner have no shape; what is left must have one glyph for each code.
        var codes = name.EnumerateRunes().Where(rune => rune.Value is not (>= 0xFE00 and <= 0xFE0F or >= 0xE0100 and <= 0xE01EF or 0x200D)).ToArray();
        if (codes.Any(Joins)) return Without(TextLetterState.Joined);
        foreach (var face in new[] { first, second })
        {
            if (face is null) continue;
            using var font = Drawing(face);
            var glyphs = codes.Select(rune => rune.Value == '\t' ? font.GetGlyph(' ') : font.GetGlyph(rune.Value)).ToArray();
            if (glyphs.Contains((ushort)0)) continue;
            using var whole = new SKPath();
            var widths = font.GetGlyphWidths(glyphs, out var bounds);
            var pen = 0f;
            for (var i = 0; i < glyphs.Length; i++)
            {
                using var path = font.GetGlyphPath(glyphs[i]);
                if ((path is null || path.IsEmpty) && bounds[i].Width > 0 && bounds[i].Height > 0) return Without(TextLetterState.Picture);
                if (path is not null) whole.AddPath(path, pen, 0);
                pen += widths[i];
            }
            return new(name, TextLetterState.Drawn, TextOutlines.Whole(pen), TextOutlines.Read(whole));
        }
        return Without(first is null || twoFonts && second is null ? TextLetterState.NoFont : TextLetterState.Missing);
    }

    // Letters that join, or that change places with their neighbours: Hebrew to Arabic, the scripts of India, Tibetan and Burmese,
    // Khmer and Mongolian, and the ready-made joined forms.
    private static bool Joins(Rune rune) => rune.Value is >= 0x0590 and <= 0x0DFF or >= 0x0F00 and <= 0x109F or >= 0x1780 and <= 0x18AF or
        >= 0xFB1D and <= 0xFDFF or >= 0xFE70 and <= 0xFEFE;

    private static TextCurves.FontNote Note(SKTypeface face, string font)
    {
        var names = face.TryGetTableData(0x6E616D65, out var table) ? Names(table) : [];
        string Of(int id) => names.GetValueOrDefault(id, "");
        var licence = Of(13).Length > 0 ? Of(13) : Of(0);
        return new(DisplayName(font), Of(8), licence, Of(14));
    }

    /// <summary>The texts of a font's name table by their number, English first. A broken table gives what can be read of it.</summary>
    internal static Dictionary<int, string> Names(ReadOnlySpan<byte> table)
    {
        var names = new Dictionary<int, string>();
        var ranks = new Dictionary<int, int>();
        if (table.Length < 6) return names;
        int count = BinaryPrimitives.ReadUInt16BigEndian(table[2..]), texts = BinaryPrimitives.ReadUInt16BigEndian(table[4..]);
        for (var i = 0; i < count && 18 + i * 12 <= table.Length; i++)
        {
            var row = table.Slice(6 + i * 12, 12);
            int platform = BinaryPrimitives.ReadUInt16BigEndian(row), language = BinaryPrimitives.ReadUInt16BigEndian(row[4..]);
            int id = BinaryPrimitives.ReadUInt16BigEndian(row[6..]), length = BinaryPrimitives.ReadUInt16BigEndian(row[8..]);
            var start = texts + BinaryPrimitives.ReadUInt16BigEndian(row[10..]);
            var rank = platform switch { 3 => language == 0x409 ? 4 : 2, 0 => 3, 1 => language == 0 ? 1 : 0, _ => 0 };
            if (rank == 0 || rank <= ranks.GetValueOrDefault(id) || start + length > table.Length) continue;
            var text = (platform == 1 ? Encoding.Latin1 : Encoding.BigEndianUnicode).GetString(table.Slice(start, length)).Trim('\0', ' ', '\r', '\n');
            if (text.Length == 0) continue;
            (names[id], ranks[id]) = (text.Length > LongestNote ? text[..LongestNote] + "…" : text, rank);
        }
        return names;
    }
}
