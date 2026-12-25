using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Converter.Gpu;

/// <summary>One operator of a packet: the number its instructions carry and its full name.</summary>
public sealed record GpuPacketOperator([property: JsonPropertyName("op")] uint Op, [property: JsonPropertyName("name")] string Name);
/// <summary>
/// A pack a packet uses and the hash (8 hex digits) an engine compares: the built-in pack's instruction table, or how the packet's operators
/// of a project's pack are called (<see cref="NodePackShader.Table"/>). A project's pack also has its version and the hash of its shader
/// files (#326): they are told, never a reason to refuse.
/// </summary>
public sealed record GpuPacketPack([property: JsonPropertyName("id")] string Id, [property: JsonPropertyName("table")] string Table)
{
    [JsonPropertyName("version"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? Version { get; init; }
    [JsonPropertyName("source"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? Source { get; init; }
}

/// <summary>
/// #294 (docs/design/shared-contracts.md 8.6): graphs and packages store a GPU operator by its full name
/// (<c>libera.nodes.gpu/Add</c>), never by number. A packet's numbers are keys into the operator list beside it, and its
/// header carries the hash of the instruction tables it was compiled against.
/// </summary>
public static class GpuOperatorNames
{
    private const string Prefix = GpuBuiltInPack.Id + "/";
    private const string EmitterShapes = " It is gone: choose a shape of the Attribute Graph at the Spawn step (Emit from Shape). Inside a kernel, use the " +
        "standard module Sphere Location, Box Location or Torus Location (a circle with Minor Radius 0).";
    private const string FieldReads = " It is gone: read the Field, the fluid or the Flow Map by its name with the World Field node.";
    /// <summary>What to use in place of an operator that the built-in pack once had.</summary>
    private static readonly Dictionary<string, string> Removed = new(StringComparer.Ordinal)
    {
        [Prefix + "EmitterBox"] = EmitterShapes, [Prefix + "EmitterSphere"] = EmitterShapes, [Prefix + "EmitterCircle"] = EmitterShapes, // #192
        [Prefix + "SampleField"] = FieldReads, [Prefix + "FieldInside"] = FieldReads, [Prefix + "SampleFlowMap"] = FieldReads // #455
    };
    /// <summary>Converts projects saved with bare names.</summary>
    public const string ConvertCommand = "python Tools/Convert-GpuOperatorNames.py <project or folder>";

    /// <summary>Built when the first name is read: a class of its own, so that the packet hash does not build the descriptors.</summary>
    private static class Names
    {
        public static readonly Dictionary<string, GpuOp> Operators =
            GpuOperationRegistry.Operations.Values.ToDictionary(operation => operation.FullName, operation => operation.Op, StringComparer.Ordinal);
    }

    /// <summary>
    /// #320: the operators that are not built-in, in the order this process met them, installed or not. The number stands for the
    /// name in memory only, and is written as the name it was read with.
    /// </summary>
    private static class FromPacks
    {
        public const int First = 1024;
        private static readonly Lock Gate = new();
        private static readonly Dictionary<string, GpuOp> Numbers = new(StringComparer.Ordinal);
        private static volatile string[] _names = [];
        public static string? Name(GpuOp op) => (int)op - First is var index && index >= 0 && index < _names.Length ? _names[index] : null;
        public static bool Any => _names.Length > 0;
        public static GpuOp Number(string name)
        {
            lock (Gate)
            {
                if (Numbers.TryGetValue(name, out var known)) return known;
                _names = [.. _names, name];
                return Numbers[name] = (GpuOp)(First + _names.Length - 1);
            }
        }
    }

    /// <summary>Whether no installed pack has the operator. Its nodes open, stay and save; they cannot be converted.</summary>
    public static bool IsMissing(GpuOp op) => FromPacks.Name(op) is { } && ProjectNodePacks.Operator(op) is null;
    /// <summary>Whether the operator is one of a node pack, installed or not, and not a built-in one.</summary>
    public static bool IsFromPack(GpuOp op) => FromPacks.Name(op) is not null;
    /// <summary>Whether the built-in pack once had the operator.</summary>
    public static bool IsRemoved(GpuOp op) => FromPacks.Name(op) is { } name && Removed.ContainsKey(name);
    /// <summary>The number of an operator of a pack in this process.</summary>
    internal static GpuOp Number(string name) => FromPacks.Number(name);
    /// <summary>Whether this process has read any such operator: without one, nobody needs to look for them.</summary>
    public static bool AnyFromPacks => FromPacks.Any;
    /// <summary>What is wrong with an operator that <see cref="IsMissing"/>, for messages.</summary>
    public static string MissingProblem(GpuOp op)
    {
        TryParse(FullName(op), out _, out var problem);
        return problem;
    }

    /// <summary>The operator of a stored name. A full name that no installed pack has is read too (<see cref="IsMissing"/>);
    /// only a name without a pack is refused.</summary>
    public static bool TryRead(string? name, out GpuOp op, out string problem)
    {
        if (TryParse(name, out op, out problem)) return true;
        if (name is not { Length: <= 256 } || name.Split('/') is not [{ Length: > 0 }, { Length: > 0 }] || name.Any(c => char.IsControl(c) || char.IsWhiteSpace(c)))
            return false;
        op = FromPacks.Number(name);
        problem = "";
        return true;
    }

    public static string FullName(GpuOp op) => GpuOperationRegistry.Operations.TryGetValue(op, out var operation) ? operation.FullName
        : FromPacks.Name(op) ?? throw new InvalidDataException($"GPU operator number {(int)op} has no name.");
    public static string FullName(GpuInstructionOpcode op) =>
        (uint)op < GpuBuiltInPack.InstructionNames.Length && GpuBuiltInPack.InstructionNames[(int)op] is { Length: > 0 } name ? name
        : throw new InvalidDataException($"GPU instruction number {(uint)op} has no name.");

    /// <summary>The operator of a stored full name; otherwise <paramref name="problem"/> says what is wrong with it, also when its pack is not installed.</summary>
    public static bool TryParse(string? name, out GpuOp op, out string problem)
    {
        problem = "";
        if (name is not null && Names.Operators.TryGetValue(name, out op)) return true;
        if (name is not null && ProjectNodePacks.Operator(name) is { } own) { op = own.Operator.Descriptor.Op; return true; }
        op = default;
        var slash = name?.IndexOf('/') ?? -1;
        problem = slash >= 0
            ? name!.StartsWith(Prefix, StringComparison.Ordinal)
                ? $"'{name}' is not an operator of pack '{GpuBuiltInPack.Id}'.{Removed.GetValueOrDefault(name)}"
                : ProjectNodePacks.Problem(name)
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
                    op.ValueKind != JsonValueKind.String || TryRead(op.GetString(), out _, out var problem)) continue;
                return $"GPU node '{Text(node)}' in kernel '{Text(kernel)}': operator {problem}";
            }
        }
        return null;
        static string Text(JsonElement item) =>
            item.TryGetProperty("id", out var id) && id.ValueKind == JsonValueKind.String ? id.GetString()! : "?";
    }

    /// <summary>The header hash of a packet that uses these packs: FNV-1a over "id=table" lines in ordinal order.</summary>
    public static uint PacketHash(IEnumerable<GpuPacketPack> packs) =>
        Fnv(string.Concat(packs.OrderBy(pack => pack.Id, StringComparer.Ordinal).Select(pack => $"{pack.Id}={pack.Table}\n")));
    /// <summary>FNV-1a, 32 bits, over the UTF-8 text.</summary>
    internal static uint Fnv(string text) => Encoding.UTF8.GetBytes(text).Aggregate(2166136261u, (hash, value) => unchecked((hash ^ value) * 16777619u));

    /// <summary>The packs of a packet without an operator of a project's shaders (#326).</summary>
    public static IReadOnlyList<GpuPacketPack> Packs { get; } = [new(GpuBuiltInPack.Id, GpuBuiltInPack.TableHash.ToString("x8"))];
    public static uint BuiltInPacketHash { get; } = PacketHash(Packs);

    /// <summary>The operators a serialized packet uses, by number.</summary>
    /// <param name="own">The full names of the project's shader operators in it, whose keys are 1024, 1025, …</param>
    public static IReadOnlyList<GpuPacketOperator> Used(string packetBase64, IReadOnlyList<string>? own = null)
    {
        var packet = Convert.FromBase64String(packetBase64);
        var count = BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(12, 4));
        var used = new SortedSet<uint>();
        for (var i = 0; i < count; i++)
            used.Add(BinaryPrimitives.ReadUInt32LittleEndian(
                packet.AsSpan(CompiledRegisterKernel.HeaderBytes + i * CompiledRegisterKernel.InstructionStride, 4)) & 0xffff);
        return used.Select(op => new GpuPacketOperator(op, op >= GpuBuiltInPack.Numbers && own is not null ? own[(int)(op - GpuBuiltInPack.Numbers)] : FullName((GpuInstructionOpcode)op))).ToArray();
    }
}

/// <summary>Reads and writes <see cref="GpuNode.Op"/> as a full operator name.</summary>
public sealed class GpuOpJsonConverter : JsonConverter<GpuOp>
{
    public override GpuOp Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        if (reader.TokenType != JsonTokenType.String) throw new JsonException("A GPU operator is stored by its full name.");
        return GpuOperatorNames.TryRead(reader.GetString(), out var op, out var problem) ? op
            : throw new JsonException("GPU operator " + problem);
    }
    public override void Write(Utf8JsonWriter writer, GpuOp value, JsonSerializerOptions options) =>
        writer.WriteStringValue(GpuOperatorNames.FullName(value));
}
