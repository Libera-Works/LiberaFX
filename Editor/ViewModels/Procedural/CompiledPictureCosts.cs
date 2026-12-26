using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>
/// The costs of the picture that is open, as the compiler counts them. Call <see cref="Show"/> after each change of it. A
/// large picture takes the compiler a tenth of a second and more, so it runs in the background.
/// </summary>
public sealed class CompiledPictureCosts : IPictureCostSource
{
    private readonly LatestWork<(GraphNodeSnapshot? Picture, IReadOnlyList<GraphConnectionSnapshot> Around, Func<GraphNodeSnapshot, GraphNodeSnapshot>? Lines), (PictureCost?, PictureRefusal?)> _work;
    private Guid? _shown;

    public CompiledPictureCosts() => _work = new(asked => Of(asked.Picture, asked.Around, asked.Lines), (asked, found) =>
    {
        if (asked.Picture?.Id == _shown) Set(found);
    });

    public PictureCost? Cost { get; private set; }
    public PictureRefusal? Refusal { get; private set; }
    public event Action? CostChanged;

    /// <summary>The cost of a Procedural Texture or Material; <paramref name="around"/> are the wires of the graph it is in, without Reroutes. Null has no cost.</summary>
    public Task Show(GraphNodeSnapshot? picture, IReadOnlyList<GraphConnectionSnapshot> around, Func<GraphNodeSnapshot, GraphNodeSnapshot>? lines = null)
    {
        // While the same picture is edited, the last cost stays until the new one is there.
        if (picture?.Id != _shown && (Cost is not null || Refusal is not null)) Set((null, null));
        _shown = picture?.Id;
        return _work.Ask((picture, around, lines));
    }

    private void Set((PictureCost?, PictureRefusal?) found)
    {
        (Cost, Refusal) = found;
        CostChanged?.Invoke();
    }

    /// <summary>What the compiler says about a picture: its cost, or why it has none.</summary>
    internal static (PictureCost? Cost, PictureRefusal? Refusal) Of(GraphNodeSnapshot? picture, IReadOnlyList<GraphConnectionSnapshot> around,
        Func<GraphNodeSnapshot, GraphNodeSnapshot>? lines = null)
    {
        if (picture is null || ProceduralResourceSchema.Name(picture.Kind) is not { } kind || kind == "ProceduralModel") return default;
        try
        {
            picture = lines?.Invoke(picture) ?? picture;
            var recipe = ProceduralResourceSchema.ReadEffective(picture);
            var incoming = around.ToLookup(edge => edge.TargetNodeId);
            var cost = PixelProgramCompiler.Compile(kind, recipe, picture, incoming).Cost;
            var again = cost.Weight > 0 ? cost.ComputedAgain / cost.Weight : 0;
            // Only a material samples textures. Finding the node takes as long as compiling, so only when it is shown.
            var texture = again >= PictureCost.ClearPart && kind == "ProceduralMaterial" ? PixelProgramCompiler.TextureFor(recipe, picture, incoming, cost) : null;
            var names = recipe.Operations.ToDictionary(op => op.Id, op => string.IsNullOrWhiteSpace(op.Name) ? ProceduralResourceSchema.PixelNames[op.Kind] : op.Name.Trim());
            return (new(cost.Steps, cost.Noises, cost.Weight,
                kind == "ProceduralTexture" && !cost.UsesTime ? PictureCostBorders.BakedOnce : PictureCostBorders.EveryPixel,
                cost.CanBecomeTexture && PictureTexture.Of(picture, Guid.NewGuid()) is not null,
                cost.Nodes.ToDictionary(node => node.Key, node => new CardCost(node.Value.Runs, node.Value.Weight,
                    [.. node.Value.AskedBy.Select(asker => names.GetValueOrDefault(asker, ""))])),
                DearHeight(recipe, cost) is { } normal ? names[normal] : null,
                again, texture is { } hint && names.TryGetValue(hint.Node, out var name) ? new(name, 1 - hint.Weight / cost.Weight) : null,
                kind == "ProceduralMaterial" ? TexturesOf(recipe, picture, incoming, names) : null), null);
        }
        catch (InvalidDataException error)
        {
            var tooLarge = PixelProgramCompiler.IsLimit(error, out var node);
            return (null, new(error.Message, tooLarge, node, tooLarge && PictureTexture.Of(picture, Guid.NewGuid()) is not null));
        }
        catch (Exception error) when (error is InvalidOperationException or ArgumentException) { return (null, new(error.Message, false, null, false)); }
    }

    private static PictureTextures? TexturesOf(ProceduralRecipe recipe, GraphNodeSnapshot picture, ILookup<Guid, GraphConnectionSnapshot> incoming, Dictionary<Guid, string> names)
    {
        var read = ProceduralPixelCompilation.Textures(ProceduralPixelCompilation.Compile(recipe),
            slot => (incoming[picture.Id].FirstOrDefault(edge => edge.TargetPortId == "texture" + slot)?.SourceNodeId, null));
        var maximum = ProceduralResourceSchema.MaximumTextures;
        return read.Count == 0 ? null : new(read.Count, maximum, [.. read.Skip(maximum).Select((texture, index) =>
            (maximum + index + 1, string.Join(", ", texture.Readers.Select(reader => names.GetValueOrDefault(reader.Id, "")))))]);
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
