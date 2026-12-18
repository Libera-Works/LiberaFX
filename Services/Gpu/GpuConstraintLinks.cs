using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #193 stage C (docs/design/constraint-domain.md): a GPU Constraint Solver takes its links from Topology. The ◆ names its
/// settings pick (Stretch, and optionally Bend) are built over the system's own particles as extra publish-only topology
/// draws marked <see cref="GpuTopologyDraw.Links"/>: the engine builds each with the identify bit, then GpuConstraint's
/// Reset / Gather / Link kernels turn the built segments into the particles' link slots for the next step (the CPU's
/// one-step delay). A merged topology builds one draw a branch.
/// </summary>
public static class GpuConstraintLinks
{
    /// <summary>
    /// Compile-time only: one parameter a link route, "liberafxConstraintLinks.{stretch|bend}.{index}", its value the
    /// route's JSON (the same text, and limit, as a lowered Ribbon renderer's route).
    /// </summary>
    public const string ParameterPrefix = "liberafxConstraintLinks.";
    /// <summary>The most branches one link topology merges (each is a topology draw; a system has at most 8).</summary>
    public const int MaximumBranches = 8;

    private sealed record Pending(string Route, bool Bend);

    /// <summary>
    /// Before the layers are stripped: records on each GPU particle node with a Constraint Solver the routes of its link
    /// topologies, checked to join this system's particles with a pair rule (Spawnable Groups bind their own scope).
    /// </summary>
    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table) => BindScope(graph, graph, table);

    private static GraphSnapshot BindScope(GraphSnapshot root, GraphSnapshot graph, PointSetTable table)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (GpuPointSetSources.IsGpuSystem(node) && !GpuParticleEditorService.IsFluid(node.Kind) &&
                GpuParticleEditorService.ReadState(node).Program.Constraints is { } settings)
            {
                changed = true;
                var links = Routes(root, node, settings.StretchTopology, false, table)
                    .Concat(settings.BendTopology.Trim().Length == 0 ? [] : Routes(root, node, settings.BendTopology, true, table)).ToArray();
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(parameter => !parameter.Id.StartsWith(ParameterPrefix, StringComparison.Ordinal))
                        .Concat(links.Select((link, index) => new NodeParameterSnapshot($"{ParameterPrefix}{(link.Bend ? "bend" : "stretch")}.{index}", "string",
                            JsonSerializer.SerializeToElement(link.Route)))).ToArray()
                };
            }
            if (node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind) && node.Kind != GraphLayers.LocalFieldKind)
            {
                var bound = node.Kind == GraphNodeKind.SpawnableGroup ? BindScope(child, child, table) : BindScope(root, child, table);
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

    private static IEnumerable<Pending> Routes(GraphSnapshot root, GraphNodeSnapshot system, string topology, bool bend, PointSetTable table)
    {
        var name = topology.Trim();
        var role = bend ? "Bend" : "Stretch";
        var branches = TopologyLayer.BranchCount(root, name);
        if (branches == 0)
            throw new InvalidDataException($"GPU particle '{system.Name}' Constraint Solver {role} links: there is no topology ◆ {name}. Pick one from this particle's Topology Graph.");
        if (branches > MaximumBranches)
            throw new InvalidDataException($"GPU particle '{system.Name}' Constraint Solver {role} links: ◆ {name} merges {branches} branches; a GPU solver takes at most {MaximumBranches}.");
        for (var branch = 0; branch < branches; branch++)
        {
            var route = TopologyLayer.PointSetRoute(root, name, $"{system.Name} {role} links", table, branch);
            if (!route.Gpu || route.System != system.Id)
                throw new InvalidDataException($"GPU particle '{system.Name}' Constraint Solver {role} links: ◆ {name} joins other points. Pick a topology whose Source is this particle.");
            if (route.Rule is "trail" or "radial")
                throw new InvalidDataException($"GPU particle '{system.Name}' Constraint Solver {role} links: ◆ {name} uses a {(route.Rule == "trail" ? "Trail" : "Radial")}, which joins no particle pairs. Use Chain, Spatial, Shortest Path, Propagation or Custom Topology.");
            yield return new Pending(route.Encode(), bend);
        }
    }

    private static Pending[]? Read(GraphNodeSnapshot node)
    {
        var links = (node.Parameters ?? []).Where(parameter => parameter.Id.StartsWith(ParameterPrefix, StringComparison.Ordinal) &&
                parameter.Value.ValueKind == JsonValueKind.String)
            .Select(parameter => (Index: int.Parse(parameter.Id[(parameter.Id.LastIndexOf('.') + 1)..], System.Globalization.CultureInfo.InvariantCulture),
                Link: new Pending(parameter.Value.GetString()!, parameter.Id.StartsWith(ParameterPrefix + "bend.", StringComparison.Ordinal))))
            .OrderBy(item => item.Index).Select(item => item.Link).ToArray();
        return links.Length == 0 ? null : links;
    }

    private static TopologyLayer.ParticleRoute Decode(Pending item) =>
        JsonSerializer.Deserialize<TopologyLayer.ParticleRoute>(item.Route, new JsonSerializerOptions(JsonSerializerDefaults.Web))!;

    /// <summary>The program's topology draws with its link draws appended; null when it has no Constraint Solver.</summary>
    public static IReadOnlyList<GpuTopologyDraw>? Deliver(GraphNodeSnapshot node, IReadOnlyList<GpuTopologyDraw>? draws)
    {
        if (Read(node) is not { Length: > 0 } pending) return null;
        var all = (draws ?? []).ToList();
        foreach (var (item, index) in pending.Select((item, index) => (item, index)))
        {
            if (all.Count >= 8)
                throw new InvalidDataException($"GPU node '{node.Name}' supports at most 8 Ribbon renderers, Topology Points and Constraint link topologies of its particles." + LimitRegistry.Cite("gpu-ribbon-draws"));
            all.Add(LinkDraw(node.Id, index, Decode(item), item.Bend));
        }
        return all;
    }

    /// <summary>
    /// A topology built only for the solver: the rule of the route without its Filter (links are the rule's pairs,
    /// recorded before the Filter cuts strips), one subdivision, never drawn.
    /// </summary>
    private static GpuTopologyDraw LinkDraw(Guid system, int index, TopologyLayer.ParticleRoute route, bool bend) =>
        new(LinkDrawId(system, index), route.Rule, route.TrailPoints, route.MaxAge, route.MaxSegment, route.TailWidth, route.TailAlpha,
            route.MinDistance, 1, [route.CenterX, route.CenterY, route.CenterZ],
            1, [1, 1, 1, 1], true, false, [0, 1, 0], 0, [1, 0, 0, 0], false, 1)
        {
            Radius = route.Radius, MaxNeighbors = route.MaxNeighbors, MaxDistance = route.MaxDistance, Metric = route.Metric,
            Falloff = route.Falloff, Aggregate = route.Aggregate,
            Passes = route.Rule == "shortestPath" ? TopologyLayer.GpuShortestPathPasses : route.Passes,
            BlendWeight = route.BlendWeight, IncludeSelf = route.IncludeSelf,
            Custom = route.GpuProgram,
            PublishOnly = true,
            Links = bend ? 2 : 1
        };

    private static Guid LinkDrawId(Guid system, int index) =>
        new(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes($"LiberaFx.ConstraintLinks.v1:{system:D}:{index}")).AsSpan(0, 16), true);

    /// <summary>GPU memory the link draws keep (their topology buffers) and the solver's Links buffer.</summary>
    public static ulong OwnedBytes(GraphNodeSnapshot node, uint capacity)
    {
        if (Read(node) is not { Length: > 0 } pending) return 0;
        var bytes = (ulong)(LiberaFx.Converter.Gpu.GpuConstraints.LinkHeaderWords + LiberaFx.Converter.Gpu.GpuConstraints.LinkWordsPerParticle * (long)capacity) * 4;
        foreach (var item in pending) bytes += GpuProgramDeliveryService.GpuTopologyBytes(Decode(item) with { FilterLength = 0 }, capacity);
        return bytes;
    }
}
