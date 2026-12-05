using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// Experimental private carrier; ordinary export must not emit this format.
internal static class CpuSpriteTopologyPackage
{
    internal enum Direction : byte { Outgoing, Incoming, Either }
    internal enum Aggregate : byte { Sum, Average, Minimum, Maximum }
    internal enum Empty : byte { Error, KeepInput, Zero }
    internal sealed record Contract(Guid SystemId, Guid RendererId, Direction Direction,
        Aggregate Aggregate, Empty Empty, bool IncludeSelf, ulong Budget);

    private const int HeaderSize = 24;
    private const int DescriptorSize = 60;
    private const int MaxPackage = 512 * 1024 * 1024;
    private const int MaxBase = 256 * 1024 * 1024;
    private static readonly byte[] EmptyGpu = """{"version":4,"programs":[]}"""u8.ToArray();

    internal static byte[] CompileAuthored(GraphSnapshot graph)
    {
        GraphValidator.ValidateDocument(graph);
        if (graph.Nodes.Count != 1 || !CpuParticleSchema.IsContainer(graph.Nodes[0].Kind) ||
            CpuSpriteTopology.Read(graph.Nodes[0].Parameters) is not { } settings)
            throw new InvalidDataException("Enable the experimental Sprite topology on the only root CPU system first.");
        var node = graph.Nodes[0];
        var clean = graph with { Nodes = [node with
        {
            Parameters = node.Parameters?.Where(p => p.Id != CpuSpriteTopology.ParameterId).ToArray()
        }] };
        var contract = new Contract(node.Id, settings.RendererId,
            Enum.Parse<Direction>(settings.Direction), Enum.Parse<Aggregate>(settings.Aggregate),
            Enum.Parse<Empty>(settings.Empty), settings.IncludeSelf, settings.Budget);
        var bytes = Compile(clean, contract);
        if (bytes.Length > 128 * 1024 * 1024)
            throw new InvalidDataException("The private Unreal Sprite topology package exceeds the 128 MiB asset limit.");
        return bytes;
    }

    internal static byte[] Compile(GraphSnapshot graph, Contract contract)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ValidateContract(contract);
        GraphValidator.ValidateDocument(graph);
        graph = ParticleEmission.StaticCpuExport(graph);
        ParticleTopology.RejectUnsupported(graph);
        if (graph.Nodes.Count != 1 || graph.Connections.Count != 0 ||
            graph.ExposedItems is { Count: > 0 } ||
            graph.ResourceIdentities is { Uses.Count: > 0 } or { ParameterUses.Count: > 0 } ||
            graph.Nodes[0].Id != contract.SystemId ||
            !CpuParticleSchema.IsContainer(graph.Nodes[0].Kind) ||
            graph.Nodes[0].ChildGraph is not { } child)
            throw new InvalidDataException("The private Sprite topology fixture requires exactly one root CPU system.");
        var renderers = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        if (renderers.Length != 1 || renderers[0].Id != contract.RendererId ||
            CpuParticleSchema.Name(renderers[0].Kind) != "CpuParticleSpriteDraw")
            throw new InvalidDataException("The private Sprite topology fixture requires one matching Sprite Draw.");
        if (child.Nodes.Count != 4 || child.Connections.Count != 1 ||
            child.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial") != 1 ||
            child.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn") != 1 ||
            child.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate") != 1 ||
            child.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).Any(stage =>
                stage.ChildGraph is null || stage.ChildGraph.Nodes.Any(node =>
                    CpuParticleSchema.IsBoundary(node.Kind) || GameIoSchema.IsNode(node.Kind) ||
                    node.ChildGraph is not null || node.GroupAsset is not null ||
                    !GraphNodeDefinition.Core.Any(definition => definition.Kind == node.Kind))))
            throw new InvalidDataException("The private Sprite topology fixture excludes stage I/O and nested or project nodes.");
        var capacityParameter = graph.Nodes[0].Parameters?.SingleOrDefault(parameter => parameter.Id == "capacity");
        var capacity = capacityParameter is null
            ? 1024 : capacityParameter.Value.ValueKind == JsonValueKind.Number &&
                capacityParameter.Value.TryGetInt32(out var count) ? count : 0;
        if (capacity is < 1 or > 256)
            throw new InvalidDataException("The private Sprite topology fixture requires capacity 1..256.");
        var package = SpawnableGroupPackage.Compile(graph);
        var root = JsonNode.Parse(package.RootRenderConfiguration)?.AsObject()
            ?? throw new InvalidDataException("Missing Sprite scene.");
        if (root["cpuParticles"] is not JsonArray { Count: 1 } draws ||
            draws[0] is not JsonObject draw ||
            !Guid.TryParse(draw["nodeId"]?.GetValue<string>(), out var sceneSystemId) ||
            sceneSystemId != contract.SystemId)
            throw new InvalidDataException("The Sprite scene does not match the selected CPU system.");
        draw["rendererId"] = contract.RendererId.ToString("D");
        root["cpuParticleVersion"] = 7;
        package = package with { RootRenderConfiguration = JsonSerializer.SerializeToUtf8Bytes(root) };
        ValidatePackage(package, contract);
        var baseBytes = SpawnableGroupPackageBinary.Serialize(package);
        if (baseBytes.Length > MaxBase || (long)baseBytes.Length + HeaderSize + 8 + DescriptorSize > MaxPackage)
            throw new InvalidDataException("Private Sprite topology fixture exceeds the size limit.");
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true);
        writer.Write("LFXP"u8);
        writer.Write((ushort)16);
        writer.Write((ushort)HeaderSize);
        writer.Write((long)(HeaderSize + 8 + baseBytes.Length + DescriptorSize));
        writer.Write(1u);
        writer.Write(0u);
        writer.Write(baseBytes.Length);
        writer.Write(baseBytes);
        writer.Write(DescriptorSize);
        writer.Write("LFSA"u8);
        writer.Write((ushort)1);
        writer.Write((ushort)0);
        writer.Write(contract.SystemId.ToByteArray(bigEndian: true));
        writer.Write(contract.RendererId.ToByteArray(bigEndian: true));
        writer.Write(1u);
        writer.Write((byte)1); // particle.color.a
        writer.Write((byte)1); // Sprite instance color.a
        writer.Write((byte)contract.Direction);
        writer.Write((byte)contract.Aggregate);
        writer.Write((byte)contract.Empty);
        writer.Write(contract.IncludeSelf ? (byte)1 : (byte)0);
        writer.Write((ushort)0);
        writer.Write(contract.Budget);
        return output.ToArray();
    }

    internal static (SpawnableGroupPackage Package, Contract Contract) Read(ReadOnlySpan<byte> bytes)
    {
        if (bytes.Length < HeaderSize + 8 + DescriptorSize || bytes.Length > MaxPackage ||
            !bytes[..4].SequenceEqual("LFXP"u8) || BinaryPrimitives.ReadUInt16LittleEndian(bytes[4..]) != 16 ||
            BinaryPrimitives.ReadUInt16LittleEndian(bytes[6..]) != HeaderSize ||
            BinaryPrimitives.ReadInt64LittleEndian(bytes[8..]) != bytes.Length ||
            BinaryPrimitives.ReadUInt32LittleEndian(bytes[16..]) != 1 ||
            BinaryPrimitives.ReadUInt32LittleEndian(bytes[20..]) != 0)
            throw new InvalidDataException("Unsupported private Sprite topology carrier.");
        var length = BinaryPrimitives.ReadInt32LittleEndian(bytes[24..]);
        if (length < 0 || length > MaxBase || length > bytes.Length - HeaderSize - 8 - DescriptorSize)
            throw new InvalidDataException("Invalid private Sprite topology base length.");
        var descriptorOffset = HeaderSize + 8 + length;
        if (descriptorOffset + DescriptorSize != bytes.Length ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes[(descriptorOffset - 4)..]) != DescriptorSize)
            throw new InvalidDataException("Invalid private Sprite topology descriptor length.");
        var section = bytes[descriptorOffset..];
        if (!section[..4].SequenceEqual("LFSA"u8) ||
            BinaryPrimitives.ReadUInt16LittleEndian(section[4..]) != 1 ||
            BinaryPrimitives.ReadUInt16LittleEndian(section[6..]) != 0 ||
            BinaryPrimitives.ReadUInt32LittleEndian(section[40..]) != 1 ||
            section[44] != 1 || section[45] != 1 || section[49] > 1 ||
            BinaryPrimitives.ReadUInt16LittleEndian(section[50..]) != 0)
            throw new InvalidDataException("Unsupported private Sprite topology operation.");
        var contract = new Contract(new Guid(section.Slice(8, 16), bigEndian: true),
            new Guid(section.Slice(24, 16), bigEndian: true), (Direction)section[46],
            (Aggregate)section[47], (Empty)section[48], section[49] != 0,
            BinaryPrimitives.ReadUInt64LittleEndian(section[52..]));
        ValidateContract(contract);
        var baseBytes = bytes.Slice(28, length);
        var package = SpawnableGroupPackageBinary.Deserialize(baseBytes);
        if (!SpawnableGroupPackageBinary.Serialize(package).AsSpan().SequenceEqual(baseBytes))
            throw new InvalidDataException("Noncanonical private Sprite topology base.");
        ValidatePackage(package, contract);
        return (package, contract);
    }

    private static void ValidateContract(Contract contract)
    {
        ArgumentNullException.ThrowIfNull(contract);
        if (contract.SystemId == Guid.Empty || contract.RendererId == Guid.Empty ||
            !Enum.IsDefined(contract.Direction) || !Enum.IsDefined(contract.Aggregate) ||
            !Enum.IsDefined(contract.Empty) || contract.Budget is < 1 or > 65792)
            throw new InvalidDataException("Invalid private Sprite topology contract.");
    }

    private static void ValidatePackage(SpawnableGroupPackage package, Contract contract)
    {
        if (package.Templates.Count != 0 || package.RootGpuContainers.Count != 0 ||
            package.DestroyRoutes.Count != 0 || package.SignalRoutes.Count != 0 || package.GameIoPorts.Count != 0 ||
            package.HasDeferredSignals || package.HasChildDeferredSignals ||
            package.OnStartNodeId is not null || package.OnDestroyNodeId is not null ||
            !CpuRibbonPackage.IsEmptyParent(package.ParentBytecode) ||
            !CpuRibbonPackage.HasCpuProfile(package.CpuPrograms, contract.SystemId) ||
            package.CpuPrograms.Length < 56 ||
            BinaryPrimitives.ReadUInt32LittleEndian(package.CpuPrograms.AsSpan(24, 4)) is < 1 or > 256 ||
            BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(package.CpuPrograms.AsSpan(48, 8))) != 0 ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu))
            throw new InvalidDataException("Unsupported CPU Sprite topology scope.");
        try { ValidateScene(package.RootRenderConfiguration, contract); }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        { throw new InvalidDataException("Malformed private Sprite topology scene.", ex); }
    }

    private static void ValidateScene(byte[] scene, Contract contract) =>
        ValidateWhiteSpriteScene(scene, contract.SystemId, contract.RendererId);

    // Shared with the experimental Ribbon + Sprite artifact (LFRD 16), which
    // first removes and checks its optional slot-0 material: exactly one
    // builtin:white billboard Sprite with an explicit renderer UUID.
    internal static void ValidateWhiteSpriteScene(byte[] scene, Guid systemId, Guid rendererId)
    {
        var contract = (SystemId: systemId, RendererId: rendererId);
        using var json = JsonDocument.Parse(scene);
        var root = json.RootElement;
        if (root.ValueKind != JsonValueKind.Object ||
            root.EnumerateObject().Select(property => property.Name).Distinct(StringComparer.Ordinal).Count() !=
                root.EnumerateObject().Count() ||
            root.EnumerateObject().Any(property => property.Name is not
                ("type" or "programSequence" or "nodes" or "cpuParticles" or "cpuParticleVersion")) ||
            root.GetProperty("type").GetString() != "render_config" ||
            root.GetProperty("programSequence").GetInt64() != 0 ||
            root.GetProperty("nodes").GetArrayLength() != 0 ||
            root.GetProperty("cpuParticleVersion").GetInt32() != 7 ||
            root.GetProperty("cpuParticles") is not { ValueKind: JsonValueKind.Array } draws ||
            draws.GetArrayLength() != 1 || draws[0].ValueKind != JsonValueKind.Object ||
            draws[0].EnumerateObject().Select(property => property.Name).Distinct(StringComparer.Ordinal).Count() !=
                draws[0].EnumerateObject().Count() ||
            draws[0].GetProperty("nodeId").GetGuid() != contract.SystemId ||
            draws[0].GetProperty("rendererId").GetGuid() != contract.RendererId ||
            draws[0].EnumerateObject().Any(property => property.Name is not
                ("nodeId" or "rendererId" or "assetPath" or "blendMode" or "drawScale" or
                 "renderGraph" or "drawMatrixRowNodeIds" or "spriteAnimation")) ||
            draws[0].GetProperty("assetPath").GetString() != "builtin:white" ||
            draws[0].GetProperty("blendMode").GetString() is not ("Alpha" or "Additive") ||
            draws[0].GetProperty("renderGraph").ValueKind != JsonValueKind.String ||
            !double.IsFinite(draws[0].GetProperty("drawScale").GetDouble()) ||
            draws[0].GetProperty("drawScale").GetDouble() <= 0 ||
            (float)draws[0].GetProperty("drawScale").GetDouble() <= 0 ||
            draws[0].GetProperty("drawScale").GetDouble() > float.MaxValue ||
            draws[0].GetProperty("drawMatrixRowNodeIds").ValueKind != JsonValueKind.Null ||
            draws[0].GetProperty("spriteAnimation").ValueKind != JsonValueKind.Null)
            throw new InvalidDataException("The private Sprite scene and descriptor do not match.");
    }
}
