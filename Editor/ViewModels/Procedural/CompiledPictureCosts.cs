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
                    [.. node.Value.AskedBy.Select(asker => names.GetValueOrDefault(asker, ""))])),
                DearHeight(recipe, cost) is { } normal ? names[normal] : null);
        }
        catch (InvalidDataException) { return null; }
    }

    // A Normal Map evaluates its height four times. If that is more than half of the picture, a texture of the height helps most.
    private static Guid? DearHeight(ProceduralRecipe recipe, PixelProgramCost cost)
    {
        foreach (var normal in recipe.Operations.Where(op => op.Kind == (uint)PictureKind.NormalMap))
        {
            if (cost.Nodes.Values.Where(node => node.AskedBy.Contains(normal.Id)).Sum(node => node.Weight) <= cost.Weight / 2) continue;
            var open = new Stack<ProceduralPixelOperation>([normal]);
            var seen = new HashSet<Guid>();
            var fixedHeight = true;
            while (fixedHeight && open.TryPop(out var op))
                foreach (var register in Enumerable.Range(0, ProceduralResourceSchema.PixelInputCount(op.Kind)).Select(input => ProceduralResourceSchema.PixelInput(op, input)))
                {
                    if (register == 0 || recipe.Operations[(int)register - 1] is not { } source || !seen.Add(source.Id)) continue;
                    // A texture cannot read the particle, the scene or another texture.
                    fixedHeight &= !ProceduralResourceSchema.IsMaterialOnly(source.Kind);
                    open.Push(source);
                }
            if (fixedHeight) return normal.Id;
        }
        return null;
    }
}
