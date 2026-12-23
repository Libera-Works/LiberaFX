using System.Globalization;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>#409 (docs/design/line-interpolation.md): Interpolate puts points between the points of the lines above it.</summary>
public static partial class TopologyLayer
{
    public static readonly GraphNodeKind InterpolateKind = new("TopologyInterpolate");
    /// <summary>The most pieces of one link (LIBERA_RIBBON_TOPOLOGY_MAX_SUBDIVISIONS).</summary>
    public const int MaxPieces = 64;
    /// <summary>Bytes of one built point on the GPU: 3 float4, and its segment's index.</summary>
    private const long GpuPointBytes = 48 + 4;

    private static (int Pieces, int Curve) Interpolation(GraphNodeSnapshot node, string name)
    {
        var pieces = Number(node, "pieces", 4);
        var curve = Number(node, "curve", 0);
        if (pieces is < 2 or > MaxPieces || pieces != Math.Floor(pieces) || curve is not (0 or 1 or 2))
            throw new InvalidDataException($"The Interpolate of topology '{name}' needs 2 to {MaxPieces} pieces per link.");
        return ((int)pieces, (int)curve);
    }

    /// <summary>The most points Interpolate makes of one GPU ribbon (Core kLbMaxInterpolatedPoints).</summary>
    public const int GpuMaxInterpolatedPoints = 1024 * 1024;

    /// <summary>The GPU holds the points of the worst case: a route of GPU particles with more than it may have does not compile.</summary>
    internal static void RequireInterpolated(ParticleRoute route, string name)
    {
        if (!route.Gpu || route.Subdivisions <= 1) return;
        var points = GpuPointSetSources.TopologyPointCapacity(route, route.MaxParticles);
        if (points > GpuMaxInterpolatedPoints)
            throw new InvalidDataException(string.Create(CultureInfo.InvariantCulture, $"Topology '{name}': {points / route.Subdivisions:N0} points of the GPU particles x {route.Subdivisions} pieces per link are {points:N0}, and a GPU ribbon has at most {GpuMaxInterpolatedPoints:N0}. Lower the Pieces per link, the Trail points or the Capacity.") +
                LimitRegistry.Cite("gpu-interpolated-points"));
    }

    /// <summary>The most points one Interpolate makes: <paramref name="Built"/> of the rules above it times the pieces.</summary>
    public sealed record InterpolatedPoints(Guid NodeId, long Built, int Pieces, bool Gpu)
    {
        public long Points => Built * Pieces;
        public long GpuBytes => Gpu ? Points * GpuPointBytes : 0;
    }

    /// <summary>
    /// The Interpolate nodes of a particle's Topology Graph with the most points they make for <paramref name="particle"/>.
    /// A node that is not finished (no rule above it, a wrong setting) is left out: the compile says what is missing.
    /// </summary>
    public static IEnumerable<InterpolatedPoints> Interpolations(GraphNodeSnapshot particle, GraphSnapshot topology)
    {
        var interpolates = topology.Nodes.Where(node => node.Kind == InterpolateKind).ToArray();
        if (interpolates.Length == 0) yield break;
        var gpu = IsGpuParticleProducer(particle.Kind);
        var capacity = gpu ? GpuParticleEditorService.ReadState(particle).Program.Capacity : Number(particle, "capacity", 1024);
        if (capacity is < 1 or > LIBERA_TOPOLOGY_MAX) yield break;
        var nodes = topology.Nodes.ToDictionary(node => node.Id);
        foreach (var node in interpolates)
        {
            var built = Built(node.Id, 0);
            var pieces = Number(node, "pieces", 4);
            if (built > 0 && pieces is >= 2 and <= MaxPieces) yield return new(node.Id, built, (int)pieces, gpu);
        }

        long Built(Guid id, int depth) => depth > 64 ? 0 : topology.Connections.Where(edge => edge.TargetNodeId == id)
            .Select(edge => nodes.GetValueOrDefault(edge.SourceNodeId)).OfType<GraphNodeSnapshot>()
            .Sum(above => IsRule(above.Kind) ? RulePoints(above, (int)capacity) : Built(above.Id, depth + 1));
    }

    private static long RulePoints(GraphNodeSnapshot rule, int capacity)
    {
        if (rule.Kind == CustomKind) return 2L * capacity;
        try { return GpuPointSetSources.TopologyPointCapacity(Rule(rule, "", capacity), capacity); }
        catch (InvalidDataException) { return 0; }
    }
}
