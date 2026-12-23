using Avalonia.Media.Imaging;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Assets;

/// <summary>#221: the small picture of an image file on this PC. The whole work runs away from the UI thread.</summary>
public static class LocalImageThumbnail
{
    private const int Side = 256;

    public static Task<EngineAssetThumbnail> LoadAsync(string path, CancellationToken cancellation) => Task.Run(async () =>
    {
        var bytes = await ReadBoundedAsync(path, cancellation);
        if (!CommentImage.IsValidSource(bytes, out var width, out var height))
            throw new InvalidDataException(LocalizationService.Shared.Get("Resources.InvalidImage"));
        cancellation.ThrowIfCancellationRequested();
        if (Math.Max(width, height) <= Side) return new EngineAssetThumbnail(path, "image", bytes, width, height);
        using var source = new MemoryStream(bytes, writable: false);
        using var bitmap = width >= height ? Bitmap.DecodeToWidth(source, Side) : Bitmap.DecodeToHeight(source, Side);
        using var small = new MemoryStream();
        bitmap.Save(small, PngBitmapEncoderOptions.Default);
        return new EngineAssetThumbnail(path, "image/png", small.ToArray(), bitmap.PixelSize.Width, bitmap.PixelSize.Height);
    }, cancellation);

    public static async Task<byte[]> ReadBoundedAsync(string path, CancellationToken cancellation)
    {
        await using var stream = File.OpenRead(path);
        if (stream.Length > CommentImage.MaximumSourceBytes)
            throw new InvalidDataException(LocalizationService.Shared.Get("Resources.FileTooLarge"));
        var bytes = new byte[checked((int)stream.Length)];
        await stream.ReadExactlyAsync(bytes, cancellation);
        if (stream.ReadByte() != -1) throw new IOException(LocalizationService.Shared.Get("Resources.FileChanged"));
        return bytes;
    }
}
