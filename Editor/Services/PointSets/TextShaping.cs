using System.Runtime.InteropServices;
using System.Text;
using HarfBuzzSharp;
using LiberaFx.Converter.Cpu;
using SkiaSharp;
using Buffer = HarfBuzzSharp.Buffer;
using Font = HarfBuzzSharp.Font;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// #540 (docs/design/text-layout.md): lays out a line with the tables of its fonts: pairs that stand closer, letters that join, and the vertical
/// forms of punctuation. All numbers are 1/4096 of the size, with Y up. The editor does this once, when a text is typed.
/// </summary>
internal sealed class TextShaping : IDisposable
{
    /// <summary>One letter as a reader sees it, with the font that has it, or -1.</summary>
    public readonly record struct Unit(string Text, int Face)
    {
        public Rune First => Text.EnumerateRunes().First();
    }

    /// <summary>A glyph of a shape, from the place of the first one.</summary>
    public readonly record struct Glyph(ushort Id, int X, int Y);

    /// <summary>
    /// What a reader sees as one shape: <paramref name="Count"/> units from <paramref name="First"/> on. <paramref name="Plain"/>: the one glyph that
    /// its letter has anyway. <paramref name="Turned"/>: a quarter to the right.
    /// </summary>
    public sealed record Shape(int First, int Count, int Face, bool Turned, bool Plain, Glyph[] Glyphs, int X, int Y, int Advance, bool Tied)
    {
        /// <summary>What tells this shape from others of the same letter.</summary>
        public string Form => (Turned ? "~" : "") + (Plain ? "" : string.Join(' ', Glyphs.Select((glyph, index) => index == 0 ? $"{glyph.Id}" : $"{glyph.Id},{glyph.X},{glyph.Y}")));
    }

    private sealed record Face(SKTypeface Type, SKFont Drawing, HarfBuzzSharp.Face Tables, Font Font, bool Vertical, int Capital) : IDisposable
    {
        public Dictionary<int, bool> Forms { get; } = [];

        public void Dispose()
        {
            Font.Dispose();
            Tables.Dispose();
            Drawing.Dispose();
        }
    }

    private static readonly HashSet<Script> Joining =
        [Script.Arabic, Script.Syriac, Script.Nko, Script.Mandaic, Script.Mongolian, Script.PhagsPa, Script.Adlam, Script.Devanagari, Script.Bengali, Script.Gurmukhi];
    private static readonly string[] Ornaments = ["liga", "clig", "calt"];
    private const uint VerticalMetrics = 0x766D7478; // vmtx
    private const int Above = TextCurves.Em * 88 / 100; // the part of a full-width letter above its base line, for a font that does not say it
    private readonly Face[] _faces;

    /// <param name="drawing">How the glyphs of a typeface are measured and drawn.</param>
    public TextShaping(IEnumerable<(SKTypeface Type, int Capital)> faces, Func<SKTypeface, SKFont> drawing) => _faces = [.. faces.Select(item =>
    {
        var tables = new HarfBuzzSharp.Face((_, tag) => Table(item.Type, tag)) { UnitsPerEm = item.Type.UnitsPerEm };
        var font = new Font(tables);
        font.SetFunctionsOpenType();
        font.SetScale(TextCurves.Em, TextCurves.Em);
        return new Face(item.Type, drawing(item.Type), tables, font, item.Type.GetTableSize(VerticalMetrics) > 0, item.Capital);
    })];

    public void Dispose() => Array.ForEach(_faces, face => face.Dispose());

    private static Blob Table(SKTypeface type, Tag tag)
    {
        if (!type.TryGetTableData((uint)tag, out var data) || data.Length == 0) return Blob.Empty;
        var copy = Marshal.AllocHGlobal(data.Length);
        Marshal.Copy(data, 0, copy, data.Length);
        return new Blob(copy, data.Length, MemoryMode.ReadOnly, () => Marshal.FreeHGlobal(copy));
    }

    /// <summary>Whether the letters of this script need their neighbours to be right, whatever the switches say.</summary>
    public static bool NeedsNeighbours(Rune rune) => rune.Value is >= 0x0590 and <= 0x0DFF or >= 0x0F00 and <= 0x109F or >= 0x1780 and <= 0x18AF or
        >= 0xFB1D and <= 0xFDFF or >= 0xFE70 and <= 0xFEFE or >= 0x10800 and <= 0x10FFF or >= 0x11000 and <= 0x11FFF or >= 0x1E900 and <= 0x1E95F;

    /// <summary>The shapes of a line, in their order along it: from left to right, or from top to bottom.</summary>
    public List<Shape> Line(IReadOnlyList<Unit> units, bool vertical, bool pairs)
    {
        if (units.Count == 0) return [];
        var turned = units.Select(unit => vertical && Turns(unit)).ToArray();
        var scripts = Scripts(units, turned, vertical);
        var levels = Levels(units, scripts, vertical);
        var runs = new List<(int First, int Count)>();
        for (var i = 0; i < units.Count; i++)
            if (i > 0 && units[i].Face == units[i - 1].Face && scripts[i] == scripts[i - 1] && levels[i] == levels[i - 1] && turned[i] == turned[i - 1]) runs[^1] = (runs[^1].First, runs[^1].Count + 1);
            else runs.Add((i, 1));
        // Each part of a higher level is turned round as a whole, the innermost first.
        for (var level = levels.Max(); level > 0; level--)
            for (var from = 0; from < runs.Count; from++)
            {
                var to = from;
                while (to < runs.Count && levels[runs[to].First] >= level) to++;
                if (to > from + 1) runs.Reverse(from, to - from);
                from = to;
            }
        return [.. runs.SelectMany(run => Shapes(units, run.First, run.Count, scripts[run.First], levels[run.First] % 2 == 1, vertical && !turned[run.First], turned[run.First], pairs))];
    }

    private IEnumerable<Shape> Shapes(IReadOnlyList<Unit> units, int first, int count, Script script, bool leftwards, bool downwards, bool turned, bool pairs)
    {
        if (units[first].Face < 0) // no font has it: it keeps its place
        {
            var missing = Enumerable.Range(first, count).Select(unit => new Shape(unit, 1, -1, false, true, [], 0, 0, TextCurves.Em * 6 / 10, false));
            return leftwards ? missing.Reverse() : missing;
        }
        var face = _faces[units[first].Face];
        using var buffer = new Buffer
        {
            ContentType = ContentType.Unicode, Flags = BufferFlags.RemoveDefaultIgnorables, Script = script,
            Direction = downwards ? Direction.TopToBottom : leftwards ? Direction.RightToLeft : Direction.LeftToRight
        };
        for (var unit = first; unit < first + count; unit++)
            foreach (var rune in units[unit].Text.EnumerateRunes()) buffer.Add((uint)(rune.Value == '\t' ? ' ' : rune.Value), (uint)unit);
        var joining = units.Skip(first).Take(count).Any(unit => NeedsNeighbours(unit.First));
        var on = pairs || joining ? 1u : 0u; // the distances inside a joined word belong to its shape
        var features = new List<Feature> { new(Tag.Parse("kern"), on) };
        if (downwards) features.Add(new(Tag.Parse("vkrn"), on));
        if (!joining) features.AddRange(Ornaments.Select(name => new Feature(Tag.Parse(name), 0)));
        face.Font.Shape(buffer, [.. features]);

        var (infos, places) = (buffer.GlyphInfos, buffer.GlyphPositions);
        var shapes = new List<Shape>();
        for (var at = 0; at < infos.Length;)
        {
            var end = at + 1;
            while (end < infos.Length && infos[end].Cluster == infos[at].Cluster) end++;
            shapes.Add(OfCluster(units, face, infos.AsSpan(at, end - at), places.AsSpan(at, end - at), downwards, turned) with { Face = units[first].Face });
            at = end;
        }
        // A shape has all units up to the next one in reading order.
        var starts = shapes.Select(shape => shape.First).Append(first + count).Distinct().Order().ToArray();
        for (var i = 0; i < shapes.Count; i++)
        {
            var next = starts[Array.IndexOf(starts, shapes[i].First) + 1] - shapes[i].First;
            var tied = Joining.Contains(script) && i + 1 < shapes.Count && !Blank(units[shapes[i].First]) && !Blank(units[shapes[i + 1].First]);
            shapes[i] = shapes[i] with { Count = next, Plain = shapes[i].Plain && next == 1, Tied = tied };
        }
        return shapes;
    }

    private static Shape OfCluster(IReadOnlyList<Unit> units, Face face, ReadOnlySpan<GlyphInfo> infos, ReadOnlySpan<GlyphPosition> places, bool downwards, bool turned)
    {
        var unit = (int)infos[0].Cluster;
        var ids = new ushort[infos.Length];
        for (var i = 0; i < ids.Length; i++) ids[i] = (ushort)infos[i].Codepoint;
        var widths = face.Drawing.GetGlyphWidths(ids);
        var nominal = face.Drawing.GetGlyph(units[unit].Text[0] == '\t' ? ' ' : units[unit].First.Value);
        var plain = ids.Length == 1 && ids[0] == nominal;
        var glyphs = new Glyph[ids.Length];
        var (width, pen, moved, x, y) = (0f, 0, 0, 0, 0);
        for (var i = 0; i < ids.Length; i++)
        {
            var place = places[i];
            int px, py;
            if (downwards)
            {
                // A font without vertical numbers: full width, and the middle of the glyph on the line.
                (px, py) = face.Vertical ? (place.XOffset, pen + place.YOffset) : (-TextOutlines.Whole(widths[i] / 2), -Above);
                pen += face.Vertical ? place.YAdvance : i == 0 ? -TextCurves.Em : 0;
            }
            else
            {
                (px, py) = (TextOutlines.Whole(width) + moved + place.XOffset, place.YOffset);
                // The width is that of the weight that is drawn; the layout tables add what lies between two letters.
                width += widths[i];
                moved += place.XAdvance - face.Font.GetHorizontalGlyphAdvance(ids[i]);
            }
            if (i == 0) (x, y) = (px, py);
            glyphs[i] = new(ids[i], px - x, py - y);
        }
        var advance = downwards ? -pen : TextOutlines.Whole(width) + moved;
        return turned ? new(unit, 1, 0, true, plain, glyphs, y - face.Capital / 2, -x, advance, false) : new(unit, 1, 0, false, plain, glyphs, x, y, advance, false);
    }

    private static bool Blank(Unit unit) => string.IsNullOrWhiteSpace(unit.Text);

    // ---- what stands and what is turned in a line that goes down

    private bool Turns(Unit unit)
    {
        var code = unit.First.Value;
        if (Stands(code)) return false;
        return !TakesForm(code) || unit.Face < 0 || !HasForm(_faces[unit.Face], code);
    }

    // The letters of East Asia, their punctuation, full-width forms, signs in circles and squares, simple shapes and pictures.
    private static bool Stands(int code) => !TakesForm(code) && code is >= 0x1100 and <= 0x11FF or 0x203B or 0x203C or 0x2042 or >= 0x2047 and <= 0x2049 or 0x2051 or
        >= 0x2100 and <= 0x218F or >= 0x2460 and <= 0x24FF or >= 0x25A0 and <= 0x2767 or >= 0x2776 and <= 0x2793 or >= 0x2E80 and <= 0xA4CF or >= 0xA960 and <= 0xA97F or
        >= 0xAC00 and <= 0xD7FF or >= 0xE000 and <= 0xFAFF or >= 0xFE10 and <= 0xFE1F or >= 0xFE30 and <= 0xFE57 or >= 0xFF01 and <= 0xFF60 or >= 0xFFE0 and <= 0xFFE7 or
        >= 0x1F000 and <= 0x1FAFF or >= 0x20000 and <= 0x3FFFF;

    // Dashes, dots, brackets, the long sign and the like: the font has a vertical form for them, or they are turned.
    private static bool TakesForm(int code) => code is >= 0x2010 and <= 0x2016 or >= 0x2018 and <= 0x201F or 0x2025 or 0x2026 or >= 0x3008 and <= 0x3011 or >= 0x3014 and <= 0x301F or
        0x3030 or 0x30A0 or 0x30FC or 0xFF08 or 0xFF09 or 0xFF0D or >= 0xFF1A and <= 0xFF1E or 0xFF3B or 0xFF3D or 0xFF3F or >= 0xFF5B and <= 0xFF60 or 0xFFE3;

    private static bool HasForm(Face face, int code)
    {
        if (face.Forms.TryGetValue(code, out var known)) return known;
        using var buffer = new Buffer { ContentType = ContentType.Unicode, Direction = Direction.TopToBottom, Script = Script.Katakana };
        buffer.Add((uint)code, 0);
        face.Font.Shape(buffer);
        var infos = buffer.GlyphInfos;
        return face.Forms[code] = infos.Length == 1 && infos[0].Codepoint != face.Drawing.GetGlyph(code);
    }

    // ---- scripts and directions

    // Signs that all scripts share belong to the letters before them. Kana and kanji are one script here, so that a pair of both stays one. What stands
    // upright in a vertical line is laid out as kana: a font has the vertical forms there, also for a comma behind a Latin word.
    private static Script[] Scripts(IReadOnlyList<Unit> units, bool[] turned, bool vertical)
    {
        static bool Shared(Script script) => script == Script.Common || script == Script.Inherited || script == Script.Unknown;
        var scripts = units.Select(unit => UnicodeFunctions.Default.GetScript((uint)unit.First.Value)).ToArray();
        for (var i = 0; i < scripts.Length; i++)
            if (vertical && !turned[i] && Shared(scripts[i])) scripts[i] = Script.Katakana;
        var kana = scripts.Any(script => script == Script.Hiragana || script == Script.Katakana);
        var last = scripts.FirstOrDefault(script => !Shared(script), Script.Common);
        for (var i = 0; i < scripts.Length; i++) scripts[i] = last = Shared(scripts[i]) ? last : scripts[i];
        return [.. scripts.Select(script => script == Script.Hiragana || script == Script.Katakana || script == Script.Han ? kana ? Script.Katakana : Script.Han : script)];
    }

    // The short form of the Unicode rules: a strong letter has its direction, a number runs to the right, and what stands between two takes
    // their direction when both have the same, else that of the line, which is the one of its first strong letter. A line that
    // goes down always starts at the top.
    private static int[] Levels(IReadOnlyList<Unit> units, Script[] scripts, bool vertical)
    {
        const int None = -1;
        var strong = new int[units.Count]; // 0: to the right, 1: to the left
        var number = new bool[units.Count];
        for (var i = 0; i < units.Count; i++)
        {
            var rune = units[i].First;
            number[i] = Rune.IsDigit(rune);
            strong[i] = !number[i] && Rune.IsLetter(rune) ? scripts[i].HorizontalDirection == Direction.RightToLeft ? 1 : 0 : None;
        }
        var line = vertical ? 0 : strong.FirstOrDefault(direction => direction != None, 0);
        if (!strong.Contains(1)) return new int[units.Count];
        var levels = new int[units.Count];
        int Level(int direction) => direction == 1 ? 1 : line == 0 ? 0 : 2;
        var before = line;
        for (var i = 0; i < units.Count; i++)
        {
            if (strong[i] != None) levels[i] = Level(before = strong[i]);
            else if (number[i]) levels[i] = before == 1 ? 2 : Level(0);
            else
            {
                var next = i;
                while (next < units.Count && strong[next] == None && !number[next]) next++;
                // A number after a letter that runs to the left counts like that letter.
                var after = next == units.Count ? line : number[next] ? before : strong[next];
                for (; i < next; i++) levels[i] = before == after ? Level(before) : line;
                i--;
            }
        }
        return levels;
    }
}
