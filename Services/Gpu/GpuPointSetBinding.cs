using System.Text.Json;
using LiberaGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Gpu;

// Point Sets read by GPU particles (docs/design/point-sets-attributes.md). Every GPU program that
// samples, reads or counts a Point Set gets the scope's table (Attribute Graph order), so its reads
// lower to indices; the CPU world packs the sets after the World Fields for upload each frame.
public static class GpuPointSetBinding
{
    // Whether a GPU particle of this scope (not of nested Spawnable Groups) reads a Point Set.
    public static bool Reads(GraphSnapshot scope) => scope.Nodes.Any(node =>
        node.KindDomain == "GpuParticle" ? GpuPointSets.Reads(GpuParticleEditorService.ReadState(node).Program) :
        node.Kind.Value != "SpawnableGroup" && node.ChildGraph is { } child && Reads(child));

    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.KindDomain == "GpuParticle")
            {
                var state = GpuParticleEditorService.ReadState(node);
                if (!GpuPointSets.Reads(state.Program)) return node;
                foreach (var name in GpuPointSets.Used(state.Program))
                    if (table.IndexOf(name) < 0)
                        throw new InvalidDataException(
                            $"'{node.Name}' reads Point Set '{name}', which is not in the Attribute Graph. Add a Point Set Output named '{name}'.");
                var program = state.Program with { PointSets = table.Sets.Select(set => set.Name).ToList() };
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId)
                        .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState",
                            JsonSerializer.SerializeToElement(state with { Program = program }, GpuParticleEditorService.Json))).ToArray()
                };
            }
            if (node.ChildGraph is { } child)
            {
                var rewritten = Bind(child, table);
                if (!ReferenceEquals(rewritten, child)) { changed = true; return node with { ChildGraph = rewritten }; }
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }
}
