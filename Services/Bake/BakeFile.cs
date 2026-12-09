using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models;

namespace LiberaFx.Services.Bake;

/// <summary>LFBK, the one container for baked data (docs/design/bake.md). Mirrors Runtime liberafx/LbBake.h.</summary>
public static class BakeFile
{
    public const string FileExtension = ".lfxbake";
    public const int Version = FormatVersions.BakedData;
    public const int HeaderBytes = 144;
    public const int MaxAxis = 256;
    public const long MaxCells = 1L << 24;
    public const int MaxFrames = 4096;
    public const long MaxPayload = 256L << 20;

    public enum BakeKind : uint { FieldSequence = 1, FlowMap = 2, PointSet = 3, Sdf = 4 }

    public sealed record Header(BakeKind Kind, int Channels, int[] Dims, int Frames, float FrameRate, bool Loop,
        byte[] Semantics, double[] BoxMin, double[] BoxSize, double MaxDistance, byte[] SourceHash)
    {
        public long CellsPerFrame => (long)Dims[0] * Dims[1] * Dims[2];
        public long ValuesPerFrame => CellsPerFrame * Channels;
    }

    public sealed record Data(Header Header, float[] Values)
    {
        public ReadOnlySpan<float> Frame(int index) => Values.AsSpan((int)(index * Header.ValuesPerFrame), (int)Header.ValuesPerFrame);
    }

    /// <summary>SHA-256 of a canonical source description (graph JSON + bake settings), for staleness checks.</summary>
    public static byte[] SourceHash(string canonicalSource) => SHA256.HashData(Encoding.UTF8.GetBytes(canonicalSource));

    public static byte[] Write(Header header, ReadOnlySpan<float> values)
    {
        Validate(header);
        if (values.Length != header.ValuesPerFrame * header.Frames || values.Length * 4L > MaxPayload)
            throw new InvalidDataException("Baked values do not match the header.");
        foreach (var value in values)
            if (!float.IsFinite(value)) throw new InvalidDataException("Baked values must be finite.");
        var bytes = new byte[HeaderBytes + values.Length * 4];
        var span = bytes.AsSpan();
        "LFBK"u8.CopyTo(span);
        BinaryPrimitives.WriteUInt32LittleEndian(span[4..], Version);
        BinaryPrimitives.WriteUInt32LittleEndian(span[8..], (uint)header.Kind);
        BinaryPrimitives.WriteUInt32LittleEndian(span[12..], (uint)header.Channels);
        BinaryPrimitives.WriteUInt32LittleEndian(span[16..], 0);
        for (var k = 0; k < 3; k++) BinaryPrimitives.WriteUInt32LittleEndian(span[(20 + 4 * k)..], (uint)header.Dims[k]);
        BinaryPrimitives.WriteUInt32LittleEndian(span[32..], (uint)header.Frames);
        BinaryPrimitives.WriteSingleLittleEndian(span[36..], header.FrameRate);
        BinaryPrimitives.WriteUInt32LittleEndian(span[40..], header.Loop ? 1u : 0u);
        header.Semantics.CopyTo(span[44..48]);
        for (var k = 0; k < 3; k++)
        {
            BinaryPrimitives.WriteDoubleLittleEndian(span[(48 + 8 * k)..], header.BoxMin[k]);
            BinaryPrimitives.WriteDoubleLittleEndian(span[(72 + 8 * k)..], header.BoxSize[k]);
        }
        BinaryPrimitives.WriteDoubleLittleEndian(span[96..], header.MaxDistance);
        header.SourceHash.CopyTo(span[104..136]);
        BinaryPrimitives.WriteUInt64LittleEndian(span[136..], (ulong)values.Length * 4);
        for (var i = 0; i < values.Length; i++) BinaryPrimitives.WriteSingleLittleEndian(span[(HeaderBytes + 4 * i)..], values[i]);
        return bytes;
    }

    public static Data Read(ReadOnlySpan<byte> bytes)
    {
        if (bytes.Length < HeaderBytes || !bytes[..4].SequenceEqual("LFBK"u8) ||
            BinaryPrimitives.ReadUInt32LittleEndian(bytes[4..]) != Version)
            throw new InvalidDataException("Not a version 1 baked data file.");
        var format = BinaryPrimitives.ReadUInt32LittleEndian(bytes[16..]);
        var flags = BinaryPrimitives.ReadUInt32LittleEndian(bytes[40..]);
        if (format > 1 || (flags & ~1u) != 0) throw new InvalidDataException("Unsupported baked value format or flags.");
        var dims = new int[3];
        var boxMin = new double[3];
        var boxSize = new double[3];
        for (var k = 0; k < 3; k++)
        {
            dims[k] = (int)Math.Min(int.MaxValue, BinaryPrimitives.ReadUInt32LittleEndian(bytes[(20 + 4 * k)..]));
            boxMin[k] = BinaryPrimitives.ReadDoubleLittleEndian(bytes[(48 + 8 * k)..]);
            boxSize[k] = BinaryPrimitives.ReadDoubleLittleEndian(bytes[(72 + 8 * k)..]);
        }
        var header = new Header(
            (BakeKind)BinaryPrimitives.ReadUInt32LittleEndian(bytes[8..]),
            (int)BinaryPrimitives.ReadUInt32LittleEndian(bytes[12..]),
            dims,
            (int)Math.Min(int.MaxValue, BinaryPrimitives.ReadUInt32LittleEndian(bytes[32..])),
            BinaryPrimitives.ReadSingleLittleEndian(bytes[36..]),
            (flags & 1) != 0,
            bytes[44..48].ToArray(),
            boxMin,
            boxSize,
            BinaryPrimitives.ReadDoubleLittleEndian(bytes[96..]),
            bytes[104..136].ToArray());
        Validate(header);
        var count = header.ValuesPerFrame * header.Frames;
        var width = format == 0 ? 4 : 2;
        var payload = BinaryPrimitives.ReadUInt64LittleEndian(bytes[136..]);
        if (payload > (ulong)MaxPayload || payload != (ulong)(count * width) || (ulong)(bytes.Length - HeaderBytes) != payload)
            throw new InvalidDataException("The baked payload size does not match its header.");
        var values = new float[count];
        for (var i = 0; i < count; i++)
        {
            var value = width == 4
                ? BinaryPrimitives.ReadSingleLittleEndian(bytes[(HeaderBytes + 4 * i)..])
                : (float)BinaryPrimitives.ReadHalfLittleEndian(bytes[(HeaderBytes + 2 * i)..]);
            if (!float.IsFinite(value)) throw new InvalidDataException("Baked values must be finite.");
            values[i] = value;
        }
        return new Data(header, values);
    }

    private static void Validate(Header h)
    {
        if (h.Kind is < BakeKind.FieldSequence or > BakeKind.Sdf || h.Channels is < 1 or > 4 || h.Dims.Length != 3 ||
            h.Dims.Any(axis => axis < 1 || (h.Kind != BakeKind.PointSet && axis > MaxAxis)) || h.CellsPerFrame > MaxCells ||
            h.Frames is < 1 or > MaxFrames || !float.IsFinite(h.FrameRate) || h.FrameRate < 0 || (h.Frames > 1 && h.FrameRate <= 0) ||
            h.Semantics.Length != 4 || h.Semantics.Skip(h.Channels).Any(value => value != 0) || h.Semantics.Take(h.Channels).Any(value => value > 7) ||
            h.BoxMin.Length != 3 || h.BoxSize.Length != 3 ||
            h.BoxMin.Any(value => !double.IsFinite(value) || Math.Abs(value) > 1e7) ||
            h.BoxSize.Any(value => !double.IsFinite(value) || value < 0 || value > 1e7) ||
            !double.IsFinite(h.MaxDistance) || h.MaxDistance < 0 || h.SourceHash.Length != 32)
            throw new InvalidDataException("The baked data header is invalid.");
    }
}
