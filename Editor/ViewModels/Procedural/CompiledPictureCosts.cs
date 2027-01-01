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

    /// <summary>How many nodes are named with their part, and the part from which on a node is worth a look.</summary>
    public const int SharesShown = 3;
    private const double LargePart = .05;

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
            var again = cost.PartAgain;
            // Only a material samples textures. Finding the node takes as long as compiling, so only when it is shown.
            var texture = again >= PixelProgramCost.ClearPart && kind == "ProceduralMaterial" ? PixelProgramCompiler.TextureFor(recipe, picture, incoming, cost) : null;
            var names = recipe.Operations.ToDictionary(op => op.Id, op => string.IsNullOrWhiteSpace(op.Name) ? GraphNodeDefinition.Find(new("Image" + ProceduralResourceSchema.PixelNames[op.Kind]))?.Name ?? ProceduralResourceSchema.PixelNames[op.Kind] : op.Name.Trim());
            // The parts of the nodes, largest first; the same part keeps the order of the graph.
            var order = recipe.Operations.Select((op, index) => (op.Id, index)).ToDictionary(item => item.Id, item => item.index);
            var shares = cost.Nodes.Where(node => node.Value.Calculations > 0 && node.Value.Calculations >= cost.Calculations * LargePart && names.ContainsKey(node.Key)).OrderByDescending(node => node.Value.Calculations).ThenBy(node => order[node.Key])
                .Take(SharesShown).Select(node => new PictureShare(node.Key, names[node.Key], node.Value.Calculations / cost.Calculations, node.Value.Runs)).ToArray();
            var calculated = kind == "ProceduralMaterial" ? PictureCalculated.ForEachPixel : cost.UsesTime ? PictureCalculated.EveryFrame
                : incoming[picture.Id].Any() ? PictureCalculated.WhenAValueChanges : PictureCalculated.Once;
            return (new(cost.Calculations, cost.TimesSimple, cost.Noises, cost.TextureReads, calculated,
                cost.CanBecomeTexture && PictureTexture.Of(picture, Guid.NewGuid()) is not null,
                cost.Nodes.ToDictionary(node => node.Key, node => new CardCost(node.Value.Runs, node.Value.Calculations,
                    [.. node.Value.AskedBy.Select(asker => names.GetValueOrDefault(asker, ""))])),
                shares, DearHeight(recipe, cost) is { } normal ? names[normal] : null,
                again, texture is { } hint && names.TryGetValue(hint.Node, out var name) ? new(name, 1 - hint.Calculations / cost.Calculations) : null,
                kind == "ProceduralMaterial" ? TexturesOf(recipe, picture, incoming, names) : null,
                kind == "ProceduralTexture" ? recipe.Resolution : 0, cost.UsesTime), null);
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
            if (cost.Nodes.Values.Where(node => node.AskedBy.Contains(normal.Id)).Sum(node => node.Calculations) <= cost.Calculations / 2) continue;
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
