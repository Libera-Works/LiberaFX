using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// GPU particles and GPU topologies as Point Set sources (#140). Particle Points name a CPU or GPU particle system of
/// the scope; Topology Points name a topology built by CPU or GPU particles. GPU readers read the published points on
/// the GPU (the previous frame); CPU readers get them through an asynchronous readback (2-3 frames late), only when
/// something on the CPU reads the set.
/// </summary>
public static class GpuPointSetSources
{
    /// <summary>The most points (and segments) one GPU source publishes (limit gpu-point-set-points).</summary>
    public const int MaximumPoints = 65536;
    public const int MaximumPublishes = 8;
    /// <summary>#193: the most broken links of one GPU Constraint that reach a Point Set in a frame (limit event-points-per-frame).</summary>
    public const int MaximumBrokenLinks = 4096;
    /// <summary>Async readback arrives this many frames after the snapshot (a ring of three, like Particle Field).</summary>
    public const int MinimumLatencyFrames = GpuParticleFieldBinding.MinimumLatencyFrames, MaximumLatencyFrames = GpuParticleFieldBinding.MaximumLatencyFrames;
    /// <summary>Compile-time only: the Point Sets a GPU particle node publishes, as JSON text.</summary>
    public const string ParameterId = "liberafxPointSetPublishes";

    private sealed record Pending(int Set, string? Route, int Events = 0, double Amount = 0, double FromSpeed = 0, bool Velocity = false, string? EventName = null, string? SetName = null);

    /// <summary>Region words of a source (Core gpu_point_set::regionWords).</summary>
    public static long RegionWords(int points, int primitives, int userColumns = 0) => 8 + (18L + 4 * userColumns) * points + 4L * primitives;
    private static int UserColumns(int events, bool velocity) => events == PointSetTable.BrokenEvents ? 2 : velocity ? 1 : 0;
    /// <summary>The copies a publish walks, in capacities (Core gpu_point_set::publishCopies).</summary>
    private static int Copies(int events) => events == PointSetTable.BrokenEvents ? 10 : events != 0 ? 2 : 1;
    /// <summary>The points a system's particles, events or broken links fill at most.</summary>
    private static int PointsOf(uint capacity, int events) =>
        (int)(events == PointSetTable.BrokenEvents ? Math.Min(capacity * 8L, MaximumBrokenLinks) : Math.Min(capacity, (uint)MaximumPoints));
    /// <summary>Scratch words after the region in the engine's snapshot (Core gpu_point_set::scratchWords).</summary>
    public static long ScratchWords(int slots, int segments) => 2L * Chunks(slots) + 4L * Chunks(segments) + 4;
    private static long Chunks(int elements) => (elements + 63L) / 64;

    /// <summary>
    /// Worst-case points of a GPU topology, with those of Interpolate (the engines' point and segment buffers; Core
    /// TopologyDraw::pointCapacity).
    /// </summary>
    public static int TopologyPointCapacity(TopologyLayer.ParticleRoute route, int capacity)
    {
        var points = (long)capacity * (route.Rule switch
        {
            "trail" => route.TrailPoints + 1,
            "radial" or "shortestPath" or "custom" => 2,
            "spatial" or "propagation" => 2L * route.MaxNeighbors,
            "surfaceEdges" => 6, // a closed surface has three edges a corner
            _ => 1
        }) * route.Subdivisions;
        return (int)Math.Max(2, Math.Min(points, int.MaxValue));
    }

    /// <summary>The CPU or GPU particle system named <paramref name="name"/> in a scope (CPU and GPU may not share it).</summary>
    public static GraphNodeSnapshot ParticleSource(GraphSnapshot scope, string name, string pointSet)
    {
        var matches = WorldFieldTable.ScopeParticleSystems(scope).Where(node => node.Name == name).Take(2).ToArray();
        return matches.Length switch
        {
            1 => matches[0],
            0 => throw new InvalidDataException($"Point Set '{pointSet}' reads the particles of '{name}', which is not a particle system of this effect."),
            _ => throw new InvalidDataException($"Point Set '{pointSet}': more than one particle system is named '{name}'. Rename one.")
        };
    }

    /// <summary>The particle system with node id <paramref name="id"/> in a scope.</summary>
    public static GraphNodeSnapshot ParticleSourceById(GraphSnapshot scope, Guid id, string pointSet) =>
        WorldFieldTable.ScopeParticleSystems(scope).FirstOrDefault(node => node.Id == id)
        ?? throw new InvalidDataException($"Point Set '{pointSet}': its topology reads a particle system of another scope. Put Topology Points next to that system.");

    /// <summary>#399: the Fluid 3D cards with water of a scope, in its own graph and in its Local Field graph.</summary>
    public static IEnumerable<GraphNodeSnapshot> ScopeWaters(GraphSnapshot scope) => scope.Nodes.SelectMany(node =>
        GpuParticleEditorService.IsFluid3D(node.Kind) ? GpuParticleEditorService.ReadState(node).Fluid3D?.Model == Fluid3DModel.Water ? [node] : []
        : node.ChildGraph is { } child && (node.Kind == GraphLayers.LocalFieldKind || node.Kind == GraphNodeKind.GraphGroup) ? ScopeWaters(child)
        : Enumerable.Empty<GraphNodeSnapshot>());

    /// <summary>#399: the water whose spray <paramref name="set"/> holds.</summary>
    public static GraphNodeSnapshot SpraySource(GraphSnapshot scope, PointSetDefinition set)
    {
        var name = set.ParticleSystem!;
        return ScopeWaters(scope).Where(node => node.Name == name).Take(2).ToArray() switch
        {
            [var water] => water,
            [] when GroupWith(scope, group => ScopeWaters(group).Any(node => node.Name == name)) is { } group =>
                throw new InvalidDataException($"Point Set '{set.Name}' reads the spray of '{name}', which is inside the Spawnable Group '{group}'. Water in a group throws no spray yet. Move the Fluid 3D and the particles that read '{set.Name}' out of the group."),
            [] => throw new InvalidDataException($"Point Set '{set.Name}' reads the spray of '{name}', which is not a Fluid 3D with water of this effect."),
            _ => throw new InvalidDataException($"Point Set '{set.Name}': more than one Fluid 3D is named '{name}'. Rename one.")
        };
    }

    /// <summary>The Spawnable Groups of a scope, not the groups inside them.</summary>
    private static IEnumerable<GraphNodeSnapshot> ScopeGroups(GraphSnapshot scope) => scope.Nodes.SelectMany(node =>
        node.ChildGraph is not { } child ? [] : node.Kind == GraphNodeKind.SpawnableGroup ? [node] : node.Kind == GraphNodeKind.GraphGroup ? ScopeGroups(child)
        : Enumerable.Empty<GraphNodeSnapshot>());

    /// <summary>The name of the first Spawnable Group in <paramref name="scope"/>, at any depth, whose own scope <paramref name="has"/> it; or null.</summary>
    public static string? GroupWith(GraphSnapshot scope, Func<GraphSnapshot, bool> has) =>
        ScopeGroups(scope).Select(group => has(group.ChildGraph!) ? group.Name : GroupWith(group.ChildGraph!, has)).FirstOrDefault(name => name is not null);

    /// <summary>Whether a GPU system or a water of this scope itself makes the Event Points of <paramref name="set"/>.</summary>
    public static bool MakesEvents(GraphSnapshot scope, PointSetDefinition set) => set.Events != 0 && set.ParticleSystem is { } name &&
        (set.Spray is not null ? ScopeWaters(scope) : WorldFieldTable.ScopeParticleSystems(scope).Where(IsGpuSystem)).Any(node => node.Name == name);

    /// <summary>The sets with GPU Event Points, by name, wherever their source is: in the effect or in one of its Spawnable Groups.</summary>
    public static HashSet<string> GpuEventSets(GraphSnapshot effect, PointSetTable table) =>
        table.Sets.Where(set => MakesEvents(effect, set) || GroupWith(effect, scope => MakesEvents(scope, set)) is not null)
            .Select(set => set.Name).ToHashSet(StringComparer.Ordinal);

    /// <summary>The points of a water in a frame at most: one for each block of 4 x 4 x 4 cells (Core gpu::fluid3DEventPoints).</summary>
    public static int SprayPoints(Fluid3DSettings water) => (int)((water.Width + 3) / 4 * ((water.Height + 3) / 4) * ((water.Depth + 3) / 4));

    /// <summary>#399: what a Fluid 3D's surface gives to Point Sets; null when nothing reads it.</summary>
    public static IReadOnlyList<GpuFluidSurfaceEvents>? DeliverSpray(GraphNodeSnapshot fluid, Fluid3DSettings settings) =>
        Read(fluid) is { Length: > 0 } pending
            ? pending.Select(item => new GpuFluidSurfaceEvents(item.Set, SprayPoints(settings), item.Amount, item.FromSpeed)).ToArray() : null;

    /// <summary>GPU memory of a water's surface events: the records and the snapshot. Never read back.</summary>
    public static ulong SprayBytes(GraphNodeSnapshot fluid, Fluid3DSettings settings)
    {
        var points = SprayPoints(settings);
        return (ulong)(Read(fluid)?.Length ?? 0) * ((ulong)points * GpuParticleLayout.FullBytes + (ulong)(RegionWords(points, 0) + ScratchWords(points, 0)) * 4);
    }

    public static bool IsGpuSystem(GraphNodeSnapshot node) => node.KindDomain == "GpuParticle";

    /// <summary>The region's point capacity for a GPU particle system (its broken links with <paramref name="events"/> 4).</summary>
    public static int ParticlePoints(GraphNodeSnapshot system, int events = 0) => PointsOf(GpuParticleEditorService.ReadState(system).Program.Capacity, events);

    /// <summary>Rejects Point Set Weight and Point Attributes on a GPU source: Core runs them on the CPU copy only.</summary>
    public static void RequireNoCpuRules(PointSetDefinition set)
    {
        if (set.Weighting is not null)
            throw new InvalidDataException($"Point Set '{set.Name}' comes from {(set.Spray is null ? "GPU particles" : "a fluid on the GPU")}: Point Set Weight runs on the CPU and is not available here. Remove it, or weigh in the reader.");
        if (set.AttributeRule is not null)
            throw new InvalidDataException($"Point Set '{set.Name}' comes from {(set.Spray is null ? "GPU particles" : "a fluid on the GPU")}: Point Attributes run on the CPU and are not available here. Remove the card, or compute the value in the reader.");
        if (set.Sort is not null)
            throw new InvalidDataException($"Point Set '{set.Name}' comes from {(set.Spray is null ? "GPU particles" : "a fluid on the GPU")}: Sort Points runs on the CPU and is not available here. Remove the card.");
        if (set.MergeDistance > 0)
            throw new InvalidDataException($"Point Set '{set.Name}' comes from {(set.Spray is null ? "GPU particles" : "a fluid on the GPU")}: Merge Distance runs on the CPU and is not available here. Set it to 0; to have the points farther apart, make fewer of them at the source{(set.Spray is null ? ", or use CPU particles" : "")}.");
    }

    /// <summary>
    /// Before the layers are stripped: records on each GPU particle node the Point Sets it publishes (its particles or a
    /// topology it builds), per scope (Spawnable Groups compile with the same table and their own systems).
    /// </summary>
    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table) =>
        table.Sets.Any(set => set.ParticleSystem is not null || set.TopologyRoute is { Gpu: true }) ? BindScope(graph, table, root: true) : graph;

    private static GraphSnapshot BindScope(GraphSnapshot scope, PointSetTable table, bool root = false)
    {
        var publishes = new Dictionary<Guid, List<Pending>>();
        for (var index = 0; index < table.Sets.Count; index++)
        {
            var set = table.Sets[index];
            GraphNodeSnapshot? source = null;
            string? route = null;
            // The water stands in the effect itself; a group beside it has none to give.
            if (set.Spray is not null) source = root ? SpraySource(scope, set) : null;
            else if (set.ParticleSystem is { } name)
            {
                var found = WorldFieldTable.ScopeParticleSystems(scope).Where(node => node.Name == name).Take(2).ToArray();
                if (found.Length == 1 && IsGpuSystem(found[0])) source = found[0];
            }
            else if (set.TopologyRoute is { Gpu: true } gpu)
            {
                source = WorldFieldTable.ScopeParticleSystems(scope).FirstOrDefault(node => node.Id == gpu.System);
                route = gpu.Encode();
            }
            if (source is null) continue;
            RequireNoCpuRules(set);
            if (!publishes.TryGetValue(source.Id, out var list)) publishes[source.Id] = list = [];
            list.Add(new Pending(index, route, set.Events, set.Spray?.Amount ?? 0, set.Spray?.FromSpeed ?? 0, set.VelocityColumn is not null, set.EventName, set.EventName is null ? null : set.Name));
            if (list.Count > MaximumPublishes)
                throw new InvalidDataException($"{(set.Spray is null ? "GPU particle" : "Fluid 3D")} '{source.Name}' publishes more than {MaximumPublishes} Point Sets.");
        }
        return Rewrite(scope, table, publishes);
    }

    private static GraphSnapshot Rewrite(GraphSnapshot graph, PointSetTable table, Dictionary<Guid, List<Pending>> publishes)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (publishes.TryGetValue(node.Id, out var list))
            {
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(parameter => parameter.Id != ParameterId)
                        .Append(new NodeParameterSnapshot(ParameterId, "string", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(list)))).ToArray()
                };
            }
            if (node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind) && node.Kind != GraphLayers.LocalFieldKind)
            {
                // A Spawnable Group is its own scope; graph groups belong to this one.
                var bound = node.Kind == GraphNodeKind.SpawnableGroup ? BindScope(child, table) : Rewrite(child, table, publishes);
                if (!ReferenceEquals(bound, child))
                {
                    changed = true;
                    return node with { ChildGraph = bound };
                }
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    /// <summary>The Event Points sets this system's particles write.</summary>
    internal static IEnumerable<int> EventSets(GraphNodeSnapshot node) =>
        (Read(node) ?? []).Where(item => item.Events != 0).Select(item => item.Set);

    private static Pending[]? Read(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } text
            ? JsonSerializer.Deserialize<Pending[]>(text.GetString() ?? "[]") : null;

    /// <summary>
    /// The program's pointSetPublishes and its topology draws with a publish-only draw appended for each published
    /// topology; null when it publishes nothing.
    /// </summary>
    public static (IReadOnlyList<GpuTopologyDraw>? Draws, IReadOnlyList<GpuPointSetPublish> Publishes)? Deliver(GraphNodeSnapshot node,
        IReadOnlyList<GpuTopologyDraw>? draws, uint capacity, IReadOnlyList<string> eventNames)
    {
        if (Read(node) is not { Length: > 0 } pending) return null;
        var allDraws = (draws ?? []).ToList();
        var entries = new List<GpuPointSetPublish>();
        foreach (var item in pending)
        {
            if (item.Route is null)
            {
                entries.Add(new GpuPointSetPublish(item.Set, -1, PointsOf(capacity, item.Events), 0)
                {
                    Events = item.Events, Values = item.Velocity ? [GpuPointSetPublish.VelocityValue] : null,
                    Names = item.EventName is null ? 0 : LiberaFx.Converter.Gpu.GpuEventNames.Mask(eventNames, item.EventName, item.SetName ?? "", node.Name)
                });
                continue;
            }
            var route = JsonSerializer.Deserialize<TopologyLayer.ParticleRoute>(item.Route, new JsonSerializerOptions(JsonSerializerDefaults.Web))!;
            if (allDraws.Count >= 8)
                throw new InvalidDataException($"GPU node '{node.Name}' supports at most 8 Ribbon renderers and Topology Points of its particles." + LimitRegistry.Cite("gpu-ribbon-draws"));
            allDraws.Add(PublishDraw(node.Id, item.Set, route));
            var slots = TopologyPointCapacity(route, (int)capacity);
            var kept = Math.Min(slots, MaximumPoints);
            entries.Add(new GpuPointSetPublish(item.Set, allDraws.Count - 1, kept, kept));
        }
        return (allDraws.Count == 0 ? null : allDraws, entries);
    }

    /// <summary>
    /// A topology built only to publish Topology Points: the rule of the route, the defaults of a Ribbon renderer (Width 1,
    /// no texture), never drawn. Engines build its points in effect units (width = the rule's width, no size scale).
    /// </summary>
    private static GpuTopologyDraw PublishDraw(Guid system, int set, TopologyLayer.ParticleRoute route) =>
        new(PublishDrawId(system, set), route.Rule, route.TrailPoints, route.MaxAge, route.MaxSegment, route.TailWidth, route.TailAlpha,
            route.MinDistance, route.Subdivisions, [route.CenterX, route.CenterY, route.CenterZ],
            1, [1, 1, 1, 1], true, false, [0, 1, 0], 0, [1, 0, 0, 0], 1)
        {
            Radius = route.Radius, MaxNeighbors = route.MaxNeighbors, MaxDistance = route.MaxDistance, Metric = route.Metric,
            Falloff = route.Falloff, Aggregate = route.Aggregate,
            Passes = route.Rule == "shortestPath" ? TopologyLayer.GpuShortestPathPasses : route.Passes,
            BlendWeight = route.BlendWeight, IncludeSelf = route.IncludeSelf, FilterLength = route.FilterLength,
            MaxLength = route.MaxLength, Curve = route.Curve,
            Custom = route.GpuProgram,
            PublishOnly = true
        };

    private static Guid PublishDrawId(Guid system, int set) =>
        new(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes($"LiberaFx.PointSetPublish.v1:{system:D}:{set}")).AsSpan(0, 16), true);

    /// <summary>GPU memory a node's publishes keep: each snapshot and, at most, its readback ring.</summary>
    public static ulong OwnedBytes(GraphNodeSnapshot node, uint capacity)
    {
        if (Read(node) is not { Length: > 0 } pending) return 0;
        ulong bytes = 0;
        foreach (var item in pending)
        {
            var topology = item.Route is null ? null : JsonSerializer.Deserialize<TopologyLayer.ParticleRoute>(item.Route, new JsonSerializerOptions(JsonSerializerDefaults.Web));
            var slots = topology is null ? checked((int)capacity * Copies(item.Events)) : TopologyPointCapacity(topology, (int)capacity);
            var points = topology is null ? PointsOf(capacity, item.Events) : Math.Min(slots, MaximumPoints);
            var region = RegionWords(points, topology is null ? 0 : points, UserColumns(item.Events, item.Velocity));
            bytes += (ulong)(region + ScratchWords(slots, topology is null ? 0 : slots) + region * MaximumLatencyFrames) * 4;
        }
        // #175: the system's Events buffer (two particle records per slot, ten with broken links) when an Event Points set reads it.
        if (pending.Where(item => item.Events != 0).Select(item => Copies(item.Events)).DefaultIfEmpty().Max() is > 0 and var copies)
            bytes += (ulong)capacity * (ulong)copies * GpuParticleLayout.FullBytes;
        return bytes;
    }

    /// <summary>
    /// What a Particle Points / Topology Points card's lag note says: not a GPU source (null), or a GPU source with the
    /// kilobytes one frame of readback moves when CPU readers exist (0 when only GPU particles read it).
    /// </summary>
    public static (bool ReadBack, double Kilobytes)? Lag(GraphSnapshot root, GraphNodeSnapshot source)
    {
        root = LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(root); // #562
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } attributes) return null;
        PointSetTable table;
        try { table = PointSetTable.Extract(root); }
        catch (InvalidDataException) { return null; }
        foreach (var output in attributes.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind))
        {
            if (PointSetTable.Source(attributes, output.Id)?.Source.Id != source.Id) continue;
            var name = output.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is { ValueKind: JsonValueKind.String } text
                ? text.GetString()?.Trim() ?? "" : "";
            var index = table.IndexOf(name);
            if (index < 0) return null;
            var set = table.Sets[index];
            int points, primitives;
            if (set.TopologyRoute is { Gpu: true } route)
            {
                var system = WorldFieldTable.ScopeParticleSystems(root).FirstOrDefault(node => node.Id == route.System);
                if (system is null) return null;
                var slots = TopologyPointCapacity(route, (int)GpuParticleEditorService.ReadState(system).Program.Capacity);
                points = primitives = Math.Min(slots, MaximumPoints);
            }
            else if (set.ParticleSystem is { } systemName && set.Events == 0 &&
                     WorldFieldTable.ScopeParticleSystems(root).Where(node => node.Name == systemName).Take(2).ToArray() is [{ } found] && IsGpuSystem(found))
            {
                points = ParticlePoints(found);
                primitives = 0;
            }
            else return null;
            var readBack = set.CpuRead;
            return (readBack, readBack ? Math.Round(RegionWords(points, primitives, UserColumns(set.Events, set.VelocityColumn is not null)) * 4 / 1024.0, 1) : 0);
        }
        return null;
    }

    /// <summary>
    /// Whether something on the CPU reads Point Set <paramref name="index"/> of <paramref name="sets"/>: World Field tags, a
    /// CPU particle system's or a host graph's (#534) Point Set node naming it, an Emission graph's Point Set Count, a Derived Field, Topology Points
    /// built from it, or a Topology graph that names it (a Topology Source of a Point Set).
    /// </summary>
    public static bool CpuReads(GraphSnapshot root, IReadOnlyList<PointSetDefinition> sets, int index)
    {
        var set = sets[index];
        if (set.Tags.Count > 0) return true;
        if (sets.Any(other => other.TopologyRoute?.PointSet == index)) return true;
        if (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph is { } topology && NamesAnywhere(topology, set.Name)) return true;
        return HostPointSetLowering.Names(root, set.Name) || CpuNamesSet(root, set.Name, insideCpu: false);
    }

    private static bool Names(GraphNodeSnapshot node, string name, params string[] ids) =>
        node.Parameters?.Any(parameter => ids.Contains(parameter.Id) &&
            parameter.Value is { ValueKind: JsonValueKind.String } value && value.GetString()?.Trim() == name) == true;

    private static bool NamesAnywhere(GraphSnapshot graph, string name) => graph.Nodes.Any(node =>
        (node.Parameters ?? []).Any(parameter => parameter.Value is { ValueKind: JsonValueKind.String } value && value.GetString()?.Trim() == name) ||
        node.ChildGraph is { } child && NamesAnywhere(child, name));

    // The events so far are left out: GpuEventSpawnLowering counts them on the GPU, or refuses.
    private static bool CountsPoints(GraphSnapshot graph, string name) => graph.Nodes.Any(node =>
        node.Kind.Value == "PointSetCount" && Names(node, name, "pointSet") && !Names(node, "events", "domain") ||
        node.ChildGraph is { } child && CountsPoints(child, name));

    private static bool CpuNamesSet(GraphSnapshot graph, string name, bool insideCpu)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsGpuSystem(node))
            {
                // GPU kernels read the published points on the GPU; the Emission of the system runs on the CPU (#534).
                if (ParticleEmission.Stage(node.ChildGraph)?.ChildGraph is { } emission && CountsPoints(emission, name)) return true;
                continue;
            }
            var cpu = insideCpu || node.Kind.Value == "CpuParticle";
            if (node.Kind.Value is "PointSetCount" or "WorldFieldDerived" && Names(node, name, "pointSet")) return true;
            if (cpu && Names(node, name, "pointSet", "fitTo")) return true;
            if (node.ChildGraph is { } child && CpuNamesSet(child, name, cpu)) return true;
        }
        return false;
    }
}
