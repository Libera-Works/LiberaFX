using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>
/// Bundled samples follow their owner explicitly (#92): nothing places an effect at its actor implicitly.
/// Each scope that holds an unplaced system gets one Owner Matrix: particle systems emit from it in world
/// space (Emitter Matrix), so World Fields and topologies see world positions; fluids and Direct Draws,
/// which have no emitter, are placed by it (Draw Matrix). Pins that are already wired are left alone.
/// </summary>
public static class SampleOwnerWiring
{
    private static readonly Dictionary<string, string> Pins = new(StringComparer.Ordinal)
    {
        ["CpuParticle"] = "emitterMatrix", ["GpuParticle"] = "emitterMatrix",
        ["Fluid2D"] = "drawMatrix", ["Fluid3D"] = "drawMatrix", [DirectDrawSchema.KindName] = "drawMatrix"
    };

    public static GraphSnapshot Wire(GraphSnapshot graph, string sample) => Scope(graph, sample);

    private static GraphSnapshot Scope(GraphSnapshot graph, string scope)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child &&
                (node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup)
            ? node with { ChildGraph = Scope(child, scope + "/" + node.Id.ToString("N")) } : node).ToList();
        var edges = graph.Connections.ToList();
        var targets = nodes.Where(node => Pins.TryGetValue(node.Kind.Value, out var pin) &&
            !edges.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == pin)).ToArray();
        if (targets.Length == 0) return graph with { Nodes = nodes.ToArray() };
        var owner = nodes.FirstOrDefault(node => OwnerMatrixLowering.IsNode(node.Kind));
        if (owner is null)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == OwnerMatrixLowering.KindName);
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes("LiberaFx.sample-owner:" + scope)).AsSpan(0, 16));
            owner = new GraphNodeSnapshot(id, definition.Kind, definition.Name,
                targets.Min(node => node.X) - 320, targets.Min(node => node.Y) - 160, definition.PortType, definition.PortCategory);
            nodes.Add(owner);
        }
        foreach (var target in targets)
            edges.Add(new(owner.Id, target.Id, Pins[target.Kind.Value], "value"));
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
