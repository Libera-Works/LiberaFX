using System.Text.Json;
using LiberaGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Gpu;

// World Fields read by GPU particles (#82 W6-1). Before the Field layers are stripped, every GPU
// program that reads a Field gets the effect's Field table (its reads lower to indices into it),
// and those Fields are flagged so the CPU world packs their bindings for upload each frame.
public static class GpuWorldFieldBinding
{
    /// <summary>Compile-time only: a Fluid 3D node's World force Field indices, as JSON text.</summary>
    public const string WorldForceIndicesParameterId = "liberafxFluid3DWorldFields";

    public static IReadOnlyList<int>? WorldForceIndices(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == WorldForceIndicesParameterId)?.Value is { ValueKind: JsonValueKind.String } text
            ? JsonSerializer.Deserialize<int[]>(text.GetString() ?? "[]") : null;

    public static (GraphSnapshot Graph, WorldFieldTable Table) Bind(GraphSnapshot graph, WorldFieldTable table)
    {
        var used = new HashSet<string>(StringComparer.Ordinal);
        var bound = Rewrite(graph, table, used);
        if (used.Count == 0) return (graph, table);
        var fields = table.Fields.Select(field => used.Contains(field.Name) ? field with { Gpu = true } : field).ToArray();
        return (bound, table with { Fields = fields });
    }

    private static GraphSnapshot Rewrite(GraphSnapshot graph, WorldFieldTable table, HashSet<string> used)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.KindDomain == "GpuParticle" && GpuParticleEditorService.ReadState(node).Fluid3D is { WorldForces.Count: > 0 } fluid)
            {
                // Fluid 3D World forces (fluid-3d.md §6.2): the names lower to Field table indices.
                var indices = fluid.WorldForces!.Select(force => table.IndexOf(force.Field, node.Name)).ToArray();
                foreach (var force in fluid.WorldForces!) used.Add(force.Field);
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(p => p.Id != WorldForceIndicesParameterId)
                        .Append(new NodeParameterSnapshot(WorldForceIndicesParameterId, "string",
                            JsonSerializer.SerializeToElement(JsonSerializer.Serialize(indices)))).ToArray()
                };
            }
            if (node.KindDomain == "GpuParticle")
            {
                var state = GpuParticleEditorService.ReadState(node);
                var reads = GpuWorldFields.Used(state.Program);
                if (reads.Count == 0) return node;
                foreach (var name in reads)
                {
                    _ = table.IndexOf(name, node.Name);
                    used.Add(name);
                }
                var program = state.Program with { WorldFields = table.Fields.Select(field => field.Name).ToList() };
                var value = JsonSerializer.SerializeToElement(state with { Program = program }, GpuParticleEditorService.Json);
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId)
                        .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", value)).ToArray()
                };
            }
            if (node.ChildGraph is { } child)
            {
                var rewritten = Rewrite(child, table, used);
                if (!ReferenceEquals(rewritten, child)) { changed = true; return node with { ChildGraph = rewritten }; }
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }
}
