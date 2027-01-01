using Avalonia.Media.Imaging;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Services.Procedural;

/// <summary>
/// #357, #348: the small pictures of the kinds of a noise, of tiles and of shapes, drawn once by the native runtime: what the list shows is what the card
/// computes. Without a native runtime the list has the names alone.
/// </summary>
internal static class NoiseKindPictures
{
    private const int Size = 72;
    private static readonly Dictionary<uint, Task<IReadOnlyDictionary<string, Bitmap>>> Drawn = [];

    /// <summary>Gives each option its picture when it is there. Call it on the UI thread.</summary>
    public static async void Fill(uint kind, IReadOnlyList<PictureOption> options)
    {
        try
        {
            if (!Drawn.TryGetValue(kind, out var drawn)) Drawn[kind] = drawn = Task.Run(() => Draw(kind));
            var pictures = await drawn;
            foreach (var option in options) option.Picture = pictures.GetValueOrDefault(option.Id);
        }
        catch (Exception error) when (error is IOException or InvalidDataException or InvalidOperationException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        { Drawn.Remove(kind); } // the names alone; the next list tries again
    }

    private static IReadOnlyDictionary<string, Bitmap> Draw(uint kind) =>
        PictureCards.Choices(kind)!.Value.Ids.ToDictionary(id => id, id => (Bitmap)ProceduralPictureFile.ToBitmap(Render(kind, id, Size)), StringComparer.Ordinal);

    /// <summary>One kind with values that show what it is.</summary>
    internal static ProceduralTexturePreviewFrame Render(uint kind, string id, int size)
    {
        if (kind != ProceduralResourceSchema.NoiseKind)
        {
            var card = ProceduralResourceSchema.CreatePixel(kind, 0) with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(kind)!.Value.Names, id) };
            if (kind == ProceduralResourceSchema.TilesKind) (card.Values[0], card.Values[4], card.Values[5]) = (3, .1f, .05f);
            return Render(card, size);
        }
        var mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(ProceduralResourceSchema.NoiseKind)!.Value.Names, id);
        var noise = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0) with { Mode = mode, Seed = 3 };
        noise.Values[0] = noise.Values[1] = mode is NoiseCard.Fbm or NoiseCard.Turbulence or NoiseCard.Ridged or NoiseCard.Gabor ? 3 : mode == 0 ? 9 : 4;
        noise.Values[4] = 5;
        (noise.Values[8], noise.Values[9], noise.Values[10]) = (30, 3, 20);
        return Render(noise, size);
    }

    internal static ProceduralTexturePreviewFrame Render(ProceduralPixelOperation noise, int size, double time = 0) =>
        Render(new ProceduralRecipe { Operations = [noise], OutputRegister = 1 }, size, time);

    internal static ProceduralTexturePreviewFrame Render(ProceduralRecipe recipe, int size, double time = 0)
    {
        var definition = GraphNodeDefinition.Find(new("ProceduralTexture"))!;
        var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
        return ProceduralTexturePreview.Render(ProceduralGraph.WithRecipe(node, Opaque(recipe)), time, default, size) with { Screen = null }; // values, not colours
    }

    /// <summary>The recipe with alpha 1: a noise has its number in alpha too, and its picture is about the number.</summary>
    internal static ProceduralRecipe Opaque(ProceduralRecipe recipe)
    {
        var alpha = ProceduralResourceSchema.CreatePixel(1, 0);
        alpha.Values[0] = alpha.Values[1] = alpha.Values[2] = 0;
        var count = (uint)recipe.Operations.Length;
        return recipe with
        {
            Operations = [.. recipe.Operations, alpha, ProceduralResourceSchema.CreatePixel(17, 0) with { InputA = recipe.OutputRegister, InputB = count + 1 }],
            OutputRegister = count + 2
        };
    }
}
