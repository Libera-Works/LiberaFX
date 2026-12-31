using Avalonia;
using Avalonia.Media.Imaging;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Views.Graph;

/// <summary>
/// The small picture of what a Procedural Texture, Material or Model makes, at time 0: of one node inside it (#114, #192) and of the
/// whole, on the cards that make or use it (#363).
/// </summary>
internal static class ResultPicture
{
    public const int Size = 96;

    /// <summary>What a picture is made from. Neither of the two when it is the picture that <c>known</c> stands for.</summary>
    public readonly record struct Drawing(string Key, ProceduralTexturePreviewFrame? Frame, ProceduralMeshPreviewFrame? Mesh);

    /// <summary>
    /// Evaluates <paramref name="shown"/>, away from the UI thread. <paramref name="textures"/>: the pictures wired to a material, with
    /// a key for all of them; asked for only when they are needed. <paramref name="look"/> belongs to the key too.
    /// </summary>
    public static Drawing Draw(GraphNodeSnapshot shown, Func<(IReadOnlyList<ProceduralTexturePreviewFrame?> Frames, string Key)> textures, string? known,
        CancellationToken token, string look = "")
    {
        if (ProceduralGraph.IsModel(shown.Kind))
        {
            var plan = ProceduralMeshPreview.Key(shown);
            return new(plan, null, plan == known ? null : ProceduralMeshPreview.Render(shown, 0, token));
        }
        using var until = PictureRepeats.Until(token);
        var (frames, wired) = textures();
        var key = ProceduralTexturePreview.PictureKey(shown) + "|" + look + "|" + wired;
        return new(key, key == known ? null : ProceduralTexturePreview.Render(shown, 0, token, Size, frames, partial: true), null);
    }

    /// <summary>The textures wired to a material, by slot, as it reads them.</summary>
    public static (IReadOnlyList<ProceduralTexturePreviewFrame?> Frames, string Key) Textures(IReadOnlyList<GraphNodeSnapshot?> textures, CancellationToken token,
        Func<GraphNodeSnapshot, GraphNodeSnapshot> lines)
    {
        using var until = PictureRepeats.Until(token);
        textures = [.. textures.Select(texture => texture is null ? null : lines(texture))];
        return (textures.Select(texture => texture is null ? null : ProceduralTexturePreview.Render(texture, 0, token, asInput: true)).ToArray(),
            string.Join('|', textures.Select(texture => texture is null ? "" : ProceduralTexturePreview.PictureKey(texture))));
    }

    /// <summary>The picture itself, on the UI thread; null when nothing was drawn.</summary>
    public static Bitmap? ToBitmap(Drawing drawing) => drawing.Frame is { } frame ? ProceduralPictureFile.ToBitmap(frame) : drawing.Mesh is { } mesh ? ToBitmap(mesh) : null;

    public static RenderTargetBitmap ToBitmap(ProceduralMeshPreviewFrame mesh)
    {
        var view = new ProceduralMeshPreviewView { ShowAxis = false };
        view.Show(mesh);
        view.Measure(new(Size, Size));
        view.Arrange(new(0, 0, Size, Size));
        var bitmap = new RenderTargetBitmap(new PixelSize(Size, Size));
        bitmap.Render(view);
        return bitmap;
    }

    /// <summary>What a picture that cannot be made throws; its message is shown in the place of the picture.</summary>
    public static bool IsProblem(Exception error) => error is IOException or InvalidDataException or InvalidOperationException or
        ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException;
}
