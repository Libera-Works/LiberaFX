using System.Buffers.Binary;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Converter.Gpu;

public enum PackageFieldType { U32, I32, F32, F64, Bool, Enum, Id, Name, Bytes, DataF32, DataF64, Rows, Row }

public sealed record PackageField(string Key, PackageFieldType Type, int Offset)
{
    public bool Optional { get; init; }
    /// <summary>The JSON value that a missing key stands for; null: the key must be there.</summary>
    public string? Absent { get; init; }
    public int Lanes { get; init; } = 1;
    /// <summary>The key of the number of values that the JSON list has; the others are zero.</summary>
    public string? Length { get; init; }
    public string[] Choices { get; init; } = [];
    /// <summary>A name: the most bytes. Rows: the table.</summary>
    public int Limit { get; init; }
    public int Max { get; init; } = int.MaxValue;
}

public sealed record PackageRecord(string Name, int Size, PackageField[] Fields)
{
    /// <summary>Keys that always have this value. They are checked and not written.</summary>
    public (string Key, string Json)[] Constants { get; init; } = [];
    /// <summary>Keys that no runtime reads.</summary>
    public string[] Unread { get; init; } = [];
    /// <summary>The record is this field alone in the JSON, and no object.</summary>
    public string? Value { get; init; }
    /// <summary>The list is an object in the JSON, and this field its key.</summary>
    public string? Key { get; init; }
    /// <summary>The fields stand in an object below this key, and "nodeId" beside it too.</summary>
    public string? Inside { get; init; }
    /// <summary>The data can stand in the package's library: the record then has its id.</summary>
    public bool Library { get; init; }
}

public sealed record PackageBlockInfo(string Magic, int Version, PackageRecord[] Records);

/// <summary>
/// The binary blocks of a package (#589, docs/design/effect-ir.md 4.3), by the tables that Tools/Write-PackageBlocks.py writes from
/// Editor/Assets/Package/Blocks.json. The compiler works on JSON; <see cref="Write"/> makes a block of it, and refuses every key that the
/// tables do not know, so nothing is lost without a word. Core checks a block with LbPackageBlock.cpp.
/// </summary>
public static class PackageBlock
{
    public const int HeaderBytes = 32;
    private const int EntryBytes = 16;
    private const int Alignment = 16;
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    /// <summary>Puts data into the library and gives its id.</summary>
    public delegate byte[] Store(byte[] data);
    /// <summary>The data of a library entry.</summary>
    public delegate byte[] Load(byte[] id);

    public static byte[] Write(PackageBlockInfo info, ReadOnlySpan<byte> json, Store? store = null)
    {
        JsonDocument document;
        try { document = JsonDocument.Parse(json.ToArray(), new() { MaxDepth = 256 }); }
        catch (Exception error) when (error is JsonException or DecoderFallbackException) { throw new InvalidDataException($"The {info.Magic} block needs valid JSON: {error.Message}", error); }
        using (document) return new Writer(info, store).Write(document.RootElement);
    }

    /// <summary>One GPU program on its own: a .lfxgpu bundle. delivery: the object that a package's program has below "delivery".</summary>
    public static byte[] WriteProgram(ReadOnlySpan<byte> delivery)
    {
        var json = $$"""{"version":1,"containers":[],"programs":[{"delivery":{{StrictUtf8.GetString(delivery)}}}]}""";
        return Write(PackageBlocks.GpuBlock, Encoding.UTF8.GetBytes(json));
    }

    /// <summary>The JSON that the block was made of, without the keys that no runtime reads.</summary>
    public static byte[] Read(PackageBlockInfo info, byte[] block, Load? load = null, bool indented = false)
    {
        try { return new Reader(info, block, load).Read(indented); }
        catch (Exception error) when (error is ArgumentException or OverflowException or IndexOutOfRangeException or DecoderFallbackException)
        {
            throw new InvalidDataException($"The {info.Magic} block is damaged: {error.Message}", error);
        }
    }

    private static int Align(int offset) => checked(offset + Alignment - 1) / Alignment * Alignment;

    private static int LaneBytes(PackageFieldType type) => type switch
    {
        PackageFieldType.Id => 16,
        PackageFieldType.F64 or PackageFieldType.Bytes or PackageFieldType.DataF32 or PackageFieldType.DataF64 or PackageFieldType.Rows or PackageFieldType.Row => 8,
        _ => 4
    };

    private sealed class Writer(PackageBlockInfo info, Store? store)
    {
        // One record to write. Key: its key in an object that stands for a list.
        private sealed record Item(JsonElement Value, string? Key, string Path);

        private readonly List<Item>[] _items = [.. info.Records.Select(_ => new List<Item>())];
        private readonly Dictionary<string, int> _names = new(StringComparer.Ordinal) { [""] = 0 };
        private readonly List<(int Table, int Offset, byte[] Data)> _data = [];

        public byte[] Write(JsonElement root)
        {
            var names = new MemoryStream();
            names.WriteByte(0);
            _items[0].Add(new(root, null, info.Magic));
            // A record names records behind it only, so a table is complete when its turn comes.
            var tables = new byte[info.Records.Length][];
            for (var table = 0; table < tables.Length; table++)
            {
                tables[table] = new byte[checked(_items[table].Count * info.Records[table].Size)];
                for (var row = 0; row < _items[table].Count; row++) WriteRecord(table, row * info.Records[table].Size, tables[table], _items[table][row], names);
            }
            var present = Enumerable.Range(0, tables.Length).Where(table => tables[table].Length != 0).ToArray();
            var places = new int[tables.Length];
            var end = HeaderBytes + present.Length * EntryBytes;
            foreach (var table in present)
            {
                places[table] = Align(end);
                end = checked(places[table] + tables[table].Length);
            }
            var nameOffset = end;
            end = checked(end + (int)names.Length);
            foreach (var (table, offset, data) in _data)
            {
                end = Align(end);
                BinaryPrimitives.WriteInt32LittleEndian(tables[table].AsSpan(offset), end);
                end = checked(end + data.Length);
            }

            var block = new byte[end];
            Encoding.ASCII.GetBytes(info.Magic, block);
            WriteInts(block, 4, info.Version, block.Length, present.Length, nameOffset, (int)names.Length);
            for (var index = 0; index < present.Length; index++)
            {
                var table = present[index];
                WriteInts(block, HeaderBytes + index * EntryBytes, table, info.Records[table].Size, _items[table].Count, places[table]);
                tables[table].CopyTo(block, places[table]);
            }
            names.ToArray().CopyTo(block, nameOffset);
            foreach (var (table, offset, data) in _data) data.CopyTo(block, BinaryPrimitives.ReadInt32LittleEndian(tables[table].AsSpan(offset)));
            return block;
        }

        private static void WriteInts(byte[] target, int offset, params int[] values)
        {
            foreach (var value in values)
            {
                BinaryPrimitives.WriteInt32LittleEndian(target.AsSpan(offset), value);
                offset += 4;
            }
        }

        private static InvalidDataException Wrong(string path, string what) => new($"{path} {what}, so it cannot be written into the package.");

        private void WriteRecord(int table, int at, byte[] target, Item item, MemoryStream names)
        {
            var record = info.Records[table];
            var (value, path) = (item.Value, item.Path);
            var known = new HashSet<string>(StringComparer.Ordinal);
            if (record.Inside is { } inside)
            {
                RequireObject(value, path);
                foreach (var property in value.EnumerateObject())
                    if (property.Name != inside && property.Name != "nodeId" && !record.Unread.Contains(property.Name))
                        throw Wrong($"{path}.{property.Name}", "is no known key");
                var outer = Get(value, "nodeId");
                value = Get(value, inside) ?? throw Wrong($"{path}.{inside}", "is missing");
                RequireObject(value, path);
                if (outer is { } id && id.GetString() != Get(value, "nodeId")?.GetString()) throw Wrong($"{path}.nodeId", "is not the one of its program");
            }
            var alone = record.Value is not null;
            if (!alone)
            {
                RequireObject(value, path);
                foreach (var (key, json) in record.Constants)
                {
                    known.Add(key);
                    using var expected = JsonDocument.Parse(json);
                    var found = Get(value, key);
                    if (found is null ? expected.RootElement.ValueKind != JsonValueKind.Null : !JsonElement.DeepEquals(found.Value, expected.RootElement))
                        throw Wrong($"{path}.{key}", $"must be {json}");
                }
                known.UnionWith(record.Unread);
            }
            foreach (var field in record.Fields)
            {
                known.Add(field.Key);
                var fieldPath = $"{path}.{field.Key}";
                JsonElement? found = field.Key == record.Value ? value
                    : field.Key == record.Key ? JsonSerializer.SerializeToElement(item.Key)
                    : alone ? throw new InvalidOperationException(record.Name)
                    : Get(value, field.Key);
                if (found?.ValueKind == JsonValueKind.Null) found = null;
                if (found is null && field.Absent is { } absent)
                {
                    using var instead = JsonDocument.Parse(absent);
                    found = instead.RootElement.Clone();
                }
                if (record.Library && field.Type is PackageFieldType.DataF64 && store is not null)
                {
                    // The data goes to the library, and its id into the record.
                    var id = Array.Find(record.Fields, other => other.Type == PackageFieldType.Id)!;
                    store(Numbers(Required(found, fieldPath), field.Type, fieldPath)).CopyTo(target, at + id.Offset);
                    continue;
                }
                if (record.Library && field.Type == PackageFieldType.Id) { known.Remove(field.Key); continue; }
                WriteField(record, table, field, at + field.Offset, target, found, value, fieldPath, names);
            }
            if (!alone)
                foreach (var property in value.EnumerateObject())
                    if (!known.Contains(property.Name) && property.Value.ValueKind != JsonValueKind.Null)
                        throw Wrong($"{path}.{property.Name}", "is no known key");
        }

        private void WriteField(PackageRecord record, int table, PackageField field, int at, byte[] target, JsonElement? found, JsonElement owner, string path, MemoryStream names)
        {
            var place = target.AsSpan(at);
            if (found is null)
            {
                if (!field.Optional) throw Wrong(path, "is missing");
                if (field.Type is PackageFieldType.Rows or PackageFieldType.Row) BinaryPrimitives.WriteInt32LittleEndian(place, _items[field.Limit].Count);
                return;
            }
            var value = found.Value;
            switch (field.Type)
            {
                case PackageFieldType.Rows:
                case PackageFieldType.Row:
                    var rows = _items[field.Limit];
                    BinaryPrimitives.WriteInt32LittleEndian(place, rows.Count);
                    var before = rows.Count;
                    if (field.Type == PackageFieldType.Row) rows.Add(new(value, null, path));
                    else if (info.Records[field.Limit].Key is not null)
                    {
                        RequireObject(value, path);
                        rows.AddRange(value.EnumerateObject().Select(property => new Item(property.Value, property.Name, $"{path}.{property.Name}")));
                    }
                    else
                    {
                        if (value.ValueKind != JsonValueKind.Array) throw Wrong(path, "is no list");
                        rows.AddRange(value.EnumerateArray().Select((element, index) => new Item(element, null, $"{path}[{index}]")));
                    }
                    if (rows.Count - before > field.Max) throw Wrong(path, $"has {rows.Count - before} entries, and {field.Max} is the most");
                    BinaryPrimitives.WriteInt32LittleEndian(place[4..], rows.Count - before);
                    return;
                case PackageFieldType.Bytes:
                    if (value.ValueKind != JsonValueKind.String || !value.TryGetBytesFromBase64(out var bytes)) throw Wrong(path, "is no Base64");
                    WriteData(table, at, place, bytes);
                    return;
                case PackageFieldType.DataF32:
                case PackageFieldType.DataF64:
                    WriteData(table, at, place, Numbers(value, field.Type, path));
                    return;
            }
            if (field.Lanes == 1) { WriteScalar(field, place, value, path, names); return; }
            var count = field.Length is { } length ? Whole(Required(Get(owner, length), path), 0, field.Lanes, path) : field.Lanes;
            if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != count) throw Wrong(path, $"needs {count} values");
            var lane = 0;
            foreach (var element in value.EnumerateArray()) WriteScalar(field, place[(LaneBytes(field.Type) * lane++)..], element, path, names);
        }

        private void WriteData(int table, int at, Span<byte> place, byte[] data)
        {
            if (data.Length == 0) return;
            BinaryPrimitives.WriteInt32LittleEndian(place[4..], data.Length);
            _data.Add((table, at, data));
        }

        private static byte[] Numbers(JsonElement value, PackageFieldType type, string path)
        {
            if (value.ValueKind != JsonValueKind.Array) throw Wrong(path, "is no list of numbers");
            var numbers = value.EnumerateArray().Select(element => Number(element, path)).ToArray();
            var lane = type == PackageFieldType.DataF64 ? 8 : 4;
            var data = new byte[numbers.Length * lane];
            for (var index = 0; index < numbers.Length; index++)
                if (lane == 8) BinaryPrimitives.WriteDoubleLittleEndian(data.AsSpan(index * 8), numbers[index]);
                else BinaryPrimitives.WriteSingleLittleEndian(data.AsSpan(index * 4), Single(numbers[index], path));
            return data;
        }

        private void WriteScalar(PackageField field, Span<byte> place, JsonElement value, string path, MemoryStream names)
        {
            switch (field.Type)
            {
                case PackageFieldType.U32: BinaryPrimitives.WriteUInt32LittleEndian(place, (uint)Whole(value, 0, uint.MaxValue, path)); break;
                case PackageFieldType.I32: BinaryPrimitives.WriteInt32LittleEndian(place, (int)Whole(value, int.MinValue, int.MaxValue, path)); break;
                case PackageFieldType.F32: BinaryPrimitives.WriteSingleLittleEndian(place, Single(Number(value, path), path)); break;
                case PackageFieldType.F64: BinaryPrimitives.WriteDoubleLittleEndian(place, Number(value, path)); break;
                case PackageFieldType.Bool:
                    if (value.ValueKind is not (JsonValueKind.True or JsonValueKind.False)) throw Wrong(path, "is neither true nor false");
                    place[0] = value.GetBoolean() ? (byte)1 : (byte)0;
                    break;
                case PackageFieldType.Enum:
                    var choice = value.ValueKind == JsonValueKind.String ? Array.IndexOf(field.Choices, value.GetString()) : -1;
                    if (choice < 0) throw Wrong(path, $"is {value.GetRawText()}, and not one of {string.Join(", ", field.Choices)}");
                    BinaryPrimitives.WriteInt32LittleEndian(place, choice);
                    break;
                case PackageFieldType.Id:
                    if (value.ValueKind != JsonValueKind.String || !Guid.TryParseExact(value.GetString(), "D", out var id) || id == Guid.Empty) throw Wrong(path, "is no id");
                    id.TryWriteBytes(place, bigEndian: true, out _);
                    break;
                case PackageFieldType.Name:
                    if (value.ValueKind != JsonValueKind.String) throw Wrong(path, "is no text");
                    var text = value.GetString()!;
                    if (!_names.TryGetValue(text, out var offset))
                    {
                        byte[] bytes;
                        try { bytes = StrictUtf8.GetBytes(text); }
                        catch (EncoderFallbackException) { throw Wrong(path, "has half a character"); }
                        if (Array.IndexOf(bytes, (byte)0) >= 0) throw Wrong(path, "has a character that a text cannot have (0)");
                        offset = checked((int)names.Length);
                        names.Write(bytes);
                        names.WriteByte(0);
                        _names[text] = offset;
                    }
                    if (StrictUtf8.GetByteCount(text) > field.Limit) throw Wrong(path, $"is longer than {field.Limit} bytes");
                    BinaryPrimitives.WriteInt32LittleEndian(place, offset);
                    break;
                default: throw new InvalidOperationException(field.Key);
            }
        }

        private static JsonElement? Get(JsonElement value, string key) => value.TryGetProperty(key, out var found) && found.ValueKind != JsonValueKind.Null ? found : null;
        private static JsonElement Required(JsonElement? value, string path) => value ?? throw Wrong(path, "is missing");
        private static void RequireObject(JsonElement value, string path) { if (value.ValueKind != JsonValueKind.Object) throw Wrong(path, "is no object"); }

        private static double Number(JsonElement value, string path) =>
            value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out var number) && double.IsFinite(number) ? number : throw Wrong(path, "is no finite number");

        private static float Single(double value, string path) => float.IsFinite((float)value) ? (float)value : throw Wrong(path, "is too large");

        private static long Whole(JsonElement value, long low, long high, string path)
        {
            var number = Number(value, path);
            return number >= low && number <= high && Math.Floor(number) == number ? (long)number : throw Wrong(path, $"must be a whole number of {low} to {high}");
        }
    }

    private sealed class Reader(PackageBlockInfo info, byte[] block, Load? load)
    {
        private readonly (int Offset, int Count)[] _tables = new (int, int)[info.Records.Length];
        private int _names;

        public byte[] Read(bool indented)
        {
            if (block.Length < 4 || !block.AsSpan(0, 4).SequenceEqual(Encoding.ASCII.GetBytes(info.Magic)))
                throw new InvalidDataException(block.Length != 0 && block[0] is (byte)'{' or (byte)'['
                    ? "The package was made by an older tool: export the effect again." : $"There is no {info.Magic} block.");
            if (Int(4) != info.Version) throw new InvalidDataException($"The {info.Magic} block has version {Int(4)}, and this tool reads version {info.Version}: export the effect again.");
            if (Int(8) != block.Length) throw Damaged("its size is wrong");
            var count = Int(12);
            _names = Int(16);
            if (count < 1 || count > info.Records.Length || _names < 0 || Int(20) < 1 || Int(20) > block.Length - _names || Int(24) != 0 || Int(28) != 0) throw Damaged("its header is wrong");
            for (var index = 0; index < count; index++)
            {
                var at = HeaderBytes + index * EntryBytes;
                var (table, rows, offset) = (Int(at), Int(at + 8), Int(at + 12));
                if (table < 0 || table >= _tables.Length || Int(at + 4) != info.Records[table].Size || rows < 1 || offset < 0 || offset > block.Length ||
                    rows > (block.Length - offset) / info.Records[table].Size)
                    throw Damaged($"table {index} is wrong");
                _tables[table] = (offset, rows);
            }
            if (_tables[0].Count != 1) throw Damaged("its first table does not have one record");
            var stream = new MemoryStream();
            using (var writer = new Utf8JsonWriter(stream, new() { Indented = indented })) WriteRecord(writer, 0, 0);
            return stream.ToArray();
        }

        private InvalidDataException Damaged(string what) => new($"The {info.Magic} block is damaged: {what}.");
        private int Int(int at) => BinaryPrimitives.ReadInt32LittleEndian(block.AsSpan(at));

        private void WriteRecord(Utf8JsonWriter writer, int table, int row)
        {
            var record = info.Records[table];
            var at = _tables[table].Offset + row * record.Size;
            if (record.Value is { } value)
            {
                var field = Array.Find(record.Fields, field => field.Key == value)!;
                if (IsAbsent(record, field, at)) writer.WriteNullValue();
                else WriteField(writer, record, field, at);
                return;
            }
            writer.WriteStartObject();
            if (record.Inside is { } inside)
            {
                var id = Array.Find(record.Fields, field => field.Key == "nodeId")!;
                if (!IsAbsent(record, id, at))
                {
                    writer.WritePropertyName(id.Key);
                    WriteField(writer, record, id, at);
                }
                writer.WriteStartObject(inside);
            }
            foreach (var (key, json) in record.Constants)
            {
                writer.WritePropertyName(key);
                writer.WriteRawValue(json);
            }
            foreach (var field in record.Fields)
            {
                if (field.Key == record.Key || record.Library && field.Type == PackageFieldType.Id || IsAbsent(record, field, at)) continue;
                writer.WritePropertyName(field.Key);
                WriteField(writer, record, field, at);
            }
            if (record.Inside is not null) writer.WriteEndObject();
            writer.WriteEndObject();
        }

        // Whether the field stands for a key that was missing.
        private bool IsAbsent(PackageRecord record, PackageField field, int at)
        {
            var place = at + field.Offset;
            if (field.Optional) return field.Type == PackageFieldType.Id ? block.AsSpan(place, 16 * field.Lanes).IndexOfAnyExcept((byte)0) < 0 : Int(place + 4) == 0;
            if (field.Absent is not { } absent) return false;
            using var expected = JsonDocument.Parse(absent);
            var value = expected.RootElement;
            if (field.Type is PackageFieldType.Bytes or PackageFieldType.DataF32 or PackageFieldType.DataF64) return Int(place + 4) == 0;
            return field.Lanes == 1 ? IsValue(field, place, value)
                : value.EnumerateArray().Select((lane, index) => IsValue(field, place + index * LaneBytes(field.Type), lane)).All(same => same);
        }

        private bool IsValue(PackageField field, int place, JsonElement value) => field.Type switch
        {
            PackageFieldType.F32 => BitConverter.Int32BitsToSingle(Int(place)) == (float)value.GetDouble(),
            PackageFieldType.F64 => BinaryPrimitives.ReadDoubleLittleEndian(block.AsSpan(place)) == value.GetDouble(),
            PackageFieldType.Bool => Int(place) != 0 == value.GetBoolean(),
            PackageFieldType.Enum => field.Choices[Int(place)] == value.GetString(),
            PackageFieldType.Name => Text(Int(place)) == value.GetString(),
            _ => Int(place) == value.GetInt64()
        };

        private string Text(int offset)
        {
            var bytes = block.AsSpan(_names, Int(20))[offset..];
            return StrictUtf8.GetString(bytes[..bytes.IndexOf((byte)0)]);
        }

        private void WriteField(Utf8JsonWriter writer, PackageRecord record, PackageField field, int at)
        {
            var place = at + field.Offset;
            switch (field.Type)
            {
                case PackageFieldType.Row:
                case PackageFieldType.Rows:
                    var (first, count, target) = (Int(place), Int(place + 4), field.Limit);
                    if (first < 0 || count < 0 || count > _tables[target].Count - first) throw Damaged($"{record.Name}.{field.Key} names rows that are not there");
                    if (field.Type == PackageFieldType.Row) { WriteRecord(writer, target, first); return; }
                    var key = Array.Find(info.Records[target].Fields, other => other.Key == info.Records[target].Key);
                    if (key is null) writer.WriteStartArray(); else writer.WriteStartObject();
                    for (var row = first; row < first + count; row++)
                    {
                        if (key is not null) writer.WritePropertyName(Text(Int(_tables[target].Offset + row * info.Records[target].Size + key.Offset)));
                        WriteRecord(writer, target, row);
                    }
                    if (key is null) writer.WriteEndArray(); else writer.WriteEndObject();
                    return;
                case PackageFieldType.Bytes: writer.WriteBase64StringValue(block.AsSpan(Int(place), Int(place + 4))); return;
                case PackageFieldType.DataF32:
                case PackageFieldType.DataF64:
                    ReadOnlySpan<byte> data = block.AsSpan(Int(place), Int(place + 4));
                    if (record.Library && block.AsSpan(at + Array.Find(record.Fields, other => other.Type == PackageFieldType.Id)!.Offset, 16) is var id && id.IndexOfAnyExcept((byte)0) >= 0)
                        data = load is null ? throw Damaged($"{record.Name} names a library entry") : load(id.ToArray());
                    writer.WriteStartArray();
                    if (field.Type == PackageFieldType.DataF64) foreach (var number in MemoryMarshal.Cast<byte, double>(data)) writer.WriteNumberValue(number);
                    else foreach (var number in MemoryMarshal.Cast<byte, float>(data)) writer.WriteNumberValue(number);
                    writer.WriteEndArray();
                    return;
            }
            if (field.Lanes == 1) { WriteScalar(writer, field, place); return; }
            var lanes = field.Length is { } length ? Int(at + Array.Find(record.Fields, other => other.Key == length)!.Offset) : field.Lanes;
            if (lanes < 0 || lanes > field.Lanes) throw Damaged($"{record.Name}.{field.Key} has a wrong length");
            writer.WriteStartArray();
            for (var lane = 0; lane < lanes; lane++) WriteScalar(writer, field, place + lane * LaneBytes(field.Type));
            writer.WriteEndArray();
        }

        private void WriteScalar(Utf8JsonWriter writer, PackageField field, int place)
        {
            switch (field.Type)
            {
                case PackageFieldType.U32: writer.WriteNumberValue((uint)Int(place)); break;
                case PackageFieldType.I32: writer.WriteNumberValue(Int(place)); break;
                case PackageFieldType.F32: writer.WriteNumberValue(BitConverter.Int32BitsToSingle(Int(place))); break;
                case PackageFieldType.F64: writer.WriteNumberValue(BinaryPrimitives.ReadDoubleLittleEndian(block.AsSpan(place))); break;
                case PackageFieldType.Bool: writer.WriteBooleanValue(Int(place) != 0); break;
                case PackageFieldType.Enum: writer.WriteStringValue(field.Choices[Int(place)]); break;
                case PackageFieldType.Id: writer.WriteStringValue(new Guid(block.AsSpan(place, 16), bigEndian: true).ToString("D", CultureInfo.InvariantCulture)); break;
                case PackageFieldType.Name: writer.WriteStringValue(Text(Int(place))); break;
                default: throw new InvalidOperationException(field.Key);
            }
        }
    }
}
