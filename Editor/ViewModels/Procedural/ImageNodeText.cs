using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>What an image node is called: as its node file says, so a maths node has the name that it has in the other graphs (#114).</summary>
public static class ImageNodeText
{
    /// <param name="name">Its name in <see cref="ProceduralResourceSchema.PixelNames"/>.</param>
    public static string Title(string name) => GraphNodeDefinition.Find(new GraphNodeKind("Image" + name)) is { } image
        ? LocalizationService.Shared.GetOrDefault(image.DisplayNameKey, image.Name) : LocalizationService.Shared.Get("Procedural.Pixel." + name);
}
