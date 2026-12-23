using System.Buffers.Binary;
using System.Text.Json;

namespace LiberaFx.Services.Files;

public sealed partial class GltfFile
{
    /// <summary>The most values of one accessor (256 MB of numbers). A list without data in the file is as small as its count is big.</summary>
    public const int MaxValues = 64 << 20;
    // Without data it takes nothing in the file, so a small file could ask for any amount of zeros, again and again.
    private const int MaxEmptyValues = 16 << 20;

    private const int Int8 = 5120, UInt8 = 5121, Int16 = 5122, UInt16 = 5123, UInt32 = 5125, Float32 = 5126;

    private sealed record Accessor(string Where, int Count, int Component, bool Normalized, int Rows, int Columns, int? View, long Offset, Sparse? Changes)
    {
        public int Width => Rows * Columns;
        private int Size => ComponentSize(Component);
        // Each column of a matrix begins at a multiple of four bytes.
        public int ColumnStride => Columns == 1 ? Rows * Size : (Rows * Size + 3) & ~3;
        public int ElementSize => ColumnStride * Columns;
    }

    private sealed record Sparse(int Count, int IndexView, long IndexOffset, int IndexComponent, int ValueView, long ValueOffset);

    private static int ComponentSize(int component) => component switch { Int8 or UInt8 => 1, Int16 or UInt16 => 2, _ => 4 };

    public int AccessorCount => _accessors.Length;

    /// <summary>How many items an accessor has. Ask before reading: many accessors may show the same bytes.</summary>
    public int Count(int accessor) => At(accessor).Count;

    /// <summary>How many numbers an item has: 3 for a VEC3, 16 for a MAT4.</summary>
    public int Width(int accessor) => At(accessor).Width;

    /// <summary>The numbers of an accessor, item after item, matrices by columns. Normalized whole numbers become 0 to 1 or -1 to 1.</summary>
    public float[] Floats(int accessor, int width)
    {
        var from = Checked(accessor, width);
        if (from is { Normalized: true, Component: UInt32 or Float32 }) throw GltfJson.Fault(from.Where, "this type of number cannot be normalized.");
        var values = new float[from.Count * width];
        Fill(from, values, (bytes, at) =>
        {
            var value = from.Component switch
            {
                Int8 => (sbyte)bytes[at],
                UInt8 => bytes[at],
                Int16 => BinaryPrimitives.ReadInt16LittleEndian(bytes[at..]),
                UInt16 => BinaryPrimitives.ReadUInt16LittleEndian(bytes[at..]),
                UInt32 => BinaryPrimitives.ReadUInt32LittleEndian(bytes[at..]),
                _ => BinaryPrimitives.ReadSingleLittleEndian(bytes[at..])
            };
            if (!float.IsFinite(value)) throw GltfJson.Fault(from.Where, "it holds a value that is no number.");
            return !from.Normalized ? value : from.Component switch
            {
                Int8 => Math.Max(value / 127, -1), UInt8 => value / 255, Int16 => Math.Max(value / 32767, -1), _ => value / 65535
            };
        });
        return values;
    }

    /// <summary>The whole numbers of an accessor: indices, or the joints of a skin with a width of 4.</summary>
    public int[] Indices(int accessor, int width = 1)
    {
        var from = Checked(accessor, width);
        if (from.Component is not (UInt8 or UInt16 or UInt32) || from.Normalized) throw GltfJson.Fault(from.Where, "indices are whole numbers from 0 on.");
        var values = new int[from.Count * width];
        Fill(from, values, (bytes, at) => IndexAt(bytes[at..], from.Component, from.Where));
        return values;
    }

    private static int IndexAt(ReadOnlySpan<byte> bytes, int component, string where)
    {
        var value = component switch
        {
            UInt8 => bytes[0], UInt16 => BinaryPrimitives.ReadUInt16LittleEndian(bytes), _ => BinaryPrimitives.ReadUInt32LittleEndian(bytes)
        };
        return value <= int.MaxValue ? (int)value : throw GltfJson.Fault(where, $"index {value} is too big.");
    }

    private Accessor At(int accessor) => (uint)accessor < (uint)_accessors.Length ? _accessors[accessor] : throw GltfJson.Fault("accessors", $"there is no number {accessor}, only {_accessors.Length}.");

    private Accessor Checked(int accessor, int width)
    {
        var from = At(accessor);
        if (from.View is null && (long)from.Count * from.Width > MaxEmptyValues) throw GltfJson.Fault(from.Where, $"it has {from.Count} items and no data for them.");
        return from.Width == width ? from : throw GltfJson.Fault(from.Where, $"an item needs {width} numbers and has {from.Width}.");
    }

    private delegate T Reader<T>(ReadOnlySpan<byte> bytes, int at);

    // Without a view the numbers are zero; then the sparse items take the place of single ones.
    private void Fill<T>(Accessor from, T[] values, Reader<T> read)
    {
        if (from.View is { } view)
        {
            var bytes = ViewBytes(view)[(int)from.Offset..];
            var stride = _views[view].Stride is > 0 and var given ? given : from.ElementSize;
            for (var item = 0; item < from.Count; item++) Item(bytes, item * stride, item);
        }
        if (from.Changes is not { } changes) return;
        var indices = ViewBytes(changes.IndexView)[(int)changes.IndexOffset..];
        var items = ViewBytes(changes.ValueView)[(int)changes.ValueOffset..];
        var before = -1;
        for (var change = 0; change < changes.Count; change++)
        {
            var item = IndexAt(indices[(change * ComponentSize(changes.IndexComponent))..], changes.IndexComponent, from.Where + ".sparse");
            if (item <= before || item >= from.Count) throw GltfJson.Fault(from.Where + ".sparse", "its indices do not rise, or one is too big.");
            Item(items, change * from.ElementSize, before = item);
        }

        void Item(ReadOnlySpan<byte> bytes, int at, int item)
        {
            for (var column = 0; column < from.Columns; column++)
                for (var row = 0; row < from.Rows; row++)
                    values[item * from.Width + column * from.Rows + row] = read(bytes, at + column * from.ColumnStride + row * ComponentSize(from.Component));
        }
    }

    private Accessor ReadAccessor((JsonElement Value, string Where) item)
    {
        var (value, where) = item;
        var type = GltfJson.Text(value, "type", where);
        var (rows, columns) = type switch
        {
            "SCALAR" => (1, 1), "VEC2" => (2, 1), "VEC3" => (3, 1), "VEC4" => (4, 1), "MAT2" => (2, 2), "MAT3" => (3, 3), "MAT4" => (4, 4),
            _ => throw GltfJson.Fault(where, $"type '{GltfJson.Short(type ?? "")}' is not known.")
        };
        var normalized = value.TryGetProperty("normalized", out var flag) && flag.ValueKind switch
        {
            JsonValueKind.True => true, JsonValueKind.False => false, _ => throw GltfJson.Fault(where, "'normalized' is not true or false.")
        };
        var made = new Accessor(where, GltfJson.Int(value, "count", where), Component(value, where), normalized, rows, columns,
            GltfJson.OptionalIndex(value, "bufferView", where, _views.Length), GltfJson.Int(value, "byteOffset", where, 0), null);
        if ((long)made.Count * made.Width > MaxValues) throw GltfJson.Fault(where, $"{made.Count} items are too many.");
        if (made.View is { } view)
        {
            var stride = _views[view].Stride;
            if (stride > 0 && stride < made.ElementSize) throw GltfJson.Fault(where, "its items lie on top of each other.");
            Fits(view, made.Offset, made.Count, stride > 0 ? stride : made.ElementSize, made.ElementSize, where);
        }
        if (GltfJson.Object(value, "sparse", where) is not { } sparse) return made;
        var place = where + ".sparse";
        var indices = GltfJson.Object(sparse, "indices", place) ?? throw GltfJson.Fault(place, "'indices' is missing.");
        var values = GltfJson.Object(sparse, "values", place) ?? throw GltfJson.Fault(place, "'values' is missing.");
        var changes = new Sparse(GltfJson.Int(sparse, "count", place),
            GltfJson.Index(indices, "bufferView", place + ".indices", _views.Length), GltfJson.Int(indices, "byteOffset", place + ".indices", 0), Component(indices, place + ".indices"),
            GltfJson.Index(values, "bufferView", place + ".values", _views.Length), GltfJson.Int(values, "byteOffset", place + ".values", 0));
        if (changes.Count > made.Count) throw GltfJson.Fault(place, "it changes more items than there are.");
        if (changes.IndexComponent is not (UInt8 or UInt16 or UInt32)) throw GltfJson.Fault(place, "indices are whole numbers from 0 on.");
        var size = ComponentSize(changes.IndexComponent);
        Fits(changes.IndexView, changes.IndexOffset, changes.Count, size, size, place);
        Fits(changes.ValueView, changes.ValueOffset, changes.Count, made.ElementSize, made.ElementSize, place);
        return made with { Changes = changes };
    }

    private static int Component(JsonElement value, string where) => GltfJson.Int(value, "componentType", where) is var type && type is Int8 or UInt8 or Int16 or UInt16 or UInt32 or Float32
        ? type : throw GltfJson.Fault(where, $"component type {type} is not known.");

    private void Fits(int view, long offset, int count, long stride, long size, string where)
    {
        // Compressed data in a view would be read as numbers.
        if (_views[view].Packed is { } packed && _bufferSources[_views[view].Buffer].Uri is null && _views[view].Buffer != 0) throw Packed(packed);
        if (offset > _views[view].Length || count > 0 && offset + stride * (count - 1L) + size > _views[view].Length)
            throw GltfJson.Fault(where, $"it ends behind the end of buffer view {view}.");
    }
}
