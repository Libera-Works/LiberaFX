using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>The costs of the picture that is open, as the compiler counts them. Call <see cref="Show"/> after each change of it.</summary>
public sealed class CompiledPictureCosts : IPictureCostSource
{
    public PictureCost? Cost { get; private set; }
    public event Action? CostChanged;

    /// <summary>The cost of a Procedural Texture or Material. Null, or a picture that cannot be compiled, has none.</summary>
    public void Show(GraphNodeSnapshot? picture)
    {
        Cost = Of(picture);
        CostChanged?.Invoke();
    }

    private static PictureCost? Of(GraphNodeSnapshot? picture)
    {
        if (picture is null || ProceduralResourceSchema.Name(picture.Kind) is not { } kind || kind == "ProceduralModel") return null;
        try
        {
            var recipe = ProceduralResourceSchema.ReadEffective(picture);
            var cost = PixelProgramCompiler.Compile(kind, recipe, picture, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId)).Cost;
            var names = recipe.Operations.ToDictionary(op => op.Id, op => string.IsNullOrWhiteSpace(op.Name) ? ProceduralResourceSchema.PixelNames[op.Kind] : op.Name.Trim());
            return new(cost.Steps, cost.Noises, cost.Weight,
                kind == "ProceduralTexture" && !cost.UsesTime ? PictureCostBorders.BakedOnce : PictureCostBorders.EveryPixel,
                cost.CanBecomeTexture && PictureTexture.Of(picture, Guid.NewGuid()) is not null,
                cost.Nodes.ToDictionary(node => node.Key, node => new CardCost(node.Value.Runs, node.Value.Weight,
                    [.. node.Value.AskedBy.Select(asker => names.GetValueOrDefault(asker, ""))])));
        }
        catch (InvalidDataException) { return null; }
    }
}
