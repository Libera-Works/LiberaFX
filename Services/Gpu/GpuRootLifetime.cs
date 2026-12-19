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
public sealed record GpuRootLifetime(double Seconds, IReadOnlyList<GpuRootLifetime.Program> Unbounded, double FinishSeconds, bool FinishKnown)
{
    public sealed record Program(Guid NodeId, string Name, bool Fluid);

    /// <summary>A child of a GPU event is born up to two frames after the event.</summary>
    private const double EventDelay = 0.1;

    /// <summary>A longer Lifetime is how a graph says "forever" (the glow trail sample uses 1,000,000 s).</summary>
    public const double Longest = 3600;

    /// <summary>Null: the scope has no GPU particles and no fluid.</summary>
    public static GpuRootLifetime? Of(GraphSnapshot scope)
    {
        var nodes = GpuProgramDeliveryService.Containers(scope).ToArray();
        if (nodes.Length == 0) return null;
        var own = nodes.ToDictionary(node => node.Id, node =>
        {
            var state = GpuParticleEditorService.ReadState(node);
            return state.IsFluid ? GpuLifetimeBound.Unknown : GpuLifetimeBound.Of(state.Program);
        });
        var publishers = nodes.SelectMany(node => GpuPointSetSources.EventSets(node).Select(set => (Set: set, node.Id))).ToLookup(item => item.Set, item => item.Id);
        var parents = nodes.ToDictionary(node => node.Id,
            node => GpuEventSpawnLowering.Read(node) is { } spawn ? publishers[spawn.Set].ToArray() : null);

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
            lives.Where(item => !double.IsFinite(item.Seconds))
                .Select(item => new Program(item.Node.Id, item.Node.Name, GpuParticleEditorService.ReadState(item.Node).IsFluid)).ToArray(),
            own.Values.Where(Known).DefaultIfEmpty().Max(), own.Values.All(Known));
    }
}
