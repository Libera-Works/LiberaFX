using System.Globalization;
using Avalonia;
using Avalonia.Media;
using Avalonia.Media.Imaging;

namespace LiberaFx.Services.Preview;

/// <summary>#354: puts preview pictures side by side, each with its time; with an earlier set, that one stands above. UI thread.</summary>
public static class PreviewPictureSheet
{
    private const int Label = 20, Gap = 4, MaxColumns = 8;

    public static byte[] Create(PreviewPictures now, PreviewPictures? before = null)
    {
        var size = now.Settings.Size;
        var count = now.Images.Length;
        var columns = Math.Min(count, MaxColumns);
        var lines = (count + columns - 1) / columns;
        PreviewPictures[] sets = before is null ? [now] : [before, now];
        var width = columns * (size + Gap) - Gap;
        var height = lines * sets.Length * (size + Label + Gap) - Gap;
        using var target = new RenderTargetBitmap(new PixelSize(width, height));
        using (var context = target.CreateDrawingContext())
        {
            context.FillRectangle(Brushes.Black, new Rect(0, 0, width, height));
            for (var set = 0; set < sets.Length; set++)
                for (var index = 0; index < count; index++)
                {
                    var x = index % columns * (size + Gap);
                    var y = (index / columns * sets.Length + set) * (size + Label + Gap);
                    var name = before is null ? "" : set == 0 ? "before " : "after ";
                    var seconds = (now.Settings.Frames[index] / PreviewPictureSettings.FramesPerSecond).ToString("0.000", CultureInfo.InvariantCulture);
                    var text = new FormattedText(name + seconds + " s" + (sets[set].Ended[index] ? " (ended)" : ""),
                        CultureInfo.InvariantCulture, FlowDirection.LeftToRight, new Typeface("Inter"), 12, Brushes.White)
                    { MaxTextWidth = size, MaxLineCount = 1 };
                    context.DrawText(text, new Point(x + 3, y + 2));
                    using var stream = new MemoryStream(sets[set].Images[index], writable: false);
                    using var picture = new Bitmap(stream);
                    context.DrawImage(picture, new Rect(picture.Size), new Rect(x, y + Label, size, size));
                }
        }
        using var png = new MemoryStream();
        target.Save(png, PngBitmapEncoderOptions.Default);
        return png.ToArray();
    }
}
