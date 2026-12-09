using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Compiles a Point Attributes card's value graph (#106) into the "LFPA" binary the runtime reads
/// (Runtime/Core/CpuParticles/LbCpuParticlePointRules.cpp). The graph runs once per point when its
/// Point Set is built. Point Set Point's Position, Normal and Color become Render Particle reads
/// (position, velocity, color); Index, Count, Fraction, U, V and Point Noise are custom slots the
/// runtime fills first. The rest compiles as a Render Graph (LFRG) whose output is Color, so the
/// Render Graph evaluator runs it, as it does for a Custom Topology.
/// </summary>
public static class PointAttributeCompilation
{
    public const uint Magic = 0x4150464c; // "LFPA" little-endian
    public const ushort Version = 1;
    public const string OwnerKind = "PointSetAttributes";
    public const string PointKind = "PointSetPoint";
    public const string NoiseKind = "PointSetNoise";
    public const int MaxSlots = 32;

    public static bool IsOwner(GraphNodeKind kind) => kind.Value == OwnerKind;

    /// <summary>Nodes that read the point a Point Attributes graph runs for; valid only inside one.</summary>
    public static bool IsContextNode(GraphNodeKind kind) => kind.Value is PointKind or NoiseKind;

    // Values match SlotKind in LbCpuParticlePointRules.cpp.
    private enum SlotKind : byte { Index = 0, Count = 1, Fraction = 2, U = 3, V = 4, Noise = 5 }
    private readonly record struct Slot(SlotKind Kind, byte Octaves, uint Seed, double Frequency);

    // A card compiled on its own (the Point Set viewer's preview) numbers its columns from 0.
    public static byte[] Compile(GraphNodeSnapshot owner) => Compile(owner, PointAttributeColumns.Of(owner));

    /// <summary>
    /// Compiles a card. <paramref name="scope"/> is the scope's user column list (PointSetTable.Columns): each column
    /// this card declares is written with its scope number, so every set of the scope agrees on the numbering.
    /// </summary>
    public static byte[] Compile(GraphNodeSnapshot owner, IReadOnlyList<PointAttributeColumns.Column> scope)
    {
        var (rule, slots) = Rewrite(owner);
        var program = RenderGraphCompilation.Compile(rule);
        var declared = PointAttributeColumns.Of(owner);
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            writer.Write(Magic);
            writer.Write(Version);
            writer.Write((byte)slots.Count);
            foreach (var slot in slots)
            {
                writer.Write((byte)slot.Kind);
                writer.Write(slot.Octaves);
                writer.Write((ushort)0);
                writer.Write(slot.Seed);
                writer.Write(slot.Frequency);
            }
            writer.Write(program.Binary.Length);
            writer.Write(program.Binary);
            // #107 user columns: u8 count, then per column u8 scope column, u8 width (1..4), u32 offset of its
            // value in the program's output row.
            writer.Write((byte)declared.Count);
            foreach (var column in declared)
            {
                var index = scope.ToList().FindIndex(item => item.Name == column.Name);
                if (index < 0) throw new InvalidDataException($"Attribute '{column.Name}' is missing from the scope's column list.");
                var binding = program.Outputs.Single(output => output.Id == column.PinId);
                writer.Write((byte)index);
                writer.Write((byte)column.Width);
                writer.Write((uint)binding.Offset);
            }
        }
        return stream.ToArray();
    }

    // The value graph with its context nodes replaced by Render Particle reads and custom slots.
    private static (GraphNodeSnapshot Rule, IReadOnlyList<Slot> Slots) Rewrite(GraphNodeSnapshot owner)
    {
        if (!IsOwner(owner.Kind)) throw new InvalidDataException($"'{owner.Name}' is not a Point Attributes card.");
        if (owner.ChildGraph is not { } graph) throw new InvalidDataException($"Point Attributes '{owner.Name}' has no graph.");
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var slots = new List<Slot>();
        GraphNodeSnapshot Node(string kind, Guid id, string name, double x, double y, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            return new(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        var slotNodes = new Dictionary<Slot, Guid>();
        Guid SlotNode(Slot slot, GraphNodeSnapshot near)
        {
            if (slotNodes.TryGetValue(slot, out var existing)) return existing;
            var index = slots.Count;
            slots.Add(slot);
            var id = Id($"LiberaFx.pointset.attributes.slot:{owner.Id:D}:{index}");
            nodes.Add(Node(RenderGraphSchema.ParticleCustomKind, id, $"Point slot {index}", near.X, near.Y,
                new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(index))));
            slotNodes.Add(slot, id);
            return id;
        }
        var particle = Id($"LiberaFx.pointset.attributes.particle:{owner.Id:D}");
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
                    (PointKind, "position") => (particle, "position"),
                    (PointKind, "normal") => (particle, "velocity"),
                    (PointKind, "color") => (particle, "color"),
                    (PointKind, "index") => (SlotNode(new(SlotKind.Index, 0, 0, 0), node), null),
                    (PointKind, "count") => (SlotNode(new(SlotKind.Count, 0, 0, 0), node), null),
                    (PointKind, "fraction") => (SlotNode(new(SlotKind.Fraction, 0, 0, 0), node), null),
                    (PointKind, "u") => (SlotNode(new(SlotKind.U, 0, 0, 0), node), null),
                    (PointKind, "v") => (SlotNode(new(SlotKind.V, 0, 0, 0), node), null),
                    (NoiseKind, "value") => (SlotNode(Noise(node), node), null),
                    _ => throw new InvalidDataException($"'{node.Name}' has no output '{port}'.")
                };
                particleUsed |= source.Source == particle;
                edges[index] = edge with { SourceNodeId = source.Source, SourcePortId = source.Port };
            }
        }
        if (particleUsed) nodes.Add(Node(RenderGraphSchema.ParticleKind, particle, "Point", 0, 0));
        if (slots.Count > MaxSlots) throw new InvalidDataException($"Point Attributes '{owner.Name}' uses more than {MaxSlots} point inputs.");
        return (owner with { ChildGraph = new GraphSnapshot(nodes, edges) }, slots);
    }

    private static Slot Noise(GraphNodeSnapshot node)
    {
        var frequency = CpuParticleCompilation.Parameter(node, "frequency").GetDouble();
        if (!double.IsFinite(frequency) || frequency <= 0 || frequency > 1e6)
            throw new InvalidDataException($"'{node.Name}' needs a Frequency above 0.");
        var octaves = CpuParticleCompilation.Parameter(node, "octaves").GetDouble();
        if (octaves is < 1 or > 8 || Math.Truncate(octaves) != octaves)
            throw new InvalidDataException($"'{node.Name}' Octaves is a whole number from 1 to 8.");
        var seed = CpuParticleCompilation.Parameter(node, "seed").GetDouble();
        if (seed is < 0 or > uint.MaxValue || Math.Truncate(seed) != seed)
            throw new InvalidDataException($"'{node.Name}' Seed is a whole number of 0 or more.");
        return new(SlotKind.Noise, (byte)octaves, (uint)seed, frequency);
    }

    /// <summary>
    /// The graph of a new Point Attributes card: the point's own colour into Color (no change yet), with a
    /// Point Noise beside it to wire in.
    /// </summary>
    public static GraphSnapshot CreateDefault(GraphNodeKind ownerKind)
    {
        var owner = GraphNodeDefinition.Find(ownerKind)!;
        GraphNodeSnapshot Node(string kind, double x, double y, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType,
                definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
        }
        var point = Node(PointKind, 60, 60);
        var noise = Node(NoiseKind, 60, 300);
        var output = Node(RenderGraphSchema.OutputKind, 420, 120, new NodeParameterSnapshot(RenderGraphSchema.RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(owner.TypeId.ToString("D"))));
        return new GraphSnapshot([point, noise, output], [new(point.Id, output.Id, "color", "color")]);
    }

    private static Guid Id(string seed) => new(SHA256.HashData(Encoding.UTF8.GetBytes(seed)).AsSpan(0, 16), true);
}
