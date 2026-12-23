using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Bake;

/// <summary>LFBK, the one container for baked data (docs/design/bake.md). Mirrors Runtime Core/Source/Package/LbBake.h.</summary>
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
    /// <summary>Point Set (bake.md §2.1): 12 floats a point (position 3, normal 3, colour 4, uv0 2).</summary>
    public const int PointChannels = 12;
    public enum Primitive : uint { Points = 0, Lines = 1, Triangles = 2 }
    /// <summary>Point Set only (#116): values that belong to the points under an attribute name, Width floats a point.</summary>
    public sealed record PointColumn(string Name, int Width, float[] Values);

    public sealed record Header(BakeKind Kind, int Channels, int[] Dims, int Frames, float FrameRate, bool Loop,
        byte[] Semantics, double[] BoxMin, double[] BoxSize, double MaxDistance, byte[] SourceHash)
    {
        public long CellsPerFrame => (long)Dims[0] * Dims[1] * Dims[2];
        public long ValuesPerFrame => CellsPerFrame * Channels;
    }

    public sealed record Data(Header Header, float[] Values)
    {
        /// <summary>Point Set only: the primitive kind and its indices (two a line, three a triangle).</summary>
        public Primitive PointPrimitive { get; init; }
        public uint[] Indices { get; init; } = [];
        public IReadOnlyList<PointColumn> Columns { get; init; } = [];
        public ReadOnlySpan<float> Frame(int index) => Values.AsSpan((int)(index * Header.ValuesPerFrame), (int)Header.ValuesPerFrame);
    }

    /// <summary>SHA-256 of a canonical source description (graph JSON + bake settings), for staleness checks.</summary>
    public static byte[] SourceHash(string canonicalSource) => SHA256.HashData(Encoding.UTF8.GetBytes(canonicalSource));

    public static byte[] Write(Header header, ReadOnlySpan<float> values)
    {
        Validate(header);
        if (header.Kind == BakeKind.PointSet) throw new InvalidDataException("Write Point Sets with WritePoints.");
        return WriteCore(header, values, []);
    }

    /// <summary>
    /// A Point Set LFBK: 12 floats a point, then u32 primitive kind, u32 index count and the indices, then u32 column count and
    /// per column u32 name length, the name, u32 width and its floats.
    /// </summary>
    public static byte[] WritePoints(double[] boxMin, double[] boxSize, byte[] sourceHash, ReadOnlySpan<float> points,
        Primitive primitive, ReadOnlySpan<uint> indices, IReadOnlyList<PointColumn>? columns = null)
    {
        if (points.Length == 0 || points.Length % PointChannels != 0) throw new InvalidDataException("A frozen Point Set needs 12 floats a point.");
        var count = points.Length / PointChannels;
        ValidateIndices(primitive, indices, count);
        columns ??= [];
        ValidateColumns(columns, count);
        var header = new Header(BakeKind.PointSet, PointChannels, [count, 1, 1], 1, 0, false, new byte[4], boxMin, boxSize, 0, sourceHash);
        Validate(header);
        var tail = new byte[checked(12 + indices.Length * 4 + columns.Sum(column => 8 + column.Name.Length + column.Values.Length * 4))];
        BinaryPrimitives.WriteUInt32LittleEndian(tail, (uint)primitive);
        BinaryPrimitives.WriteUInt32LittleEndian(tail.AsSpan(4), (uint)indices.Length);
        for (var i = 0; i < indices.Length; i++) BinaryPrimitives.WriteUInt32LittleEndian(tail.AsSpan(8 + 4 * i), indices[i]);
        var at = tail.AsSpan(8 + indices.Length * 4);
        BinaryPrimitives.WriteUInt32LittleEndian(at, (uint)columns.Count);
        at = at[4..];
        foreach (var column in columns)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(at, (uint)column.Name.Length);
            Encoding.ASCII.GetBytes(column.Name, at[4..]);
            at = at[(4 + column.Name.Length)..];
            BinaryPrimitives.WriteUInt32LittleEndian(at, (uint)column.Width);
            at = at[4..];
            foreach (var value in column.Values)
            {
                BinaryPrimitives.WriteSingleLittleEndian(at, value);
                at = at[4..];
            }
        }
        return WriteCore(header, points, tail);
    }

    private static void ValidateColumns(IReadOnlyList<PointColumn> columns, int points)
    {
        if (columns.Count > PointAttributeColumns.MaximumColumns)
            throw new InvalidDataException($"Baked points have at most {PointAttributeColumns.MaximumColumns} attributes.");
        for (var index = 0; index < columns.Count; index++)
        {
            var column = columns[index];
            if (!PointAttributeColumns.IsName(column.Name) || columns.Take(index).Any(other => other.Name == column.Name))
                throw new InvalidDataException($"Baked points cannot have an attribute named '{column.Name}' here: it is no attribute name, or there twice.");
            if (column.Width is < 1 or > 4 || column.Values.Length != (long)points * column.Width || column.Values.Any(value => !float.IsFinite(value)))
                throw new InvalidDataException($"Attribute '{column.Name}' of the baked points needs 1 to 4 finite values for each point.");
        }
    }

    // The block that ends the file. Every count is compared with the bytes that are there before anything is allocated.
    private static PointColumn[] ReadColumns(ReadOnlySpan<byte> bytes, int points)
    {
        const string malformed = "The attributes of the baked points do not match their size.";
        if (bytes.Length < 4) throw new InvalidDataException(malformed);
        var count = BinaryPrimitives.ReadUInt32LittleEndian(bytes);
        if (count > PointAttributeColumns.MaximumColumns) throw new InvalidDataException(malformed);
        bytes = bytes[4..];
        var columns = new PointColumn[count];
        for (var index = 0; index < columns.Length; index++)
        {
            var length = bytes.Length < 4 ? 0 : BinaryPrimitives.ReadUInt32LittleEndian(bytes);
            if (length is 0 or > PointAttributeColumns.MaximumNameLength || bytes.Length < 8 + length) throw new InvalidDataException(malformed);
            var name = Encoding.Latin1.GetString(bytes.Slice(4, (int)length));
            var width = BinaryPrimitives.ReadUInt32LittleEndian(bytes[(int)(4 + length)..]);
            bytes = bytes[(int)(8 + length)..];
            var size = (long)points * width * 4;
            if (width is < 1 or > 4 || size > bytes.Length) throw new InvalidDataException(malformed);
            var values = new float[size / 4];
            for (var i = 0; i < values.Length; i++) values[i] = BinaryPrimitives.ReadSingleLittleEndian(bytes[(4 * i)..]);
            columns[index] = new(name, (int)width, values);
            bytes = bytes[(int)size..];
        }
        if (bytes.Length != 0) throw new InvalidDataException(malformed);
        ValidateColumns(columns, points);
        return columns;
    }

    private static void ValidateIndices(Primitive primitive, ReadOnlySpan<uint> indices, long count)
    {
        if (primitive > Primitive.Triangles || (primitive == Primitive.Points && indices.Length != 0) ||
            (primitive == Primitive.Lines && indices.Length % 2 != 0) || (primitive == Primitive.Triangles && indices.Length % 3 != 0) ||
            indices.Length > 3 * MaxCells)
            throw new InvalidDataException("The frozen Point Set's primitives are malformed.");
        foreach (var index in indices)
            if (index >= count) throw new InvalidDataException("A frozen Point Set index is past its points.");
    }

    private static byte[] WriteCore(Header header, ReadOnlySpan<float> values, ReadOnlySpan<byte> tail)
    {
        if (values.Length != header.ValuesPerFrame * header.Frames || values.Length * 4L > MaxPayload)
            throw new InvalidDataException("Baked values do not match the header.");
        foreach (var value in values)
            if (!float.IsFinite(value)) throw new InvalidDataException("Baked values must be finite.");
        var bytes = new byte[HeaderBytes + values.Length * 4 + tail.Length];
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
        tail.CopyTo(span[(HeaderBytes + values.Length * 4)..]);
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
        if (payload > (ulong)MaxPayload || payload != (ulong)(count * width) || (ulong)(bytes.Length - HeaderBytes) < payload)
            throw new InvalidDataException("The baked payload size does not match its header.");
        var tail = bytes[(HeaderBytes + (int)payload)..];
        var primitive = Primitive.Points;
        uint[] indices = [];
        PointColumn[] columns = [];
        if (header.Kind == BakeKind.PointSet)
        {
            if (tail.Length < 8) throw new InvalidDataException("The frozen Point Set has no primitive block.");
            primitive = (Primitive)BinaryPrimitives.ReadUInt32LittleEndian(tail);
            var indexCount = BinaryPrimitives.ReadUInt32LittleEndian(tail[4..]);
            if (indexCount > 3 * MaxCells || tail.Length < 8 + (long)indexCount * 4)
                throw new InvalidDataException("The frozen Point Set's primitive block does not match its size.");
            indices = new uint[indexCount];
            for (var i = 0; i < indices.Length; i++) indices[i] = BinaryPrimitives.ReadUInt32LittleEndian(tail[(8 + 4 * i)..]);
            ValidateIndices(primitive, indices, header.Dims[0]);
            columns = ReadColumns(tail[(8 + indices.Length * 4)..], header.Dims[0]);
        }
        else if (tail.Length != 0) throw new InvalidDataException("The baked payload size does not match its header.");
        var values = new float[count];
        for (var i = 0; i < count; i++)
        {
            var value = width == 4
                ? BinaryPrimitives.ReadSingleLittleEndian(bytes[(HeaderBytes + 4 * i)..])
                : (float)BinaryPrimitives.ReadHalfLittleEndian(bytes[(HeaderBytes + 2 * i)..]);
            if (!float.IsFinite(value)) throw new InvalidDataException("Baked values must be finite.");
            values[i] = value;
        }
        return new Data(header, values) { PointPrimitive = primitive, Indices = indices, Columns = columns };
    }

    private static void Validate(Header h)
    {
        if (h.Kind is < BakeKind.FieldSequence or > BakeKind.Sdf || h.Dims.Length != 3 ||
            (h.Kind == BakeKind.PointSet
                ? h.Channels != PointChannels || h.Frames != 1 || h.Dims[1] != 1 || h.Dims[2] != 1 || h.Semantics.Any(value => value != 0)
                : h.Channels is < 1 or > 4) ||
            h.Dims.Any(axis => axis < 1 || (h.Kind != BakeKind.PointSet && axis > MaxAxis)) || h.CellsPerFrame > MaxCells ||
            h.Frames is < 1 or > MaxFrames || !float.IsFinite(h.FrameRate) || h.FrameRate < 0 || (h.Frames > 1 && h.FrameRate <= 0) ||
            h.Semantics.Length != 4 || h.Semantics.Skip(Math.Min(h.Channels, 4)).Any(value => value != 0) || h.Semantics.Take(h.Channels).Any(value => value > 7) ||
            h.BoxMin.Length != 3 || h.BoxSize.Length != 3 ||
            h.BoxMin.Any(value => !double.IsFinite(value) || Math.Abs(value) > 1e7) ||
            h.BoxSize.Any(value => !double.IsFinite(value) || value < 0 || value > 1e7) ||
            !double.IsFinite(h.MaxDistance) || h.MaxDistance < 0 || h.SourceHash.Length != 32)
            throw new InvalidDataException("The baked data header is invalid.");
    }
}
