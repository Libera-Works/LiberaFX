using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Compiles a Custom Topology's rule graph (custom-topology-plan) into the "LFTP" binary the
/// runtime reads (Core/Source/Renderer/Ribbon/LbRibbonTopologyCustom.cpp). The rule graph runs once per live
/// point. Its topology nodes become host-computed inputs: Topology Point Index / Count / Size,
/// Nearest Point and Point By Birth Offset are custom slots the runtime fills before it runs
/// the graph; Position, Color, ID and the ages are ordinary Render Particle reads. The rest is compiled
/// as a Render Graph (LFRG) whose outputs are Link To, Width and Color, so the Render Graph
/// evaluator is the Topology VM.
/// </summary>
public static class CustomTopologyCompilation
{
    public const uint Magic = 0x5054464c; // "LFTP" little-endian
    public const ushort Version = 1;
    public const string PointKind = "TopologyPoint";
    public const string NearestKind = "TopologyNearestPoint";
    public const string BirthOffsetKind = "TopologyBirthOffset";

    public static bool IsCustom(GraphNodeKind kind) => kind.Value == "TopologyCustom";

    /// <summary>Nodes that read the point a Custom Topology runs for; valid only inside its rule graph.</summary>
    public static bool IsContextNode(GraphNodeKind kind) => kind.Value is PointKind or NearestKind or BirthOffsetKind;

    // Values match SlotKind in LbRibbonTopologyCustom.cpp.
    private enum SlotKind : byte { Index = 0, Count = 1, NearestPoint = 2, NearestDistance = 3, BirthOffset = 4, Size = 5 }
    private readonly record struct Slot(SlotKind Kind, byte Direction, double Parameter);

    public static byte[] Compile(GraphNodeSnapshot custom)
    {
        var (rule, slots) = Rewrite(custom);
        var program = RenderGraphCompilation.Compile(rule);
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            writer.Write(Magic);
            writer.Write(Version);
            writer.Write((byte)(Flag(custom, "wrap") ? 1 : 0));
            writer.Write((byte)slots.Count);
            foreach (var slot in slots)
            {
                writer.Write((byte)slot.Kind);
                writer.Write(slot.Direction);
                writer.Write((ushort)0);
                writer.Write(0u);
                writer.Write(slot.Parameter);
            }
            writer.Write(program.Binary.Length);
            writer.Write(program.Binary);
        }
        return stream.ToArray();
    }

    /// <summary>
    /// The GPU form of a Custom Topology: a Render-stage register packet (GpuTopologyCustom runs it
    /// once per live particle), its output row and the inputs as (kind, pick, parameter, 0) per slot.
    /// </summary>
    public sealed record GpuProgram(string Packet, int Stride, int LinkTo, int Width, int Color, bool Wrap, double[] Inputs)
    {
        /// <summary>#294: the operators the packet uses by full name, and the packs (with their table hash) they come from.</summary>
        public IReadOnlyList<LiberaFx.Converter.Gpu.GpuPacketOperator> Operators => LiberaFx.Converter.Gpu.GpuOperatorNames.Used(Packet);
        public IReadOnlyList<LiberaFx.Converter.Gpu.GpuPacketPack> OperatorPacks => LiberaFx.Converter.Gpu.GpuOperatorNames.Packs;
    }

    public static GpuProgram CompileGpu(GraphNodeSnapshot custom, LiberaFx.Converter.Gpu.GpuParticleRecord particle)
    {
        var (rule, slots) = Rewrite(custom);
        var lowered = RenderGraphCompilation.Lower(rule);
        var program = Services.Gpu.GpuRenderGraph.CompileTopology(custom, lowered, particle);
        int Offset(string id) => program.Outputs.Single(output => output.Id == id).Offset;
        return new GpuProgram(program.Base64, program.Stride, Offset("linkTo"), Offset("width"), Offset("color"), Flag(custom, "wrap"),
            slots.SelectMany(slot => new[] { (double)slot.Kind, slot.Direction, slot.Parameter, 0 }).ToArray());
    }

    // The rule graph with its topology nodes replaced by Render Particle reads and custom slots.
    private static (GraphNodeSnapshot Rule, IReadOnlyList<Slot> Slots) Rewrite(GraphNodeSnapshot custom)
    {
        if (!IsCustom(custom.Kind)) throw new InvalidDataException($"'{custom.Name}' is not a Custom Topology.");
        if (custom.ChildGraph is not { } graph) throw new InvalidDataException($"Custom Topology '{custom.Name}' has no rule graph.");
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var slots = new List<Slot>();
        var definitions = GraphNodeDefinition.All;
        GraphNodeSnapshot Node(string kind, Guid id, string name, double x, double y, params NodeParameterSnapshot[] parameters)
        {
            var definition = definitions.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            return new(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        // One Render Particle Custom node per distinct slot.
        var slotNodes = new Dictionary<Slot, Guid>();
        Guid SlotNode(Slot slot, GraphNodeSnapshot near)
        {
            if (slotNodes.TryGetValue(slot, out var existing)) return existing;
            var index = slots.Count;
            slots.Add(slot);
            var id = Id($"LiberaFx.topology.custom.slot:{custom.Id:D}:{index}");
            nodes.Add(Node(RenderGraphSchema.ParticleCustomKind, id, $"Topology slot {index}", near.X, near.Y,
                new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(index))));
            slotNodes.Add(slot, id);
            return id;
        }
        var particle = Id($"LiberaFx.topology.custom.particle:{custom.Id:D}");
        var particleUsed = false;
        foreach (var node in graph.Nodes.Where(node => IsContextNode(node.Kind)))
        {
            nodes.Remove(node);
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.SourceNodeId != node.Id) continue;
                var port = edge.SourcePortId ?? throw new InvalidDataException($"A '{node.Name}' connection needs an output.");
                (Guid Source, string? Port) source = (node.Kind.Value, port) switch
                {
                    (PointKind, "index") => (SlotNode(new(SlotKind.Index, 0, 0), node), null),
                    (PointKind, "count") => (SlotNode(new(SlotKind.Count, 0, 0), node), null),
                    (PointKind, "size") => (SlotNode(new(SlotKind.Size, 0, 0), node), null),
                    (PointKind, "position" or "color" or "id" or "age" or "life" or "normalizedAge") => (particle, port),
                    (NearestKind, "point") => (SlotNode(Nearest(node, SlotKind.NearestPoint), node), null),
                    (NearestKind, "distance") => (SlotNode(Nearest(node, SlotKind.NearestDistance), node), null),
                    (BirthOffsetKind, "point") => (SlotNode(BirthOffset(node), node), null),
                    _ => throw new InvalidDataException($"'{node.Name}' has no output '{port}'.")
                };
                particleUsed |= source.Source == particle;
                edges[index] = edge with { SourceNodeId = source.Source, SourcePortId = source.Port };
            }
        }
        if (particleUsed) nodes.Add(Node(RenderGraphSchema.ParticleKind, particle, "Topology Point", 0, 0));
        if (slots.Count > 32) throw new InvalidDataException($"Custom Topology '{custom.Name}' uses more than 32 point inputs.");
        return (custom with { ChildGraph = new GraphSnapshot(nodes, edges) }, slots);
    }

    private static Slot Nearest(GraphNodeSnapshot node, SlotKind kind)
    {
        var radius = CpuParticleCompilation.Parameter(node, "radius").GetDouble();
        if (!double.IsFinite(radius) || radius <= 0 || radius > 1e15)
            throw new InvalidDataException($"'{node.Name}' needs a positive radius.");
        var direction = CpuParticleCompilation.Parameter(node, "direction").GetString() switch
        {
            "any" => (byte)0,
            "older" => (byte)1,
            "younger" => (byte)2,
            var other => throw new InvalidDataException($"'{node.Name}' has an unknown Pick '{other}'.")
        };
        return new(kind, direction, radius);
    }

    private static Slot BirthOffset(GraphNodeSnapshot node)
    {
        var offset = CpuParticleCompilation.Parameter(node, "offset").GetDouble();
        if (!double.IsFinite(offset) || Math.Abs(offset) > 65536 || offset != Math.Floor(offset))
            throw new InvalidDataException($"'{node.Name}' needs a whole offset between -65536 and 65536.");
        return new(SlotKind.BirthOffset, 0, offset);
    }

    private static bool Flag(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.True };

    /// <summary>
    /// The rule graph of a new Custom Topology: each point links to the previous one
    /// (Point By Birth Offset -1), in the point's colour — the same strip as Chain.
    /// </summary>
    public static GraphSnapshot CreateDefault(GraphNodeKind customKind)
    {
        var renderer = GraphNodeDefinition.Find(customKind)!;
        GraphNodeSnapshot Node(string kind, double x, double y, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType,
                definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
        }
        var point = Node(PointKind, 80, 220);
        var previous = Node(BirthOffsetKind, 80, 60, new NodeParameterSnapshot("offset", "int", JsonSerializer.SerializeToElement(-1)));
        var output = Node(RenderGraphSchema.OutputKind, 420, 140, new NodeParameterSnapshot(RenderGraphSchema.RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(renderer.TypeId.ToString("D"))));
        return new GraphSnapshot([previous, point, output],
            [new(previous.Id, output.Id, "linkTo", "point"), new(point.Id, output.Id, "color", "color")]);
    }

    private static Guid Id(string seed) => new(SHA256.HashData(Encoding.UTF8.GetBytes(seed)).AsSpan(0, 16), true);
}
