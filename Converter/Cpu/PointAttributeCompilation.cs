using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Compiles a Point Attributes card's value graph (#106) into the "LFPA" binary the runtime reads
/// (Core/Source/PointSets/LbPointRule.cpp). The graph runs once per point when its
/// Point Set is built. Point Set Point's Position, Normal and Color become Render Particle reads
/// (position, velocity, color); Index, Count, Fraction, U, V, Point Noise and the four lanes of each
/// Point Texture (#102, docs/design/morph-colors.md) are custom slots the runtime fills first. The rest
/// compiles as a Render Graph (LFRG) whose outputs are Color and, when something is connected to it, Normal (#491), so the Render Graph evaluator runs it, as it
/// does for a Custom Topology. After the user columns comes the texture table the Point Textures read.
/// </summary>
public static class PointAttributeCompilation
{
    public const uint Magic = 0x4150464c; // "LFPA" little-endian
    public const ushort Version = 2;
    public const string OwnerKind = "PointSetAttributes";
    public const string PointKind = "PointSetPoint";
    public const string NoiseKind = "PointSetNoise";
    public const string TextureKind = "PointSetTexture";
    /// <summary>The Point Texture's engine texture slot (a resource location, like an Engine Mesh's "mesh").</summary>
    public const string TextureLocation = "texture";
    public const int MaxSlots = 32;
    public const int MaxTextures = 4;

    public static bool IsOwner(GraphNodeKind kind) => kind.Value == OwnerKind;

    /// <summary>Nodes that read the point a Point Attributes graph runs for; valid only inside one.</summary>
    public static bool IsContextNode(GraphNodeKind kind) => kind.Value is PointKind or NoiseKind or TextureKind;

    public static bool IsTextureNode(GraphNodeKind kind) => kind.Value == TextureKind;

    // Values match SlotKind in Core/Source/PointSets/LbPointRule.cpp. Texture: Octaves = lane | UV1 << 2 | clamp << 3, Seed = the
    // texture's index in the table.
    // Column and Outer, in the rules of geometry cards alone: Octaves = lane, Seed = the column or the block of values from outside.
    private enum SlotKind : byte { Index = 0, Count = 1, Fraction = 2, U = 3, V = 4, Noise = 5, Texture = 6, Column = 7, Outer = 8 }
    private readonly record struct Slot(SlotKind Kind, byte Octaves, uint Seed, double Frequency);
    // A texture table entry: kind 0 procedural (PFX1 definition), 1 engine (UTF-8 asset identity).
    private readonly record struct TextureEntry(byte Kind, byte[] Bytes);

    /// <summary>#491: whether something is connected to the card's Normal. Without it the rule has no such output, and the points keep theirs.</summary>
    public static bool WritesNormal(GraphNodeSnapshot owner) => owner.ChildGraph is { } graph &&
        graph.Nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind) is { } output &&
        graph.Connections.Any(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "normal");

    // A card compiled on its own (the Point Set viewer's preview) numbers its columns from 0.
    public static byte[] Compile(GraphNodeSnapshot owner) => Compile(owner, PointAttributeColumns.Of(owner));

    /// <summary>
    /// Compiles a card. <paramref name="scope"/> is the scope's user column list (PointSetTable.Columns): each column
    /// this card declares is written with its scope number, so every set of the scope agrees on the numbering.
    /// </summary>
    public static byte[] Compile(GraphNodeSnapshot owner, IReadOnlyList<PointAttributeColumns.Column> scope)
    {
        var (rule, slots, textures) = Rewrite(owner);
        return Write(rule, slots, textures, scope);
    }

    /// <summary>
    /// The rule of a geometry card (GeometryValueLowering): its graph has its inputs as custom slots already, and runs for a row of attributes.
    /// </summary>
    internal static byte[] CompileRows(GraphNodeSnapshot owner, IReadOnlyList<GeometryValueLowering.Lane> lanes, IReadOnlyList<PointAttributeColumns.Column> scope) =>
        Write(owner, [.. lanes.Select(lane => new Slot(lane.Outer ? SlotKind.Outer : SlotKind.Column, (byte)lane.Component, (uint)lane.Number, 0))], [], scope);

    private static byte[] Write(GraphNodeSnapshot rule, IReadOnlyList<Slot> slots, IReadOnlyList<TextureEntry> textures, IReadOnlyList<PointAttributeColumns.Column> scope)
    {
        var program = RenderGraphCompilation.Compile(rule);
        var declared = PointAttributeColumns.Of(rule);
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
            // #102 textures: u8 count, then u8 kind and a u32-length payload each.
            writer.Write((byte)textures.Count);
            foreach (var texture in textures)
            {
                writer.Write(texture.Kind);
                writer.Write(texture.Bytes.Length);
                writer.Write(texture.Bytes);
            }
        }
        return stream.ToArray();
    }

    // The value graph with its context nodes replaced by Render Particle reads and custom slots.
    private static (GraphNodeSnapshot Rule, IReadOnlyList<Slot> Slots, IReadOnlyList<TextureEntry> Textures) Rewrite(GraphNodeSnapshot owner)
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
        // #102 Point Texture: its texture becomes a table entry; its Color, four lane slots composed into a Color.
        var textures = new List<TextureEntry>();
        var textureKeys = new List<string>();
        var procedural = new HashSet<Guid>();
        var colors = new Dictionary<Guid, Guid>();
        Guid TextureColor(GraphNodeSnapshot node)
        {
            if (colors.TryGetValue(node.Id, out var existing)) return existing;
            var (key, entry, source) = Texture(owner, node, graph);
            if (source is { } sourceId) procedural.Add(sourceId);
            var index = textureKeys.IndexOf(key);
            if (index < 0)
            {
                if (textures.Count >= MaxTextures)
                    throw new InvalidDataException($"Point Attributes '{owner.Name}' reads more than {MaxTextures} textures.");
                index = textures.Count;
                textures.Add(entry);
                textureKeys.Add(key);
            }
            var uv1 = (CpuParticleCompilation.Parameter(node, "uvSet").GetString() ?? "uv0") switch
            {
                "uv0" => 0,
                "uv1" => 4,
                var other => throw new InvalidDataException($"'{node.Name}' UV must be uv0 or uv1, not '{other}'.")
            };
            var clamp = (CpuParticleCompilation.Parameter(node, "address").GetString() ?? "wrap") switch
            {
                "wrap" => 0,
                "clamp" => 8,
                var other => throw new InvalidDataException($"'{node.Name}' Outside 0 to 1 must be wrap or clamp, not '{other}'.")
            };
            var compose = Id($"LiberaFx.pointset.attributes.texture:{owner.Id:D}:{node.Id:D}:compose");
            nodes.Add(Node("ComposeVector4", compose, $"{node.Name} (RGBA)", node.X, node.Y));
            for (var lane = 0; lane < 4; lane++)
                edges.Add(new(SlotNode(new(SlotKind.Texture, (byte)(lane | uv1 | clamp), (uint)index, 0), node), compose, "rgba"[lane].ToString()));
            var color = Id($"LiberaFx.pointset.attributes.texture:{owner.Id:D}:{node.Id:D}:color");
            nodes.Add(Node("Vector4ToColor", color, node.Name, node.X, node.Y));
            edges.Add(new(compose, color, "a", "value"));
            colors.Add(node.Id, color);
            return color;
        }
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
                    (TextureKind, "color") => (TextureColor(node), null),
                    _ => throw new InvalidDataException($"'{node.Name}' has no output '{port}'.")
                };
                particleUsed |= source.Source == particle;
                edges[index] = edge with { SourceNodeId = source.Source, SourcePortId = source.Port };
            }
        }
        if (particleUsed) nodes.Add(Node(RenderGraphSchema.ParticleKind, particle, "Point", 0, 0));
        if (slots.Count > MaxSlots) throw new InvalidDataException($"Point Attributes '{owner.Name}' uses more than {MaxSlots} point inputs.");
        // Procedural Textures read by Point Textures are table entries, not graph values; a Point Texture's input wire goes
        // with it. Any other Procedural Texture in the card has nowhere to go.
        foreach (var texture in graph.Nodes.Where(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture"))
        {
            if (!procedural.Contains(texture.Id) && edges.Any(edge => edge.SourceNodeId == texture.Id))
                throw new InvalidDataException($"In Point Attributes '{owner.Name}', '{texture.Name}' can only feed a Point Texture.");
            nodes.RemoveAll(node => node.Id == texture.Id);
            edges.RemoveAll(edge => edge.SourceNodeId == texture.Id || edge.TargetNodeId == texture.Id);
        }
        edges.RemoveAll(edge => graph.Nodes.Any(node => node.Id == edge.TargetNodeId && IsTextureNode(node.Kind)));
        return (owner with { ChildGraph = new GraphSnapshot(nodes, edges) }, slots, textures);
    }

    // A Point Texture's source: the Procedural Texture wired into it (evaluated by Core at the UV), else its engine texture.
    private static (string Key, TextureEntry Entry, Guid? Procedural) Texture(GraphNodeSnapshot owner, GraphNodeSnapshot node, GraphSnapshot graph)
    {
        var wires = graph.Connections.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "proceduralTexture").ToArray();
        var asset = (CpuParticleCompilation.Parameter(node, TextureLocation).GetString() ?? "").Trim();
        if (wires.Length == 1)
        {
            if (asset.Length != 0)
                throw new InvalidDataException($"'{node.Name}' has both a Procedural Texture and an engine texture. Keep one.");
            var source = graph.Nodes.FirstOrDefault(item => item.Id == wires[0].SourceNodeId);
            if (source is null || ProceduralResourceSchema.Name(source.Kind) != "ProceduralTexture" || wires[0].SourcePortId is not (null or "value"))
                throw new InvalidDataException($"'{node.Name}' takes a Procedural Texture in its Procedural Texture pin. Choose an engine texture on the node itself.");
            var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(source));
            if (recipe.Operations.Any(operation => ProceduralResourceSchema.SamplesTexture(operation.Kind)))
                throw new InvalidDataException($"'{source.Name}' samples another texture; a Point Texture reads a Procedural Texture that stands alone.");
            var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
            if (incoming[source.Id].Any())
                throw new InvalidDataException($"'{source.Name}': a Point Texture reads its saved values; disconnect its inputs.");
            var bytes = Convert.FromBase64String(ProceduralDefinitionWriter.Encode("ProceduralTexture", recipe, source, incoming));
            return ($"procedural:{source.Id:D}", new(0, bytes), source.Id);
        }
        if (wires.Length > 1) throw new InvalidDataException($"'{node.Name}' takes one Procedural Texture.");
        if (asset.Length == 0)
            throw new InvalidDataException($"In Point Attributes '{owner.Name}', '{node.Name}' needs a texture: wire a Procedural Texture or choose an engine texture.");
        var identity = Encoding.UTF8.GetBytes(asset);
        if (identity.Length > 1024 || asset.Contains('\0'))
            throw new InvalidDataException($"'{node.Name}': the engine texture name is too long.");
        return ($"engine:{asset}", new(1, identity), null);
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
        var noise = Node(NoiseKind, 60, 420);
        var output = Node(RenderGraphSchema.OutputKind, 420, 120, new NodeParameterSnapshot(RenderGraphSchema.RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(owner.TypeId.ToString("D"))));
        return new GraphSnapshot([point, noise, output], [new(point.Id, output.Id, "color", "color")]);
    }

    private static Guid Id(string seed) => new(SHA256.HashData(Encoding.UTF8.GetBytes(seed)).AsSpan(0, 16), true);
}
