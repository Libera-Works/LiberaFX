using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Converter.Gpu;

/// <summary>One operator of a packet: the number its instructions carry and its full name.</summary>
public sealed record GpuPacketOperator([property: JsonPropertyName("op")] uint Op, [property: JsonPropertyName("name")] string Name);
/// <summary>A pack a packet uses and the hash (8 hex digits) of the instruction table it was compiled against.</summary>
public sealed record GpuPacketPack([property: JsonPropertyName("id")] string Id, [property: JsonPropertyName("table")] string Table);

/// <summary>
/// #294 (docs/design/shared-contracts.md 8.6): graphs and packages store a GPU operator by its full name
/// (<c>libera.nodes.gpu/Add</c>), never by number. A packet's numbers are keys into the operator list beside it, and its
/// header carries the hash of the instruction tables it was compiled against.
/// </summary>
public static class GpuOperatorNames
{
    private const string Prefix = GpuBuiltInPack.Id + "/";
    /// <summary>Converts projects saved with bare names.</summary>
    public const string ConvertCommand = "python Tools/Convert-GpuOperatorNames.py <project or folder>";

    /// <summary>Built when the first name is read: a class of its own, so that the packet hash does not build the descriptors.</summary>
    private static class Names
    {
        public static readonly Dictionary<string, GpuOp> Operators =
            GpuOperationRegistry.Operations.Values.ToDictionary(operation => operation.FullName, operation => operation.Op, StringComparer.Ordinal);
    }

    public static string FullName(GpuOp op) => GpuOperationRegistry.Operations.TryGetValue(op, out var operation) ? operation.FullName
        : throw new InvalidDataException($"GPU operator number {(int)op} has no name.");
    public static string FullName(GpuInstructionOpcode op) =>
        (uint)op < GpuBuiltInPack.InstructionNames.Length && GpuBuiltInPack.InstructionNames[(int)op] is { Length: > 0 } name ? name
        : throw new InvalidDataException($"GPU instruction number {(uint)op} has no name.");

    /// <summary>The operator of a stored full name; otherwise <paramref name="problem"/> says what is wrong with it.</summary>
    public static bool TryParse(string? name, out GpuOp op, out string problem)
    {
        problem = "";
        if (name is not null && Names.Operators.TryGetValue(name, out op)) return true;
        op = default;
        var slash = name?.IndexOf('/') ?? -1;
        problem = slash >= 0
            ? name!.StartsWith(Prefix, StringComparison.Ordinal)
                ? $"'{name}' is not an operator of pack '{GpuBuiltInPack.Id}'."
                : $"'{name}' needs node pack '{name[..slash]}', which is not installed."
            : name is not null && Names.Operators.ContainsKey(Prefix + name)
                ? $"'{name}' has no pack name; this version stores '{Prefix}{name}'. Convert the file: {ConvertCommand}"
                : $"'{name}' is not a GPU operator (expected '<pack>/<operator>').";
        return false;
    }

    /// <summary>The first GPU node of a program's JSON whose operator cannot be read, as a message; null when there is none.</summary>
    public static string? Problem(JsonElement program)
    {
        if (program.ValueKind != JsonValueKind.Object || !program.TryGetProperty("kernels", out var kernels) ||
            kernels.ValueKind != JsonValueKind.Array) return null;
        foreach (var kernel in kernels.EnumerateArray())
        {
            if (kernel.ValueKind != JsonValueKind.Object || !kernel.TryGetProperty("nodes", out var nodes) ||
                nodes.ValueKind != JsonValueKind.Array) continue;
            foreach (var node in nodes.EnumerateArray())
            {
                if (node.ValueKind != JsonValueKind.Object || !node.TryGetProperty("op", out var op) ||
                    op.ValueKind != JsonValueKind.String || TryParse(op.GetString(), out _, out var problem)) continue;
                return $"GPU node '{Text(node)}' in kernel '{Text(kernel)}': operator {problem}";
            }
        }
        return null;
        static string Text(JsonElement item) =>
            item.TryGetProperty("id", out var id) && id.ValueKind == JsonValueKind.String ? id.GetString()! : "?";
    }

    /// <summary>The header hash of a packet that uses these packs: FNV-1a over "id=table" lines in ordinal order.</summary>
    public static uint PacketHash(IEnumerable<GpuPacketPack> packs)
    {
        var hash = 2166136261u;
        foreach (var pack in packs.OrderBy(pack => pack.Id, StringComparer.Ordinal))
            foreach (var value in Encoding.UTF8.GetBytes($"{pack.Id}={pack.Table}\n"))
                hash = unchecked((hash ^ value) * 16777619u);
        return hash;
    }

    /// <summary>The packs of a packet. Only the built-in pack exists until project packs (#293).</summary>
    public static IReadOnlyList<GpuPacketPack> Packs { get; } = [new(GpuBuiltInPack.Id, GpuBuiltInPack.TableHash.ToString("x8"))];
    public static uint BuiltInPacketHash { get; } = PacketHash(Packs);

    /// <summary>The operators a serialized packet uses, by number.</summary>
    public static IReadOnlyList<GpuPacketOperator> Used(string packetBase64)
    {
        var packet = Convert.FromBase64String(packetBase64);
        var count = BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(12, 4));
        var used = new SortedSet<uint>();
        for (var i = 0; i < count; i++)
            used.Add(BinaryPrimitives.ReadUInt32LittleEndian(
                packet.AsSpan(CompiledRegisterKernel.HeaderBytes + i * CompiledRegisterKernel.InstructionStride, 4)) & 0xffff);
        return used.Select(op => new GpuPacketOperator(op, FullName((GpuInstructionOpcode)op))).ToArray();
    }
}

/// <summary>Reads and writes <see cref="GpuNode.Op"/> as a full operator name.</summary>
public sealed class GpuOpJsonConverter : JsonConverter<GpuOp>
{
    public override GpuOp Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        if (reader.TokenType != JsonTokenType.String) throw new JsonException("A GPU operator is stored by its full name.");
        return GpuOperatorNames.TryParse(reader.GetString(), out var op, out var problem) ? op
            : throw new JsonException("GPU operator " + problem);
    }
    public override void Write(Utf8JsonWriter writer, GpuOp value, JsonSerializerOptions options) =>
        writer.WriteStringValue(GpuOperatorNames.FullName(value));
}
