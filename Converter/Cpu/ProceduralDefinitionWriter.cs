using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The definition of a procedural resource, read by Core for every engine (LbProceduralAdapter.h): a model is a geometry
/// plan packet (LFGP), a texture or material a pixel program (PFX1).
/// </summary>
internal static class ProceduralDefinitionWriter
{
    internal static string Encode(string kind, ProceduralRecipe recipe, GraphNodeSnapshot node,
        ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        if (kind == "ProceduralModel") return Convert.ToBase64String(EncodeModel(recipe, node, incoming));
        return Convert.ToBase64String(PixelProgramCompiler.Compile(kind, recipe, node, incoming).Encode(kind, recipe));
    }

    /// <summary>The packet of a Procedural Model: one step for each node that reaches the result.</summary>
    internal static byte[] EncodeModel(ProceduralRecipe recipe, GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        // ProceduralLowering puts the wired values of a block through one node; what has no wire there stays as it is.
        var rules = GeometryRules.Of(node.Parameters);
        uint Wired(Guid id) => (rules?.ValuesOf(id) ?? 0) | Enumerable.Range(0, 4).SelectMany(block => incoming[node.Id]
                .Where(edge => edge.TargetPortId == ProceduralResourceSchema.Port(id, block))
                .Select(edge => ProceduralLowering.WiredComponents(incoming[edge.SourceNodeId]) << block * 4))
            .Aggregate(0u, (all, bits) => all | bits);
        ProceduralResourceSchema.Validate(recipe, "ProceduralModel");
        var rows = ProceduralGeometryGraph.Rows(recipe);
        GeometryBudget.Check(rows, Wired);
        var plan = GeometryPlanWriter.Encode(GeometryPlanWriter.Steps(rows, Wired));
        return rules is null ? plan : [.. plan, .. rules.Encode(rows)];
    }

    internal static float[] Values(GraphNodeSnapshot node, Guid id, float[] defaults)
    {
        var result = (float[])defaults.Clone();
        for (var block = 0; block < result.Length / 4; ++block)
        {
            var port = ProceduralResourceSchema.Port(id, block);
            var saved = node.Parameters?.FirstOrDefault(p => p.Id == port);
            if (saved is null) continue;
            if (saved.Type != "vector4" || !NodeParameter.IsValidValue("vector4", saved.Value))
                throw new InvalidDataException("Invalid procedural default block.");
            var values = saved.Value.EnumerateArray().Select(v => v.GetSingle()).ToArray();
            values.CopyTo(result, block * 4);
        }
        return result;
    }
}
