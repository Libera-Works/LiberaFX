using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #290: how long the GPU particles at the effect root can outlive the end of emission (docs/design/game-api.md §6).
/// The CPU never reads how many are alive. An effect that ends by itself waits <paramref name="Seconds"/>, the children
/// of GPU events still to come included; Finish waits <paramref name="FinishSeconds"/>, the longest own life, because no
/// child is born after it. <paramref name="Unbounded"/> names the programs with no known longest lifetime, which neither
/// waits for; <paramref name="FinishKnown"/>: every own life is known.
/// </summary>
public sealed partial record GpuRootLifetime(double Seconds, IReadOnlyList<GpuRootLifetime.Program> Unbounded, double FinishSeconds, bool FinishKnown)
{
    public sealed record Program(Guid NodeId, string Name, bool Fluid);

    /// <summary>A child of a GPU event is born up to two frames after the event.</summary>
    private const double EventDelay = 0.1;

    /// <summary>A longer Lifetime is how a graph says "forever" (the glow trail sample uses 1,000,000 s).</summary>
    public const double Longest = 3600;

    /// <summary>
    /// Null: the scope has no GPU particles and no fluid. <paramref name="scope"/> is the effect root, as the converter
    /// lowered it. It works out every GPU program and throws when one cannot be lowered; the editor's hints ask
    /// <c>InEditor</c>. The editor's current graph comes without the layers: give <paramref name="document"/>, where its
    /// Attribute Graph is.
    /// </summary>
    /// <param name="instance">The scope is a Spawnable Group: its particles that stay (#465) go away with the instance, so
    /// they have no longest lifetime and nothing waits for them.</param>
    public static GpuRootLifetime? Of(GraphSnapshot scope, GraphSnapshot? document = null, bool instance = false) => Of(scope, document, node =>
    {
        var state = GpuParticleEditorService.ReadState(node);
        if (instance && ParticleStaySetting.Stays(node)) return 0;
        // #360: an edited graph still has the cards of the groups in its kernels.
        return state.IsFluid ? GpuLifetimeBound.Unknown : GpuLifetimeBound.Of(GpuKernelGroups.Expand(state, node.ChildGraph).Program,
            finishing: ParticleStaySetting.Stays(node)); // #465: how long they go on when the end lets go of them
    }, instance);

    private static GpuRootLifetime? Of(GraphSnapshot scope, GraphSnapshot? document, Func<GraphNodeSnapshot, double> ownLife, bool instance = false)
    {
        var nodes = GpuProgramDeliveryService.Containers(scope).ToArray();
        if (nodes.Length == 0) return null;
        var own = nodes.ToDictionary(node => node.Id, ownLife);
        var publishers = nodes.SelectMany(node => GpuPointSetSources.EventSets(node).Select(set => (Set: set, node.Id))).ToLookup(item => item.Set, item => item.Id);
        var edited = EditedEventSystems(document ?? scope);
        var parents = nodes.ToDictionary(node => node.Id, node => GpuEventSpawnLowering.Read(node) is { } spawn
            ? publishers[spawn.Set].ToArray() : EditedParents(node, nodes, edited));

        // The last child is born at the end of the last parent. A system that (indirectly) spawns itself never ends.
        double Life(Guid id, HashSet<Guid> path)
        {
            if (parents[id] is not { } from) return own[id];
            if (from.Length == 0 || !path.Add(id)) return GpuLifetimeBound.Unknown;
            var last = from.Max(parent => Life(parent, path));
            path.Remove(id);
            return last + EventDelay + own[id];
        }
        var lives = nodes.Select(node => (Node: node, Seconds: Life(node.Id, []) is var life && Known(life)
            ? life : GpuLifetimeBound.Unknown)).ToArray();
        static bool Known(double seconds) => seconds <= Longest * 1.001;
        return new(lives.Where(item => double.IsFinite(item.Seconds)).Select(item => item.Seconds).DefaultIfEmpty().Max(),
            lives.Where(item => !double.IsFinite(item.Seconds) || instance && ParticleStaySetting.Stays(item.Node))
                .Select(item => new Program(item.Node.Id, item.Node.Name, GpuParticleEditorService.ReadState(item.Node).IsFluid)).ToArray(),
            own.Values.Where(Known).DefaultIfEmpty().Max(), own.Values.All(Known));
    }

    // The converter writes who is born from whose events on the nodes and takes the Attribute Graph away. In an edited
    // graph the same is read from where the user wrote it: Point Set name -> the system of its Event Points.
    private static Dictionary<string, string> EditedEventSystems(GraphSnapshot document)
    {
        var systems = new Dictionary<string, string>(StringComparer.Ordinal);
        if (GraphLayers.Find(document, GraphLayer.Attribute)?.ChildGraph is not { } attributes) return systems;
        foreach (var output in attributes.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind))
            if (PointSetTable.Source(attributes, output.Id)?.Source is { } source && source.Kind.Value == PointSetTable.EventsKind &&
                PointSetTable.EffectiveValue(source, "system") is { ValueKind: JsonValueKind.String } system)
                systems.TryAdd(PointSetTable.OutputName(output), (system.GetString() ?? "").Trim());
        return systems;
    }

    // Null: no child of GPU events. A count of a CPU system's events is the CPU's to wait for.
    private static Guid[]? EditedParents(GraphNodeSnapshot node, GraphNodeSnapshot[] nodes, Dictionary<string, string> systems)
    {
        if (systems.Count == 0 || ParticleEmission.Stage(node.ChildGraph)?.ChildGraph is not { } emission) return null;
        static string? Text(GraphNodeSnapshot item, string id) =>
            item.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.String } text ? text.GetString()?.Trim() : null;
        var parents = emission.Nodes.Where(item => item.Kind.Value == PointSetCountBinding.Kind && Text(item, "domain") == "events" ||
                item.Kind.Value == EventBurstLowering.BurstKind)
            .Select(item => Text(item, "pointSet") is { } name ? systems.GetValueOrDefault(name) : null)
            .SelectMany(system => nodes.Where(item => item.Name == system)).Select(item => item.Id).ToArray();
        return parents.Length == 0 ? null : parents;
    }
}
