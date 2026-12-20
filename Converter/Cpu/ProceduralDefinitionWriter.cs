using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The definition of a procedural resource, read by Core for every engine (LbProceduralAdapter.h): a model is a geometry
/// plan packet (LFGP), a texture or material a little-endian PFX1 block.
/// </summary>
internal static class ProceduralDefinitionWriter
{
    internal static string Encode(string kind, ProceduralRecipe recipe, GraphNodeSnapshot node,
        ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        if (kind == "ProceduralModel") return Convert.ToBase64String(EncodeModel(recipe, node, incoming));
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        writer.Write(0x31584650u); // PFX1
        writer.Write(1u);
        writer.Write(kind == "ProceduralTexture" ? 1u : 2u);
        writer.Write((uint)recipe.Resolution);
        var blend = Array.IndexOf(ProceduralResourceSchema.Blends, recipe.Blend);
        writer.Write(blend >= 0 ? (uint)blend : throw new InvalidDataException($"Unknown blend '{recipe.Blend}'."));
        writer.Write(recipe.DoubleSided ? 1u : 0u);
        writer.Write(recipe.Emission);
        writer.Write(recipe.Blend == "masked" ? recipe.Cutoff : 0f);
        writer.Write(1u); writer.Write((uint)recipe.Operations.Length); writer.Write(recipe.OutputRegister);
        writer.Write(kind == "ProceduralMaterial" ? 1u : 0u);
        foreach (var op in recipe.Operations)
        {
            writer.Write(op.Kind); writer.Write(op.InputA); writer.Write(op.InputB); writer.Write(op.Seed);
            foreach (var value in Values(node, op.Id, op.Values)) writer.Write(value);
        }
        return Convert.ToBase64String(stream.ToArray());
    }

    /// <summary>The packet of a Procedural Model: one step for each node that reaches the result.</summary>
    internal static byte[] EncodeModel(ProceduralRecipe recipe, GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        bool Connected(ProceduralModifier m) => Enumerable.Range(0, 4).Any(block => incoming[node.Id]
            .Any(edge => edge.TargetPortId == ProceduralResourceSchema.Port(m.Id, block)));
        ProceduralResourceSchema.Validate(recipe, "ProceduralModel");
        var rows = ProceduralGeometryGraph.Rows(recipe);
        GeometryBudget.Check(rows, Connected);
        return GeometryPlanWriter.Encode(GeometryPlanWriter.Steps(rows, Connected));
    }

    private static float[] Values(GraphNodeSnapshot node, Guid id, float[] defaults)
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
