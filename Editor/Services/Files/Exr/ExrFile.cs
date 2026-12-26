using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace LiberaFx.Services.Files;

/// <summary>
/// A flat .exr picture of 16 or 32 bit floats (#351), as tools write places and rotations of vertices into it: uncompressed, RLE, ZIPS,
/// ZIP or PIZ. Nothing here loses a number, so everything else is refused by its name. The file comes from outside: every size is
/// checked before memory is taken for it.
/// </summary>
/// <param name="Pixels">Four floats a pixel (red, green, blue, alpha), the first row on top. A channel that the file lacks is 0, alpha 1.</param>
public sealed record ExrFile(int Width, int Height, float[] Pixels, bool HasAlpha)
{
    /// <summary>As many texels as a Vertex Animation can have (1,024 x 8,192).</summary>
    public const int MaxPixels = 1 << 23;
    public const long MaxBytes = 256L << 20;
    private const int MaxHeaderBytes = 1 << 20, MaxChannels = 64;
    /// <summary>The unpacked lines of one block: the widest picture with four channels of 32 bits.</summary>
    private const long MaxBlockBytes = MaxPixels * 16L;
    /// <summary>Of the packings that are read ZIP makes the most out of a byte: 1,032.</summary>
    private const long MostUnpacked = 1032;
    private static readonly string[] Compressions = ["none", "RLE", "ZIPS", "ZIP", "PIZ", "PXR24", "B44", "B44A", "DWAA", "DWAB"];

    private sealed record Channel(string Name, int Type, int Lane)
    {
        public int Bytes => Type == Half ? 2 : 4;
    }
    private const int Half = 1, Float = 2;

    public ReadOnlySpan<float> At(int x, int y) => Pixels.AsSpan((y * Width + x) * 4, 4);

    public static ExrFile Read(byte[] bytes)
    {
        try { return Parse(bytes); }
        // A number in the file points behind its end.
        catch (Exception exception) when (exception is ArgumentException or IndexOutOfRangeException or EndOfStreamException or OverflowException)
        {
            throw new InvalidDataException("The .exr file is damaged or cut off.", exception);
        }
    }

    private static ExrFile Parse(byte[] bytes)
    {
        if (bytes.Length > MaxBytes) throw new InvalidDataException($"The .exr file has {bytes.Length >> 20} MB. At most {MaxBytes >> 20} MB are read.");
        if (bytes.Length < 8 || BinaryPrimitives.ReadUInt32LittleEndian(bytes) != 20000630) throw new InvalidDataException("This is no .exr file.");
        var version = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4));
        if ((version & 0xff) != 2) throw new InvalidDataException($"Version {version & 0xff} of .exr is not read.");
        if ((version & 0x1800) != 0) throw new InvalidDataException("The .exr file has several parts or deep pixels. Write one flat picture.");
        if ((version & 0x200) != 0) throw new InvalidDataException("The .exr file is made of tiles. Write it with scan lines.");

        var at = 8;
        List<Channel>? channels = null;
        int compression = -1, left = 0, top = 0, width = 0, height = 0;
        while (bytes[at] != 0)
        {
            var name = Name(bytes, ref at);
            var type = Name(bytes, ref at);
            var size = Whole(bytes, at);
            at += 4;
            if (size < 0 || at + (long)size >= bytes.Length || at + (long)size > MaxHeaderBytes) throw new InvalidDataException("The .exr file has a damaged header.");
            var value = bytes.AsSpan(at, size);
            at += size;
            switch (name, type)
            {
                case ("channels", "chlist"): channels = Channels(value); break;
                case ("compression", "compression"): compression = value[0]; break;
                case ("dataWindow", "box2i"):
                    left = Whole(value, 0);
                    top = Whole(value, 4);
                    long wide = (long)Whole(value, 8) - left + 1, high = (long)Whole(value, 12) - top + 1;
                    if (wide <= 0 || high <= 0) throw new InvalidDataException("The .exr file has no pixels.");
                    if (wide > MaxPixels || high > MaxPixels || wide * high > MaxPixels)
                        throw new InvalidDataException($"The .exr file has {wide} x {high} pixels. At most {MaxPixels} are read.");
                    (width, height) = ((int)wide, (int)high);
                    break;
            }
        }
        ++at;
        if (channels is null || compression < 0 || width == 0) throw new InvalidDataException("The .exr file has a damaged header.");
        if (compression > 4)
            throw new InvalidDataException($"The .exr file is compressed with {(compression < Compressions.Length ? Compressions[compression] : compression)}. Write it with ZIP, PIZ or without compression.");
        return new(width, height, Lines(bytes, at, channels, compression, top, width, height), channels.Any(channel => channel.Lane == 3));
    }

    private static List<Channel> Channels(ReadOnlySpan<byte> value)
    {
        var channels = new List<Channel>();
        string? layer = null;
        for (var at = 0; value[at] != 0;)
        {
            var name = Name(value, ref at);
            int type = Whole(value, at), wide = Whole(value, at + 8), high = Whole(value, at + 12);
            at += 16;
            if (channels.Count == MaxChannels) throw new InvalidDataException($"The .exr file has more than {MaxChannels} channels.");
            if (type is < 0 or > 2) throw new InvalidDataException("The .exr file has a damaged header.");
            if (wide != 1 || high != 1) throw new InvalidDataException($"The channel {name} of the .exr file has fewer pixels than the picture. Write all channels in full.");
            var cut = name.LastIndexOf('.') + 1;
            var lane = name[cut..] switch { "R" => 0, "G" => 1, "B" => 2, "A" => 3, _ => -1 };
            if (lane >= 0)
            {
                if (layer is not null && layer != name[..cut]) throw new InvalidDataException("The .exr file has several layers. Write only the one with the movement.");
                layer = name[..cut];
                if (type is not (Half or Float)) throw new InvalidDataException($"The channel {name} of the .exr file holds whole numbers. Write 16 or 32 bit floats.");
            }
            channels.Add(new(name, type, lane));
        }
        foreach (var lane in (int[])[0, 1, 2])
            if (channels.Count(channel => channel.Lane == lane) != 1) throw new InvalidDataException("The .exr file needs the channels R, G and B.");
        return channels;
    }

    private static float[] Lines(byte[] bytes, int table, List<Channel> channels, int compression, int top, int width, int height)
    {
        var linesPerBlock = compression switch { 3 => 16, 4 => 32, _ => 1 };
        var blocks = (height + linesPerBlock - 1) / linesPerBlock;
        var wide = (long)channels.Sum(channel => channel.Bytes) * width;
        if (wide * height > bytes.Length * MostUnpacked) throw new InvalidDataException("The .exr file is damaged or cut off.");
        var most = wide * Math.Min(linesPerBlock, height);
        if (most > MaxBlockBytes) throw new InvalidDataException("The .exr file has too many channels for its width. Write only R, G, B and A.");
        var lineBytes = (int)wide;
        // Each block has a place of 8 bytes in the table and a head of 8 bytes.
        if (table + blocks * 16L > bytes.Length) throw new InvalidDataException("The .exr file is damaged or cut off.");
        var pixels = new float[width * height * 4];
        if (channels.All(channel => channel.Lane != 3))
            for (var alpha = 3; alpha < pixels.Length; alpha += 4) pixels[alpha] = 1;
        var raw = new byte[most];
        var work = new byte[raw.Length];
        var seen = new bool[blocks];
        int[] parts = [.. channels.Select(channel => channel.Bytes / 2)];
        for (var block = 0; block < blocks; ++block)
        {
            var place = BinaryPrimitives.ReadInt64LittleEndian(bytes.AsSpan(table + block * 8));
            if (place < table + blocks * 8L || place > bytes.Length - 8) throw new InvalidDataException("The .exr file is damaged or cut off.");
            var line = (long)Whole(bytes, (int)place) - top;
            var size = Whole(bytes, (int)place + 4);
            if (line < 0 || line >= height || line % linesPerBlock != 0 || seen[line / linesPerBlock] || size < 0 || size > bytes.Length - 8 - place)
                throw new InvalidDataException("The .exr file is damaged or cut off.");
            seen[line / linesPerBlock] = true;
            var lines = (int)Math.Min(linesPerBlock, height - line);
            var expected = lineBytes * lines;
            var stored = bytes.AsSpan((int)place + 8, size);
            // A block that would not become smaller is stored as it is.
            if (size == expected) stored.CopyTo(raw);
            else if (compression == 0 || size > expected) throw new InvalidDataException("The .exr file is damaged or cut off.");
            else if (compression == 4) ExrPiz.Unpack(stored, parts, width, lines, raw.AsSpan(0, expected));
            else
            {
                if (compression == 1) RunLengths(stored, work.AsSpan(0, expected));
                else Inflate(bytes, (int)place + 8, size, work.AsSpan(0, expected));
                Restore(work.AsSpan(0, expected), raw);
            }
            var at = 0;
            for (var row = 0; row < lines; ++row)
                foreach (var channel in channels)
                {
                    if (channel.Lane >= 0)
                    {
                        var target = (int)(line + row) * width * 4 + channel.Lane;
                        for (var x = 0; x < width; ++x, target += 4)
                            pixels[target] = channel.Type == Half ? (float)BinaryPrimitives.ReadHalfLittleEndian(raw.AsSpan(at + x * 2))
                                : BinaryPrimitives.ReadSingleLittleEndian(raw.AsSpan(at + x * 4));
                    }
                    at += channel.Bytes * width;
                }
        }
        return pixels;
    }

    private static void Inflate(byte[] bytes, int at, int size, Span<byte> target)
    {
        try
        {
            using var stream = new ZLibStream(new MemoryStream(bytes, at, size, writable: false), CompressionMode.Decompress);
            stream.ReadExactly(target);
        }
        catch (InvalidDataException exception) { throw new InvalidDataException("The .exr file is damaged or cut off.", exception); }
    }

    // A count below 0: so many bytes as they are; else the next byte, count + 1 times.
    private static void RunLengths(ReadOnlySpan<byte> source, Span<byte> target)
    {
        int from = 0, to = 0;
        while (from < source.Length)
        {
            int count = (sbyte)source[from++];
            if (count < 0)
            {
                source.Slice(from, -count).CopyTo(target[to..]);
                from -= count;
                to -= count;
            }
            else
            {
                target.Slice(to, count + 1).Fill(source[from++]);
                to += count + 1;
            }
        }
        if (to != target.Length) throw new InvalidDataException("The .exr file is damaged or cut off.");
    }

    // The bytes are stored as differences, all even ones before all odd ones.
    private static void Restore(Span<byte> stored, Span<byte> target)
    {
        for (var index = 1; index < stored.Length; ++index) stored[index] = (byte)(stored[index - 1] + stored[index] - 128);
        var half = (stored.Length + 1) / 2;
        for (var index = 0; index < stored.Length; ++index) target[index] = stored[(index & 1) == 0 ? index / 2 : half + index / 2];
    }

    private static int Whole(ReadOnlySpan<byte> bytes, int at) => BinaryPrimitives.ReadInt32LittleEndian(bytes[at..]);

    private static string Name(ReadOnlySpan<byte> bytes, ref int at)
    {
        var length = bytes[at..].IndexOf((byte)0);
        if (length is < 0 or > 255) throw new InvalidDataException("The .exr file has a damaged header.");
        var name = Encoding.UTF8.GetString(bytes.Slice(at, length));
        at += length + 1;
        return name;
    }
}
