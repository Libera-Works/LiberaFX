using System.Text;

namespace LiberaFx.Converter.Cpu;

/// <summary>What the font gave for a letter.</summary>
public enum TextLetterState : byte
{
    Drawn,
    /// <summary>Neither font has the letter.</summary>
    Missing,
    /// <summary>The letter is a picture (an emoji): there is no curve.</summary>
    Picture,
    /// <summary>The font of the card is not on the PC where the letter was typed.</summary>
    NoFont
}

/// <summary>
/// The letters that a Text card holds (#116, docs/design/text-points.md §4), each once: closed Bezier curves in the form of a
/// Procedural Spline, in whole numbers of 1/4096 of the size, X to the right and Y up from the base line. The dialog makes
/// them from a font; from here on nothing needs a font.
/// </summary>
public sealed record TextCurves(string Text, string Font, string SecondFont, int Weight)
{
    public const int Em = 4096;
    private const int Version = 1;
    /// <summary>No knot lies further away, so no sum below can leave the range of whole numbers.</summary>
    private const int Farthest = 1 << 20;
    private static ReadOnlySpan<byte> Magic => "LFTC"u8;
    /// <summary>The same with a place for each letter behind the lines (#540).</summary>
    private static ReadOnlySpan<byte> MagicPlaced => "LFTP"u8;

    /// <summary>A knot of a spline: its place, and the handles that arrive and leave, from that place. No handles: the line is straight.</summary>
    public readonly record struct Knot(int X, int Y, int ArriveX = 0, int ArriveY = 0, int LeaveX = 0, int LeaveY = 0);

    /// <summary>One letter as a reader sees it: closed curves, of which some are its holes. A space has none.</summary>
    public sealed record Letter(string Name, TextLetterState State, int Advance, IReadOnlyList<IReadOnlyList<Knot>> Curves)
    {
        /// <summary>Empty for the plain shape of the letter. Another shape of it, as joined or vertical writing needs, has the glyphs of the font here; "~" in front: turned.</summary>
        public string Form { get; init; } = "";
    }

    /// <summary>
    /// Where a letter stands in its line (#540): which one it is from the left, or from the top, the offset of its shape from the pen, and the
    /// step to the next one. <paramref name="Tied"/>: it touches the next one, so Letter spacing leaves no gap there.
    /// </summary>
    public readonly record struct Place(int Slot, int X, int Y, int Advance, bool Tied = false);

    /// <summary>What a font file said about itself when its letters were taken.</summary>
    public sealed record FontNote(string Name, string Maker, string Licence, string Link);

    /// <summary>The height of a capital, for the middle of the text.</summary>
    public int CapHeight { get; init; } = Em * 7 / 10;
    public IReadOnlyList<Letter> Letters { get; init; } = [];
    /// <summary>The lines of the text, each a list of places in <see cref="Letters"/>.</summary>
    public IReadOnlyList<IReadOnlyList<int>> Lines { get; init; } = [];
    public IReadOnlyList<FontNote> Fonts { get; init; } = [];
    /// <summary>Lines go down, and from right to left.</summary>
    public bool Vertical { get; init; }
    /// <summary>Letters that fit into each other stand closer, as the font says.</summary>
    public bool Pairs { get; init; }
    /// <summary>A place for each entry of <see cref="Lines"/>, or nothing: then the letters stand one behind the other by their own widths.</summary>
    public IReadOnlyList<IReadOnlyList<Place>> Places { get; init; } = [];

    /// <summary>One form for the ends of lines, so that the same text is the same on every system.</summary>
    public static string OneText(string text) => text.Replace("\r\n", "\n", StringComparison.Ordinal).Replace('\r', '\n');

    public bool IsOf(string text, string font, string secondFont, int weight, bool vertical = false, bool pairs = false) =>
        Text == OneText(text) && HasLook(font, secondFont, weight, vertical, pairs);

    /// <summary>Whether the letters were taken with these settings, whatever the text.</summary>
    public bool HasLook(string font, string secondFont, int weight, bool vertical, bool pairs) =>
        Font == font && SecondFont == secondFont && Weight == weight && Vertical == vertical && Pairs == pairs;

    /// <summary>
    /// Where the text stands, in units of <paramref name="size"/>: its letters in reading order, each with the origin of its curves. Spaces are among them.
    /// The middle is at the origin; along the line <paramref name="align"/> says which part of it is there. The card and the dialog both use this.
    /// </summary>
    /// <param name="missing">The step of a letter that has no shape, as a part of the size.</param>
    public List<(int Letter, double X, double Y, int Line)> Layout(double size, double letterSpacing, double lineSpacing, double align, double missing = 0)
    {
        var scale = size / Em;
        var placed = new List<(int, double, double, int)>();
        // The middle between the top of the capitals of the first line and the base of the last one.
        var up = ((Lines.Count - 1) * lineSpacing * size - CapHeight * scale) / 2;
        for (var line = 0; line < Lines.Count; line++)
        {
            var indices = Lines[line];
            Place At(int entry) => Places.Count > 0 ? Places[line][entry] : new(entry, 0, 0, Letters[indices[entry]].Advance);
            double Step(int entry) => Letters[indices[entry]].State == TextLetterState.Drawn ? At(entry).Advance * scale : missing * size;
            var order = new int[indices.Count]; // the entries along the line
            for (var entry = 0; entry < order.Length; entry++) order[At(entry).Slot] = entry;
            var gaps = order.SkipLast(1).Count(entry => !At(entry).Tied);
            var length = gaps * letterSpacing * size;
            foreach (var entry in order) length += Step(entry);
            var ground = up - line * lineSpacing * size;
            var column = ((Lines.Count - 1) / 2.0 - line) * lineSpacing * size;
            var pen = Vertical ? length * align : -length * align;
            var spots = new (double X, double Y)[order.Length];
            foreach (var entry in order)
            {
                var place = At(entry);
                spots[entry] = Vertical ? (column + place.X * scale, pen + place.Y * scale) : (pen + place.X * scale, ground + place.Y * scale);
                var step = Step(entry) + (place.Tied ? 0 : letterSpacing * size);
                pen += Vertical ? -step : step;
            }
            for (var entry = 0; entry < spots.Length; entry++) placed.Add((indices[entry], spots[entry].X, spots[entry].Y, line));
        }
        return placed;
    }


    /// <summary>A curve of a letter as the curve of a Procedural Spline, in metres.</summary>
    public static ProceduralCurve Curve(IReadOnlyList<Knot> knots, double size, double x = 0, double y = 0)
    {
        var values = new float[knots.Count * ProceduralCurve.KnotFloats];
        var scale = size / Em;
        for (var i = 0; i < knots.Count; i++)
        {
            var (knot, at) = (knots[i], i * ProceduralCurve.KnotFloats);
            (values[at], values[at + 1]) = ((float)(x + knot.X * scale), (float)(y + knot.Y * scale));
            (values[at + 3], values[at + 4]) = ((float)(knot.ArriveX * scale), (float)(knot.ArriveY * scale));
            (values[at + 6], values[at + 7]) = ((float)(knot.LeaveX * scale), (float)(knot.LeaveY * scale));
            values.AsSpan(at + 13, 3).Fill(1);
        }
        return new(ProceduralCurve.Bezier, true, values);
    }

    public byte[] Encode()
    {
        using var stream = new MemoryStream();
        void Number(int value) // small numbers take one byte, also below zero
        {
            var rest = (uint)((value << 1) ^ (value >> 31));
            for (; rest >= 128; rest >>= 7) stream.WriteByte((byte)(rest | 128));
            stream.WriteByte((byte)rest);
        }
        void Words(string value)
        {
            var bytes = Encoding.UTF8.GetBytes(value);
            Number(bytes.Length);
            stream.Write(bytes);
        }
        var hasPlaces = Vertical || Pairs || Places.Count > 0;
        stream.Write(hasPlaces ? MagicPlaced : Magic);
        Number(Version);
        Words(Text); Words(Font); Words(SecondFont);
        Number(Weight); Number(CapHeight);
        Number(Fonts.Count);
        foreach (var font in Fonts) { Words(font.Name); Words(font.Maker); Words(font.Licence); Words(font.Link); }
        Number(Letters.Count);
        foreach (var letter in Letters)
        {
            Words(letter.Name);
            Number((int)letter.State); Number(letter.Advance); Number(letter.Curves.Count);
            foreach (var curve in letter.Curves)
            {
                Number(curve.Count);
                var (x, y) = (0, 0);
                foreach (var knot in curve)
                {
                    var (arrives, leaves) = (knot.ArriveX != 0 || knot.ArriveY != 0, knot.LeaveX != 0 || knot.LeaveY != 0);
                    Number((arrives ? 1 : 0) + (leaves ? 2 : 0));
                    Number(knot.X - x); Number(knot.Y - y);
                    if (arrives) { Number(knot.ArriveX); Number(knot.ArriveY); }
                    if (leaves) { Number(knot.LeaveX); Number(knot.LeaveY); }
                    (x, y) = (knot.X, knot.Y);
                }
            }
        }
        Number(Lines.Count);
        foreach (var line in Lines)
        {
            Number(line.Count);
            foreach (var index in line) Number(index);
        }
        if (!hasPlaces) return stream.ToArray();
        Number((Vertical ? 1 : 0) + (Pairs ? 2 : 0));
        foreach (var letter in Letters) Words(letter.Form);
        foreach (var line in Places)
            for (var entry = 0; entry < line.Count; entry++)
            {
                var place = line[entry];
                Number(place.Slot - entry); Number(place.X); Number(place.Y); Number(place.Advance); Number(place.Tied ? 1 : 0);
            }
        return stream.ToArray();
    }

    /// <summary>The letters, or null when the bytes are not whole. Every count is compared with the bytes that are left.</summary>
    public static TextCurves? Decode(ReadOnlySpan<byte> bytes)
    {
        var hasPlaces = bytes.StartsWith(MagicPlaced);
        if (!hasPlaces && !bytes.StartsWith(Magic)) return null;
        var reader = new Reader(bytes[Magic.Length..]);
        if (reader.Number() != Version) return null;
        var (text, font, second, weight, height) = (reader.Words(), reader.Words(), reader.Words(), reader.Number(), reader.Within());
        var fonts = new List<FontNote>();
        for (var left = reader.Count(4); left > 0 && reader.Good; left--) fonts.Add(new(reader.Words(), reader.Words(), reader.Words(), reader.Words()));
        var letters = new List<Letter>();
        for (var left = reader.Count(4); left > 0 && reader.Good; left--)
        {
            var (name, state, advance) = (reader.Words(), reader.Number(), reader.Within());
            if (state is < 0 or > (int)TextLetterState.NoFont) return null;
            var curves = new List<IReadOnlyList<Knot>>();
            for (var more = reader.Count(1); more > 0 && reader.Good; more--)
            {
                var knots = new List<Knot>();
                var (x, y) = (0, 0);
                for (var count = reader.Count(3); count > 0 && reader.Good; count--)
                {
                    var handles = reader.Number();
                    if (handles is < 0 or > 3) return null;
                    (x, y) = (reader.Within(x), reader.Within(y));
                    var (arriveX, arriveY) = (handles & 1) != 0 ? (reader.Within(), reader.Within()) : (0, 0);
                    var (leaveX, leaveY) = (handles & 2) != 0 ? (reader.Within(), reader.Within()) : (0, 0);
                    knots.Add(new(x, y, arriveX, arriveY, leaveX, leaveY));
                }
                if (knots.Count < 2) return null;
                curves.Add(knots);
            }
            letters.Add(new(name, (TextLetterState)state, advance, curves));
        }
        var lines = new List<IReadOnlyList<int>>();
        for (var left = reader.Count(1); left > 0 && reader.Good; left--)
        {
            var line = new List<int>();
            for (var more = reader.Count(1); more > 0 && reader.Good; more--)
            {
                var index = reader.Number();
                if (index < 0 || index >= letters.Count) return null;
                line.Add(index);
            }
            lines.Add(line);
        }
        var (look, places) = (0, new List<IReadOnlyList<Place>>());
        if (hasPlaces)
        {
            look = reader.Number();
            if (look is < 0 or > 3) return null;
            for (var i = 0; i < letters.Count && reader.Good; i++) letters[i] = letters[i] with { Form = reader.Words() };
            foreach (var line in lines)
            {
                var (row, taken) = (new List<Place>(), new bool[line.Count]);
                for (var entry = 0; entry < line.Count; entry++)
                {
                    var place = new Place(reader.Within(entry), reader.Within(), reader.Within(), reader.Within(), reader.Number() == 1);
                    if (!reader.Good || place.Slot < 0 || place.Slot >= taken.Length || taken[place.Slot]) return null;
                    taken[place.Slot] = true;
                    row.Add(place);
                }
                places.Add(row);
            }
        }
        return reader.Good && reader.AtEnd
            ? new(text, font, second, weight) { CapHeight = height, Fonts = fonts, Letters = letters, Lines = lines, Vertical = (look & 1) != 0, Pairs = (look & 2) != 0, Places = places } : null;
    }

    private ref struct Reader(ReadOnlySpan<byte> bytes)
    {
        private ReadOnlySpan<byte> _rest = bytes;
        public bool Good { get; private set; } = true;
        public readonly bool AtEnd => _rest.IsEmpty;

        public int Number()
        {
            uint value = 0;
            for (var shift = 0; shift < 35 && !_rest.IsEmpty; shift += 7)
            {
                var part = _rest[0];
                _rest = _rest[1..];
                if (shift == 28 && part > 15) break;
                value |= (uint)(part & 127) << shift;
                if (part < 128) return (int)(value >> 1) ^ -(int)(value & 1);
            }
            Good = false;
            return 0;
        }

        /// <summary>A count of things that take at least <paramref name="least"/> bytes each.</summary>
        public int Count(int least)
        {
            var count = Number();
            if (count >= 0 && count <= _rest.Length / least) return count;
            Good = false;
            return 0;
        }

        /// <summary>A place, as a step from <paramref name="from"/>.</summary>
        public int Within(int from = 0)
        {
            var value = (long)from + Number();
            if (value is >= -Farthest and <= Farthest) return (int)value;
            Good = false;
            return 0;
        }

        public string Words()
        {
            var length = Count(1);
            var words = Encoding.UTF8.GetString(_rest[..length]);
            _rest = _rest[length..];
            return words;
        }
    }
}
