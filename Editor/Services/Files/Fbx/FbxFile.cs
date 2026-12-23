using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace LiberaFx.Services.Files;

/// <summary>A record of a binary FBX: where its properties and the records inside it lie. Nothing of it is read yet.</summary>
public readonly record struct FbxRecord(string Name, int Start, int Count, int Properties, int Children, int End);

/// <summary>
/// The records of a binary FBX 7 (#115). A record is looked for when somebody asks for it, and nothing goes down into the file by itself: records
/// inside each other take neither memory nor stack. A file is data that nobody should trust: every fault is an InvalidDataException.
/// </summary>
public sealed class FbxFile
{
    private const int HeaderBytes = 27;
    /// <summary>What all numbers of a file together may hold when they are unpacked.</summary>
    public const long MostUnpacked = 512L << 20;
    // Deflate cannot make data smaller than this. A file that claims more is refused before any room is made.
    private const long MostPacked = 1032;

    private readonly byte[] _bytes;
    private readonly int _end;
    private readonly bool _wide;
    private long _unpacked;

    /// <param name="bytes">The file, or its beginning.</param>
    /// <param name="length">The length of the whole file.</param>
    private FbxFile(byte[] bytes, long length)
    {
        _bytes = bytes;
        if (!bytes.AsSpan().StartsWith("Kaydara FBX Binary  \0"u8) || bytes.Length < HeaderBytes)
            throw new InvalidDataException(IsText(bytes) ? "FBX: this is an ASCII (text) FBX, and only binary ones are read. Export it as binary." : "FBX: the file does not begin as a binary FBX does.");
        Version = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(23));
        if (Version is < 7000 or >= 8000)
            throw new InvalidDataException($"FBX: the file has version {Version / 1000}.{Version % 1000 / 100}, and only 7 is read. Export it as FBX 2011 or newer.");
        _wide = Version >= 7500;
        _end = (int)Math.Min(length, int.MaxValue);
    }

    public uint Version { get; }

    public static FbxFile Open(byte[] bytes, long? length = null) => new(bytes, length ?? bytes.Length);

    // Text files begin with a remark or with the record of their header.
    private static bool IsText(byte[] bytes)
    {
        var start = bytes.AsSpan(0, Math.Min(bytes.Length, 1024));
        return start.TrimStart(" \t\r\n\uFEFF"u8).StartsWith(";"u8) || start.IndexOf("FBXHeaderExtension"u8) >= 0;
    }

    public static InvalidDataException Fault(FbxRecord record, string what) => new($"FBX record '{Short(record.Name)}' at byte {record.Start}: {what}");
    private static InvalidDataException Fault(int at, string what) => new($"FBX byte {at}: {what}");
    /// <summary>What a damaged file writes into a message: short, and without control characters.</summary>
    public static string Short(string text) => string.Concat(text.Take(32).Select(letter => letter is >= ' ' and < '\x7f' ? letter : '?')) + (text.Length > 32 ? "…" : "");

    /// <summary>The records that no other one holds.</summary>
    public IEnumerable<FbxRecord> Top() => Records(HeaderBytes, _end, true);
    public IEnumerable<FbxRecord> Children(FbxRecord record) => Records(record.Children, record.End, false);
    public FbxRecord? Child(FbxRecord record, string name)
    {
        foreach (var child in Children(record)) if (child.Name == name) return child;
        return null;
    }

    // An empty record ends a list. What stands behind the last list of the file is no data.
    private IEnumerable<FbxRecord> Records(int at, int end, bool top)
    {
        while (top || at < end)
        {
            if (Read(at, end) is not { } record) yield break;
            yield return record;
            at = record.End;
        }
    }

    private FbxRecord? Read(int at, int end)
    {
        var head = _wide ? 25 : 13;
        if (at > Math.Min(end, _bytes.Length) - head) throw Fault(at, "the file ends inside its records.");
        ulong Number(int index) => _wide ? BinaryPrimitives.ReadUInt64LittleEndian(_bytes.AsSpan(at + index * 8)) : BinaryPrimitives.ReadUInt32LittleEndian(_bytes.AsSpan(at + index * 4));
        var (last, count, length) = (Number(0), Number(1), Number(2));
        if (last == 0) return null;
        var properties = at + head + _bytes[at + head - 1];
        if (last > (ulong)end || last < (ulong)properties || length > last - (ulong)properties || count > length)
            throw Fault(at, "a record does not fit into the one around it.");
        if (properties > _bytes.Length) throw Fault(at, "the file ends inside its records.");
        return new(Encoding.UTF8.GetString(_bytes, at + head, properties - at - head), at, (int)count, properties, properties + (int)length, (int)last);
    }

    // ---- properties ----

    /// <summary>The number at a place, 0 when the record has none there.</summary>
    public double Number(FbxRecord record, int index)
    {
        if (Find(record, index) is not { } at) return 0;
        var data = _bytes.AsSpan(at + 1);
        return (char)_bytes[at] switch
        {
            'C' or 'B' => data[0], 'Y' => BinaryPrimitives.ReadInt16LittleEndian(data), 'I' => BinaryPrimitives.ReadInt32LittleEndian(data),
            'L' => BinaryPrimitives.ReadInt64LittleEndian(data), 'F' => BinaryPrimitives.ReadSingleLittleEndian(data), 'D' => BinaryPrimitives.ReadDoubleLittleEndian(data),
            _ => 0
        };
    }

    /// <summary>The number of an object. Null when there is none.</summary>
    public long? Id(FbxRecord record, int index) => Find(record, index) is not { } at ? null : (char)_bytes[at] switch
    {
        'L' => BinaryPrimitives.ReadInt64LittleEndian(_bytes.AsSpan(at + 1)), 'I' => BinaryPrimitives.ReadInt32LittleEndian(_bytes.AsSpan(at + 1)), _ => null
    };

    public string Text(FbxRecord record, int index) => Find(record, index) is { } at && _bytes[at] == 'S'
        ? Encoding.UTF8.GetString(_bytes, at + 5, Math.Min(256, BinaryPrimitives.ReadInt32LittleEndian(_bytes.AsSpan(at + 1)))) : "";

    // Where a property begins. Each one is as long as its type says, so all before it are walked over.
    private int? Find(FbxRecord record, int index)
    {
        if (index >= record.Count) return null;
        for (var at = record.Properties; ; index--)
        {
            var next = Next(record, at);
            if (index == 0) return at;
            at = next;
        }
    }

    private int Next(FbxRecord record, int at)
    {
        long left = Math.Min(record.Children, _bytes.Length) - at - 1;
        if (left < 0) throw Fault(record, "a property is missing.");
        var type = (char)_bytes[at];
        long Long(int offset) => left >= offset + 4 ? BinaryPrimitives.ReadUInt32LittleEndian(_bytes.AsSpan(at + 1 + offset)) : throw Fault(record, "a property is cut.");
        var size = type switch
        {
            'C' or 'B' => 1, 'Y' => 2, 'I' or 'F' => 4, 'L' or 'D' => 8, 'S' or 'R' => 4 + Long(0), 'f' or 'd' or 'l' or 'i' or 'b' or 'c' => 12 + Long(8),
            _ => throw Fault(record, "a property has a type that nobody knows.")
        };
        return size <= left ? at + 1 + (int)size : throw Fault(record, "a property is longer than its record.");
    }

    // ---- lists of numbers ----

    /// <summary>The list of a record: how many numbers, of which type, and whether they are packed.</summary>
    private (int At, char Type, int Width, long Length, bool Packed, int Stored) List(FbxRecord record, int most)
    {
        if (Find(record, 0) is not { } at) throw Fault(record, "the list is missing.");
        var type = (char)_bytes[at];
        var width = type switch { 'f' or 'i' => 4, 'd' or 'l' => 8, _ => throw Fault(record, "it holds no list of numbers.") };
        long Part(int index) => BinaryPrimitives.ReadUInt32LittleEndian(_bytes.AsSpan(at + 1 + index * 4));
        var (length, encoding, stored) = (Part(0), Part(1), Part(2));
        if (encoding > 1) throw Fault(record, $"the list is packed in a way that nobody knows ({encoding}).");
        if (length > most) throw Fault(record, $"the list has {length} numbers. At most {most} are read; make the model simpler in the tool that wrote it.");
        if (encoding == 0 ? stored != length * width : length * width > stored * MostPacked) throw Fault(record, $"the list says that it has {length} numbers, and the file does not hold them.");
        if ((_unpacked += length * width) > MostUnpacked) throw new InvalidDataException($"FBX: the lists of the file take more than {MostUnpacked >> 20} MB. Export a simpler scene.");
        return (at + 13, type, width, length, encoding == 1, (int)stored);
    }

    public double[] Doubles(FbxRecord record, int most) => Unpack(record, most, (type, data) => type switch
    {
        'd' => BinaryPrimitives.ReadDoubleLittleEndian(data), 'f' => BinaryPrimitives.ReadSingleLittleEndian(data), _ => throw Fault(record, "it holds no numbers with a point.")
    });

    public float[] Floats(FbxRecord record, int most) => Unpack(record, most, (type, data) => type switch
    {
        'd' => (float)BinaryPrimitives.ReadDoubleLittleEndian(data), 'f' => BinaryPrimitives.ReadSingleLittleEndian(data), _ => throw Fault(record, "it holds no numbers with a point.")
    });

    public int[] Whole(FbxRecord record, int most) => Unpack(record, most, (type, data) =>
        type == 'i' ? BinaryPrimitives.ReadInt32LittleEndian(data) : throw Fault(record, "it holds no whole numbers."));

    private delegate T Take<T>(char type, ReadOnlySpan<byte> data);

    private T[] Unpack<T>(FbxRecord record, int most, Take<T> take)
    {
        var (at, type, width, length, packed, stored) = List(record, most);
        var values = new T[length];
        if (!packed)
        {
            for (var i = 0; i < values.Length; i++) values[i] = take(type, _bytes.AsSpan(at + i * width, width));
            return values;
        }
        try
        {
            using var stream = new ZLibStream(new MemoryStream(_bytes, at, stored), CompressionMode.Decompress);
            var part = new byte[(int)Math.Min(length * width, 1 << 16)];
            for (var done = 0; done < values.Length;)
            {
                var read = Math.Min(part.Length / width, values.Length - done);
                stream.ReadExactly(part, 0, read * width);
                for (var i = 0; i < read; i++) values[done + i] = take(type, part.AsSpan(i * width, width));
                done += read;
            }
        }
        catch (EndOfStreamException) { throw Fault(record, $"the list says that it has {length} numbers, and the file does not hold them."); }
        catch (Exception exception) when (exception is IOException || exception is InvalidDataException && !exception.Message.StartsWith("FBX", StringComparison.Ordinal)) { throw Fault(record, "the packed list is damaged."); }
        return values;
    }
}
