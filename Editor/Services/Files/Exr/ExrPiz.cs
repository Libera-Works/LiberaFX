using System.Buffers.Binary;

namespace LiberaFx.Services.Files;

/// <summary>
/// The PIZ blocks of an .exr file (#351), which many programs write by default: the 16 bit numbers that occur are numbered, the numbers go
/// through a Haar wavelet, and the result is Huffman coded. No number is lost. The block comes from outside: each index is checked by the
/// arrays, and nothing grows beyond the size of the block.
/// </summary>
internal static class ExrPiz
{
    private const int Numbers = 1 << 16, Symbols = Numbers + 1, LongestCode = 58;

    /// <param name="channels">Of each channel, how many 16 bit numbers a pixel has.</param>
    /// <param name="target">The lines, one after another, each with its channels one after another.</param>
    public static void Unpack(ReadOnlySpan<byte> source, int[] channels, int width, int lines, Span<byte> target)
    {
        int first = BinaryPrimitives.ReadUInt16LittleEndian(source), last = BinaryPrimitives.ReadUInt16LittleEndian(source[2..]);
        var at = 4;
        var used = new byte[Numbers / 8];
        if (last >= used.Length) throw Damaged();
        if (first <= last)
        {
            source.Slice(at, last - first + 1).CopyTo(used.AsSpan(first));
            at += last - first + 1;
        }
        var meaning = new ushort[Numbers];
        var count = 0;
        for (var number = 0; number < Numbers; number++)
            if (number == 0 || (used[number >> 3] & 1 << (number & 7)) != 0) meaning[count++] = (ushort)number;

        var size = BinaryPrimitives.ReadInt32LittleEndian(source[at..]);
        if (size < 0 || size > source.Length - at - 4) throw Damaged();
        var values = new ushort[target.Length / 2];
        Huffman(source.Slice(at + 4, size), values);

        var start = 0;
        foreach (var parts in channels)
        {
            for (var part = 0; part < parts; part++) Wavelet(values.AsSpan(start + part), width, parts, lines, width * parts, count - 1 < 1 << 14);
            start += width * parts * lines;
        }
        // The values lie channel by channel, the target wants them line by line.
        var to = 0;
        for (var line = 0; line < lines; line++)
        {
            start = 0;
            foreach (var parts in channels)
            {
                foreach (var value in values.AsSpan(start + line * width * parts, width * parts))
                {
                    BinaryPrimitives.WriteUInt16LittleEndian(target[to..], meaning[value]);
                    to += 2;
                }
                start += width * parts * lines;
            }
        }
    }

    private static InvalidDataException Damaged() => new("The .exr file is damaged or cut off.");

    // The highest bit of a byte comes first.
    private ref struct Bits(ReadOnlySpan<byte> bytes)
    {
        private readonly ReadOnlySpan<byte> _bytes = bytes;
        private ulong _held;
        private int _count, _next;
        public readonly int Next => _next;

        public int Take(int count)
        {
            while (_count < count)
            {
                _held = _held << 8 | _bytes[_next++];
                _count += 8;
            }
            _count -= count;
            return (int)(_held >> _count) & (1 << count) - 1;
        }
    }

    private static void Huffman(ReadOnlySpan<byte> source, Span<ushort> target)
    {
        if (source.Length == 0 && target.Length == 0) return;
        int first = BinaryPrimitives.ReadInt32LittleEndian(source), repeat = BinaryPrimitives.ReadInt32LittleEndian(source[4..]);
        long bits = BinaryPrimitives.ReadUInt32LittleEndian(source[12..]);
        if (first < 0 || repeat < first || repeat >= Symbols) throw Damaged();
        source = source[20..];

        // The length of each symbol's code; 59 to 63 stand for a run of symbols without a code.
        var lengths = new byte[Symbols];
        var table = new Bits(source);
        for (var symbol = first; symbol <= repeat; symbol++)
        {
            var length = table.Take(6);
            if (length <= LongestCode) lengths[symbol] = (byte)length;
            else
            {
                symbol += (length == 63 ? table.Take(8) + 6 : length - 59 + 2) - 1;
                if (symbol > repeat) throw Damaged();
            }
        }
        source = source[table.Next..];
        if (bits > source.Length * 8L) throw Damaged();

        // Only the lengths are stored. The codes of one length follow each other in the order of their symbols, the longest ones begin at 0.
        var counts = new int[LongestCode + 1];
        foreach (var length in lengths) counts[length]++;
        counts[0] = 0;
        var lowest = new long[LongestCode + 1];
        var begin = new int[LongestCode + 2];
        long code = 0;
        for (var length = LongestCode; length > 0; length--)
        {
            lowest[length] = code;
            code = code + counts[length] >> 1;
        }
        for (var length = 1; length <= LongestCode; length++) begin[length + 1] = begin[length] + counts[length];
        var ordered = new int[begin[^1]];
        var fill = (int[])begin.Clone();
        for (var symbol = first; symbol <= repeat; symbol++)
            if (lengths[symbol] > 0) ordered[fill[lengths[symbol]]++] = symbol;

        var data = new Bits(source);
        var to = 0;
        while (bits > 0)
        {
            long read = 0;
            var length = 0;
            long place;
            do
            {
                if (++length > LongestCode || --bits < 0) throw Damaged();
                read = read << 1 | (uint)data.Take(1);
                place = read - lowest[length];
            }
            while (place < 0 || place >= counts[length]);
            var symbol = ordered[begin[length] + (int)place];
            if (symbol != repeat) target[to++] = (ushort)symbol;
            else
            {
                // The last number again, so many times.
                if ((bits -= 8) < 0) throw Damaged();
                var times = data.Take(8);
                target.Slice(to, times).Fill(target[to - 1]);
                to += times;
            }
        }
        if (to != target.Length) throw Damaged();
    }

    // Undoes the wavelet from the coarsest level to the finest. stepX and stepY: the distance of two neighbours in the array.
    private static void Wavelet(Span<ushort> values, int width, int stepX, int height, int stepY, bool small)
    {
        var top = 1;
        while (top * 2 <= Math.Min(width, height)) top *= 2;
        for (var near = top / 2; near >= 1; near /= 2)
        {
            var far = near * 2;
            var y = 0;
            for (; y + far <= height; y += far)
            {
                var x = 0;
                for (; x + far <= width; x += far)
                {
                    int a = y * stepY + x * stepX, b = a + near * stepX, c = a + near * stepY, d = c + near * stepX;
                    Undo(ref values[a], ref values[c], small);
                    Undo(ref values[b], ref values[d], small);
                    Undo(ref values[a], ref values[b], small);
                    Undo(ref values[c], ref values[d], small);
                }
                if ((width & near) != 0) Undo(ref values[y * stepY + x * stepX], ref values[(y + near) * stepY + x * stepX], small);
            }
            if ((height & near) == 0) continue;
            for (var x = 0; x + far <= width; x += far) Undo(ref values[y * stepY + x * stepX], ref values[y * stepY + (x + near) * stepX], small);
        }
    }

    // A mean and a difference become the two numbers again; numbers of 16 bits wrap around.
    private static void Undo(ref ushort low, ref ushort high, bool small)
    {
        if (small)
        {
            int difference = (short)high, one = (short)low + (difference & 1) + (difference >> 1);
            (low, high) = ((ushort)one, (ushort)(one - difference));
        }
        else
        {
            var other = low - (high >> 1) & 0xffff;
            (low, high) = ((ushort)(high + other - 0x8000), (ushort)other);
        }
    }
}
