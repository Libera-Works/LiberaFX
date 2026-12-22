using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Platform;

namespace LiberaFx.Services.Procedural;

/// <summary>The rendered picture of a card as a bitmap, repeated as tiles, and as a PNG file.</summary>
internal static class ProceduralPictureFile
{
    /// <summary>The largest side that the editor renders for a file. The panels use much smaller pictures.</summary>
    public const int MaximumSize = 2048;

    public static WriteableBitmap ToBitmap(ProceduralTexturePreviewFrame frame)
    {
        var bitmap = new WriteableBitmap(new PixelSize(frame.Width, frame.Height), new Vector(96, 96),
            PixelFormat.Bgra8888, AlphaFormat.Premul);
        using var buffer = bitmap.Lock();
        for (var row = 0; row < frame.Height; row++)
            Marshal.Copy(frame.Pixels, row * frame.Width * 4, buffer.Address + row * buffer.RowBytes, frame.Width * 4);
        return bitmap;
    }

    /// <summary>
    /// The picture beside and below itself. It is one bitmap, so a seam on the screen is a seam of the picture and
    /// not of the drawing.
    /// </summary>
    public static ProceduralTexturePreviewFrame Tile(ProceduralTexturePreviewFrame frame, int count = 2)
    {
        var stride = frame.Width * 4;
        var pixels = new byte[frame.Pixels.Length * count * count];
        for (var row = 0; row < frame.Height * count; row++)
            for (var column = 0; column < count; column++)
                Buffer.BlockCopy(frame.Pixels, row % frame.Height * stride, pixels, (row * count + column) * stride, stride);
        return frame with { Width = frame.Width * count, Height = frame.Height * count, Pixels = pixels };
    }

    public static byte[] ToPng(ProceduralTexturePreviewFrame frame)
    {
        using var bitmap = ToBitmap(frame);
        using var png = new MemoryStream();
        bitmap.Save(png, PngBitmapEncoderOptions.Default);
        return png.ToArray();
    }
}
