using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Procedural;

/// <summary>The compiled pixel program of a Procedural Texture or Material as text, for <see cref="ProceduralPixelEvaluator"/>. The command line needs it without the pictures.</summary>
internal static class ProceduralPixelProgram
{
    public static string Encode(GraphNodeSnapshot node) => Encode(node, Recipe(node), ProceduralResourceSchema.Name(node.Kind)!);

    public static ProceduralRecipe Recipe(GraphNodeSnapshot node) => ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(node));

    public static string Encode(GraphNodeSnapshot node, ProceduralRecipe recipe, string kind) => ProceduralDefinitionWriter.Encode(kind, recipe, node,
        Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
}
