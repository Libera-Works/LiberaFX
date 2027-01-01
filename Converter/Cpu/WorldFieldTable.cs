using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// World Field (#82, world-layers.md W2): the World Field graph of one document,
// reduced to the table every CPU particle world of the effect carries. Each
// row is one named Field; World Field nodes in the Effect Graph refer to a row
// by name and lower to its index.
// Field kinds (docs/design/field-kinds.md): Composite, Procedural and Simulation are rows of their own;
// a Derived Field lowers to a self-only Collect Libera Particles ribbon.
public enum WorldFieldKind : byte { CollectParticles = 1, PublishAttractor = 2, CollectFields = 3, CollectExternal = 4, Composite = 5, Procedural = 6, Simulation = 7,
    // Fluid Field (field-kinds.md §7.1): tagged Fluid 2D / 3D velocity and density grids, read back from the GPU.
    CollectFluids = 8,
    // SDF Field (#111, docs/design/sdf.md): a signed distance to analytic shapes or a baked grid.
    Sdf = 9,
    // Particle Field (#120, field-kinds.md §10.6): one particle system gathered into a grid.
    Gather = 10 }

// Published Fields (world-layers.md §4.6) and how readers combine them.
// Primitive Field (docs/design/field-kinds.md): a point (sphere), box or capsule core (a segment along the
// effect's Y, half length Extent.Y), reaching Radius beyond it.
public enum WorldFieldPublishShape : byte { Sphere = 0, Box = 1, Capsule = 2 }
public enum WorldFieldForceMode : byte { Attract = 0, Direction = 1, Vortex = 2 }
public enum WorldFieldTimeShape : byte { Always = 0, Burst = 1, Fade = 2 }
public enum WorldFieldCombine : byte { Add = 0, Max = 1, Min = 2 }

public sealed record WorldFieldDefinition(string Name, WorldFieldKind Kind, LiberaTagQueryMode Mode,
    IReadOnlyList<string> PublishTags, IReadOnlyList<string> QueryTags, double Radius, double Strength,
    bool ExcludeSelf, uint MaxSources, (double X, double Y, double Z) Offset, WorldFieldShape Shape = WorldFieldShape.Points,
    bool Memory = false, double Forget = 0.5, bool Gpu = false)
{
    public WorldFieldPublishShape PublishShape { get; init; }
    public (double X, double Y, double Z) Extent { get; init; } = (0.5, 0.5, 0.5);
    public WorldFieldForceMode ForceMode { get; init; }
    public (double X, double Y, double Z) Direction { get; init; } = (1, 0, 0);
    public WorldFieldTimeShape TimeShape { get; init; }
    public double Duration { get; init; } = 1;
    public WorldFieldCombine Combine { get; init; }
    public bool Physics { get; init; }
    // Seconds the push stays in the world's shared wind grid (lingering wind); 0 = off.
    public double Linger { get; init; }
    // Primitive Field: a shell of this thickness just inside the reach (0 = the whole reach),
    // the reach growing (or shrinking) by Growth metres a second, and Delay seconds before the Field starts.
    public double Shell { get; init; }
    public double Growth { get; init; }
    public double Delay { get; init; }
    // Collect Libera Particles: only this instance's own sources (a Derived Field).
    public bool SelfOnly { get; init; }
    public WorldFieldComposite? Composite { get; init; }
    public WorldFieldProcedural? Procedural { get; init; }
    public WorldFieldSimulation? Simulation { get; init; }
    public WorldFieldSdf? Sdf { get; init; }
    public WorldFieldGather? Gather { get; init; }
    // Derived Field: the CPU particle system its ribbon follows, or the topology whose lines it reads
    // (through a hidden Point Set, PointSetTable.Extract).
    public string? DerivedSystem { get; init; }
    public string? DerivedTopology { get; init; }
    // Line Velocity Field (#350): the velocity of the nearest place on DerivedTopology's lines instead of the pull.
    public bool LineVelocity { get; init; }
    // Curve Field (#105, Derived from a curve Point Set): the Point Set, and flow along / swirl around the line.
    public string? DerivedPointSet { get; init; }
    public double Flow { get; init; }
    public double Swirl { get; init; }
    // The Fluid 2D / 3D that this row reads (#455, WorldFieldTable.Fluids.cs).
    public Guid? Fluid { get; init; }
    // Local Field (#120, field-kinds.md §10): the node id of a row from a scope's Local Field graph and that scope
    // (a Spawnable Group id, Guid.Empty for the root). Null for a World Field row.
    public Guid? LocalId { get; init; }
    public Guid LocalScope { get; init; }
    public bool IsLocal => LocalId is not null;
    /// <summary>The numbers of the card itself that nodes give (docs/design/field-inputs.md).</summary>
    public IReadOnlyList<WorldFieldLiveNumber> Live { get; init; } = [];
    /// <summary>All numbers of the row that nodes give, with the step of a Composite or the shape of an SDF that has it.</summary>
    public IEnumerable<(WorldFieldLiveNumber Number, int Index)> LiveNumbers() => Live.Select(live => (live, 0))
        .Concat((Composite?.Steps ?? []).SelectMany((step, index) => step.Live is { } live ? new[] { (live, index) } : []))
        .Concat((Sdf?.Shapes ?? []).SelectMany((shape, index) => shape.Live.Select(live => (live, index))));
}

// How collected particles are read: separate points, or ribbons joining
// consecutive particle ids of each system (proximity, Along and Tangent).
public enum WorldFieldShape : byte { Points = 0, Ribbon = 1 }

// Scene Depth (world-layers.md W7c): the depth of what the camera sees, which GPU particles read
// on the GPU (World Field and Collide lower to the Scene Depth ops). It is not a row of the CPU
// table: the engine binds its depth texture, nothing is collected or packed.
public sealed record SceneDepthDefinition(string Name, double Thickness);

public sealed partial record WorldFieldTable(IReadOnlyList<string> EffectTags, IReadOnlyList<WorldFieldDefinition> Fields)
{
    public static WorldFieldTable Empty { get; } = new([], []);
    public IReadOnlyList<SceneDepthDefinition> SceneDepths { get; init; } = [];
    public bool IsEmpty => EffectTags.Count == 0 && Fields.Count == 0;
    public SceneDepthDefinition? SceneDepth(string name) => SceneDepths.FirstOrDefault(depth => depth.Name == name);
    public bool UsesGpu => Fields.Any(definition => definition.Gpu);
    // An effect without CPU particles still needs the CPU world when GPU particles read a
    // Field or when it publishes one (an explosion that is only a mesh still blows the wind).
    // A Local Primitive (#120) is made only for its readers, so it alone does not need the world.
    // The numbers that nodes give are read into it.
    public bool NeedsWorld => UsesGpu || Fields.Any(definition => definition.LiveNumbers().Any()) || Fields.Any(definition => definition.Kind == WorldFieldKind.PublishAttractor && !definition.IsLocal);

    public int Find(string name)
    {
        for (var index = 0; index < Fields.Count; ++index)
            if (string.Equals(Fields[index].Name, name, StringComparison.Ordinal)) return index;
        return -1;
    }

    public int IndexOf(string name, string node)
    {
        for (var index = 0; index < Fields.Count; ++index)
            if (string.Equals(Fields[index].Name, name, StringComparison.Ordinal)) return index;
        if (SceneDepth(name) is not null)
            throw new InvalidDataException($"'{node}' reads Scene Depth Field '{name}'. Only GPU particles can read the scene depth.");
        throw new InvalidDataException(Fields.Count == 0
            ? $"World Field '{node}' reads Field '{name}', but this effect's World Field graph is empty. Add the Field in the World Field graph first."
            : $"World Field '{node}' reads Field '{name}', which is not in this effect's World Field graph (has: {string.Join(", ", Fields.Select(field => field.Name))}).");
    }

    /// <param name="numbers">DerivedNumbers of the whole effect, when <paramref name="root"/> is only the part of it that a
    /// placed effect is (#377).</param>
    public static WorldFieldTable Extract(GraphSnapshot root, IReadOnlyDictionary<Guid, int>? numbers = null)
    {
        var container = GraphLayers.Find(root, GraphLayer.Field);
        var locals = LocalFieldScopes.Build(root, "Root").DepthFirst().Where(scope => scope.Container?.ChildGraph is not null).ToArray();
        if (container is null && locals.Length == 0) return Empty;
        var effectTags = container is null ? [] : Normalize(GraphLayers.ReadTags(container), "the effect");
        var fields = new List<WorldFieldDefinition>();
        var depths = new List<SceneDepthDefinition>();
        var derived = 0;
        var fluids = ReadFluids(root, locals, container?.ChildGraph);
        if (container?.ChildGraph is { } worldGraph) ReadGraph(worldGraph, fields, depths, ref derived, null, numbers, fluids);
        // Local Fields (#120) follow the World Field rows, scope by scope (root first, depth first).
        foreach (var scope in locals) ReadGraph(scope.Container!.ChildGraph!, fields, depths, ref derived, scope, numbers, fluids);
        ResolveGatherSources(root, fields);
        if (fields.Count > 256) throw new InvalidDataException("An effect has at most 256 Fields (World and Local together)." + LimitRegistry.Cite("fields-per-effect"));
        return new WorldFieldTable(effectTags, fields) { SceneDepths = depths };
    }

    // One Field graph (the World Field graph, or a scope's Local Field graph when local is set) appended to the rows.
    private static void ReadGraph(GraphSnapshot graph, List<WorldFieldDefinition> fields, List<SceneDepthDefinition> depths,
        ref int derived, LocalFieldScope? local, IReadOnlyDictionary<Guid, int>? numbers, IReadOnlySet<Guid> fluids)
    {
        var rows = new Dictionary<Guid, int>();
        foreach (var node in graph.Nodes)
        {
            if (local is not null && IsFieldKind(node.Kind.Value) && !IsLocalKind(node.Kind.Value))
                throw new InvalidDataException($"'{node.Name}' cannot be used in a Local Field graph ({local.Name}). Local Fields are Primitive, Procedural, Composite, Carry, SDF, Derived, Line Velocity and Particle Fields.");
            if (local is not null && IsFluid(node.Kind.Value))
            {
                if (!fluids.Contains(node.Id)) continue;
                var fluidName = node.Name.Trim();
                if (fields.Any(field => field.Name == fluidName) || depths.Any(depth => depth.Name == fluidName))
                    throw new InvalidDataException($"A fluid and another Field, or two fluids, that are read as Fields are named '{fluidName}'. Rename one of them.");
                rows[node.Id] = fields.Count;
                fields.Add(Localize(WithLive(FluidRow(node, fluidName), node), node, local));
                continue;
            }
            if (node.Kind.Value is CompositeKind or CarryKind or ProceduralKind or DerivedKind or LineVelocityKind or SimulationKind or SdfKind or GatherKind)
            {
                var kindName = Text(node, "fieldName").Trim();
                if (kindName.Length == 0) throw new InvalidDataException($"Field node '{node.Name}' needs a Field name.");
                if (fields.Any(field => field.Name == kindName) || depths.Any(depth => depth.Name == kindName))
                    throw new InvalidDataException($"Two Field nodes are named '{kindName}'. Field names must be unique.");
                rows[node.Id] = fields.Count;
                fields.Add(Localize(WithLive(ReadKind(node, kindName, ReadsLines(node.Kind.Value) ? DerivedNumber(node, ref derived, numbers) : -1), node), node, local));
                continue;
            }
            if (node.Kind.Value == "WorldFieldSceneDepth")
            {
                var depthName = Text(node, "fieldName").Trim();
                if (depthName.Length == 0) throw new InvalidDataException($"Field node '{node.Name}' needs a Field name.");
                if (fields.Any(field => field.Name == depthName) || depths.Any(depth => depth.Name == depthName))
                    throw new InvalidDataException($"Two Field nodes are named '{depthName}'. Field names must be unique.");
                var thickness = Number(node, "thickness", 0.5);
                if (!(thickness > 0) || !double.IsFinite(thickness) || thickness > 1e6)
                    throw new InvalidDataException($"Scene Depth '{depthName}' Thickness must be positive.");
                depths.Add(new SceneDepthDefinition(depthName, thickness));
                continue;
            }
            var kind = node.Kind.Value switch
            {
                "WorldFieldCollectParticles" => WorldFieldKind.CollectParticles,
                "WorldFieldPublishAttractor" => WorldFieldKind.PublishAttractor,
                "WorldFieldCollectFields" => WorldFieldKind.CollectFields,
                "WorldFieldCollectExternal" => WorldFieldKind.CollectExternal,
                "WorldFieldCollectFluids" => WorldFieldKind.CollectFluids,
                _ => (WorldFieldKind)0
            };
            if (kind == 0) continue;
            var name = Text(node, "fieldName").Trim();
            if (name.Length == 0) throw new InvalidDataException($"Field node '{node.Name}' needs a Field name.");
            if (fields.Any(field => field.Name == name) || depths.Any(depth => depth.Name == name)) throw new InvalidDataException($"Two Field nodes are named '{name}'. Field names must be unique.");
            // A Local Field never publishes: tags a pasted node still carries are ignored (the Local Field graph hides them).
            // #202: a Local Collect Libera Particles keeps its query tags (this effect's own tagged sources).
            var tags = local is not null && kind != WorldFieldKind.CollectParticles ? [] : Normalize(GraphLayers.ReadTags(node), $"Field '{name}'");
            var mode = (int)Number(node, "queryMode", 0);
            if (mode is < 0 or > 2) throw new InvalidDataException($"Field '{name}' Match must be 0 (any), 1 (all) or 2 (none).");
            if (kind != WorldFieldKind.PublishAttractor && tags.Count == 0 && mode != 2)
                throw new InvalidDataException($"Field '{name}' collects by tag; choose at least one tag.");
            var radius = Number(node, "radius", kind == WorldFieldKind.PublishAttractor ? 10 : 1);
            if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"Field '{name}' Radius must be positive.");
            var strength = Number(node, "strength", 1);
            if (!double.IsFinite(strength)) throw new InvalidDataException($"Field '{name}' Strength must be finite.");
            var max = Number(node, "maxSources", kind switch
            {
                WorldFieldKind.CollectFields or WorldFieldKind.CollectExternal => 64,
                WorldFieldKind.CollectFluids => 4,
                _ => 4096
            });
            if (max is < 1 or > 1_000_000 || Math.Truncate(max) != max)
                throw new InvalidDataException($"Field '{name}' maximum must be a whole number from 1 to 1000000.");
            if (kind == WorldFieldKind.CollectFluids && max > MaxFluids)
                throw new InvalidDataException($"Field '{name}' Max fluids must be 1 to {MaxFluids}.");
            var offset = Vector(node, "offset");
            var shape = (int)Number(node, "shape", 0);
            if (shape is < 0 or > 1 || (shape == 1 && kind != WorldFieldKind.CollectParticles))
                throw new InvalidDataException($"Field '{name}' Shape must be 0 (points) or 1 (ribbon, Collect Libera Particles only).");
            var memory = kind == WorldFieldKind.CollectParticles && Bool(node, "memory", false);
            var forget = Number(node, "forget", 0.5);
            if (memory && (!double.IsFinite(forget) || forget is < 0 or > 1e6))
                throw new InvalidDataException($"Field '{name}' Forget after must be 0 to 1000000 seconds.");
            var publish = kind == WorldFieldKind.PublishAttractor;
            var publishShape = publish ? Choice(node, "coreShape", 2, name, "Shape must be 0 (sphere), 1 (box) or 2 (capsule)") : 0;
            var extent = publish && publishShape != 0 ? Vector(node, "extent", (0.5, 0.5, 0.5)) : (0.5, 0.5, 0.5);
            if (extent.Item1 < 0 || extent.Item2 < 0 || extent.Item3 < 0 || Math.Max(extent.Item1, Math.Max(extent.Item2, extent.Item3)) > 1e6)
                throw new InvalidDataException($"Field '{name}' Half size must be 0 to 1000000.");
            var shell = publish ? Number(node, "shell", 0) : 0;
            if (!double.IsFinite(shell) || shell < 0 || shell > 1e6) throw new InvalidDataException($"Field '{name}' Shell must be 0 to 1000000 metres.");
            var growth = publish ? Number(node, "growth", 0) : 0;
            if (!double.IsFinite(growth) || Math.Abs(growth) > 1e6) throw new InvalidDataException($"Field '{name}' Growth must be -1000000 to 1000000 metres a second.");
            var delay = publish ? Number(node, "delay", 0) : 0;
            if (!double.IsFinite(delay) || delay is < 0 or > 1e6) throw new InvalidDataException($"Field '{name}' Delay must be 0 to 1000000 seconds.");
            var forceMode = publish ? Choice(node, "forceMode", 2, name, "Push must be 0 (toward the center), 1 (along Direction) or 2 (swirl)") : 0;
            // #100 (actor-field.md): Collect External Shapes pushes Out (force mode 0) or Around the shape's axis (2, Vortex).
            if (kind == WorldFieldKind.CollectExternal && Choice(node, "push", 1, name, "Push must be 0 (out) or 1 (around)") == 1)
                forceMode = (int)WorldFieldForceMode.Vortex;
            var direction = publish && forceMode != 0 ? Vector(node, "direction", (1, 0, 0)) : (1, 0, 0);
            if (forceMode != 0 && direction is (0, 0, 0)) throw new InvalidDataException($"Field '{name}' Direction must not be zero.");
            var timeShape = publish ? Choice(node, "timeShape", 2, name, "Time must be 0 (always), 1 (burst) or 2 (fade)") : 0;
            var duration = timeShape != 0 ? Number(node, "duration", 1) : 1;
            if (!(duration > 0) || duration > 1e6) throw new InvalidDataException($"Field '{name}' Duration must be more than 0 seconds.");
            var linger = publish ? Number(node, "linger", 0) : 0;
            if (!double.IsFinite(linger) || linger is < 0 or > 1e6) throw new InvalidDataException($"Field '{name}' Linger must be 0 to 1000000 seconds.");
            var combine = kind is WorldFieldKind.CollectFields or WorldFieldKind.CollectExternal
                ? Choice(node, "combine", 2, name, "Combine must be 0 (add), 1 (strongest) or 2 (weakest)") : 0;
            if (local is not null && (Bool(node, "physics", false) || linger > 0 || IsWired(node, "linger")))
                throw new InvalidDataException($"Local Field '{name}' stays inside the effect: turn off Physics and set Linger to 0 (they write to the world). Use a World Field for that.");
            rows[node.Id] = fields.Count;
            fields.Add(Localize(WithLive(new WorldFieldDefinition(name, kind, (LiberaTagQueryMode)mode,
                publish ? tags : [], publish ? [] : tags,
                radius, strength, kind != WorldFieldKind.CollectExternal && Bool(node, "excludeSelf", true), (uint)max, offset, (WorldFieldShape)shape,
                memory, memory ? forget : 0.5)
            {
                PublishShape = (WorldFieldPublishShape)publishShape, Extent = extent, ForceMode = (WorldFieldForceMode)forceMode,
                Direction = direction, TimeShape = (WorldFieldTimeShape)timeShape, Duration = duration,
                Combine = (WorldFieldCombine)combine, Physics = publish && Bool(node, "physics", false), Linger = linger,
                Shell = shell, Growth = growth, Delay = delay
            }, node), node, local));
        }
        ResolveWires(graph, fields, rows);
    }

    // Tags an effect-graph particle system publishes: effect tags ∪ its own. Only a system with
    // Write to World Field on publishes; any other has no tags, so no Collect Libera Particles sees it.
    // A system a Derived Field draws its ribbon from also carries that Field's internal tag, and a fluid that of its own row.
    public IReadOnlyList<string> SystemTags(GraphNodeSnapshot system)
    {
        var tags = !WritesToWorldField(system) ? [] :
            EffectTags.Concat(Normalize(GraphLayers.ReadTags(system), $"CPU Particle '{system.Name}'"))
                .Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).Take(GraphLayers.MaxTags).ToArray();
        var derived = Fields.Where(field => field.DerivedSystem == system.Name || field.Gather?.System == system.Name || field.Fluid == system.Id)
            .SelectMany(field => field.QueryTags).ToArray();
        return derived.Length == 0 ? tags : derived.Concat(tags).Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
    }

    /// <summary>#377: whether a particle system or fluid in the graph, at any depth, has tags of this table.</summary>
    internal bool HasTaggedSystem(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind.Value == "CpuParticle" || node.KindDomain == "GpuParticle" ? SystemTags(node).Count > 0 : node.ChildGraph is { } child && HasTaggedSystem(child));

    public const string WriteParameter = "fieldWrite";

    public static bool WritesToWorldField(GraphNodeSnapshot system) =>
        system.Parameters?.FirstOrDefault(parameter => parameter.Id == WriteParameter)?.Value.ValueKind == JsonValueKind.True;

    public static void WriteTags(BinaryWriter writer, IReadOnlyList<string> tags)
    {
        writer.Write((uint)tags.Count);
        foreach (var tag in tags)
        {
            var bytes = Encoding.UTF8.GetBytes(tag);
            writer.Write((uint)bytes.Length);
            writer.Write(bytes);
        }
    }

    public void WriteFields(BinaryWriter writer)
    {
        writer.Write((uint)Fields.Count);
        foreach (var field in Fields)
        {
            writer.Write((byte)field.Kind);
            writer.Write((byte)field.Mode);
            WriteTags(writer, field.PublishTags);
            WriteTags(writer, field.QueryTags);
            writer.Write(field.Radius);
            writer.Write(field.Strength);
            writer.Write(field.ExcludeSelf ? (byte)1 : (byte)0);
            writer.Write((byte)field.Shape);
            writer.Write(field.MaxSources);
            writer.Write(field.Offset.X);
            writer.Write(field.Offset.Y);
            writer.Write(field.Offset.Z);
            writer.Write(field.Memory ? (byte)1 : (byte)0);
            writer.Write(field.Forget);
            // Flags (bit 0: GPU particles read this Field).
            writer.Write(field.Gpu ? (byte)1 : (byte)0);
            // Published Field (§4.6) and the readers' combine.
            writer.Write((byte)field.PublishShape);
            writer.Write(field.Extent.X);
            writer.Write(field.Extent.Y);
            writer.Write(field.Extent.Z);
            writer.Write((byte)field.ForceMode);
            writer.Write(field.Direction.X);
            writer.Write(field.Direction.Y);
            writer.Write(field.Direction.Z);
            writer.Write((byte)field.TimeShape);
            writer.Write(field.Duration);
            writer.Write((byte)field.Combine);
            writer.Write(field.Physics ? (byte)1 : (byte)0);
            writer.Write(field.Linger);
            // Primitive Field shell, growth and delay.
            writer.Write(field.Shell);
            writer.Write(field.Growth);
            writer.Write(field.Delay);
            WriteKind(writer, field);
            WriteLive(writer, field);
        }
    }

    private static IReadOnlyList<string> Normalize(IReadOnlyList<string> tags, string owner)
    {
        foreach (var tag in tags)
            if (LiberaTag.Error(tag) is { } error) throw new InvalidDataException($"{owner}: {error}");
        return tags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
    }

    private static JsonElement? Value(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;

    private static string Text(GraphNodeSnapshot node, string id) =>
        Value(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    private static double Number(GraphNodeSnapshot node, string id, double fallback) =>
        Value(node, id) is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : fallback;

    private static bool Bool(GraphNodeSnapshot node, string id, bool fallback) =>
        Value(node, id) is { ValueKind: JsonValueKind.True or JsonValueKind.False } value ? value.GetBoolean() : fallback;

    private static int Choice(GraphNodeSnapshot node, string id, int last, string name, string message)
    {
        var value = Number(node, id, 0);
        if (value < 0 || value > last || Math.Truncate(value) != value) throw new InvalidDataException($"Field '{name}' {message}.");
        return (int)value;
    }

    private static (double, double, double) Vector(GraphNodeSnapshot node, string id, (double, double, double) fallback = default)
    {
        if (Value(node, id) is not { ValueKind: JsonValueKind.Array } value) return fallback;
        var items = value.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray();
        if (items.Length != 3 || items.Any(item => !double.IsFinite(item)))
            throw new InvalidDataException($"Field node '{node.Name}' {id} must be three finite numbers.");
        return (items[0], items[1], items[2]);
    }
}
