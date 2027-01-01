using System.Globalization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>#356: the materials that compute much of their picture again, for a conversion without the editor. It is told, never a reason to refuse the effect.</summary>
public static class MaterialCostReport
{
    /// <summary>One line for each such material, in all scopes. Empty when there is none.</summary>
    public static IReadOnlyList<string> Of(GraphSnapshot graph)
    {
        var lines = new List<string>();
        Add(graph, lines);
        return lines;
    }

    private static void Add(GraphSnapshot graph, List<string> lines)
    {
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        foreach (var node in graph.Nodes)
        {
            if (ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial") { if (Line(node, incoming) is { } line) lines.Add(line); }
            else if (node.ChildGraph is { } child) Add(child, lines);
        }
    }

    private static string? Line(GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        try
        {
            var recipe = ProceduralResourceSchema.ReadEffective(node);
            var cost = PixelProgramCompiler.Compile("ProceduralMaterial", recipe, node, incoming).Cost;
            if (cost.PartAgain < PixelProgramCost.ClearPart) return null;
            var text = $"Material '{node.Name}': {Percent(cost.PartAgain)} % of its work is values that are computed again, because the picture needs more of them at one time than the shader can hold.";
            if (PixelProgramCompiler.TextureFor(recipe, node, incoming, cost) is not var (id, weight)) return text + " Fewer branches that come together late, or several textures, help.";
            var best = recipe.Operations.FirstOrDefault(op => op.Id == id);
            var name = best is null ? "" : string.IsNullOrWhiteSpace(best.Name) ? ProceduralResourceSchema.PixelNames[best.Kind] : best.Name.Trim();
            return text + $" It helps most to make '{name}' a texture: that saves about {Percent(1 - weight / cost.Calculations)} % of the whole.";
        }
        // The conversion itself says what is wrong with such a picture.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException) { return null; }
    }

    private static string Percent(double part) => Math.Round(part * 100).ToString(CultureInfo.InvariantCulture);
}
