using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>The frame of a card is as round inside at its top, behind the header, as at its bottom (#598).</summary>
internal static class CardCornersTests
{
    public static void Run()
    {
        _ = new ThemeSettingsService();
        // LIBERAFX_CARD_CORNER_PICTURES = a folder: the four corners, enlarged, and no checks.
        var pictures = Environment.GetEnvironmentVariable("LIBERAFX_CARD_CORNER_PICTURES");
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        GraphNodeViewModel Add(string kind, double x) => graph.CreateNode(GraphNodeDefinition.All.Single(item => item.TypeName == kind).Kind, x, 60);
        var chosen = Add("Fbm", 60);
        var plain = Add("Fbm", 520);
        var comment = Add("Comment", 980);
        graph.SelectNode(chosen);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1500, Height = 800, Content = view };
        var wrong = new List<string>();
        window.Show();
        try
        {
            foreach (var scale in OperatingSystem.IsWindows() ? new[] { 1, 1.25, 1.5 } : [0])
            {
                if (scale > 0) InputHeightTests.Scale(window, scale);
                Pump(window);
                foreach (var (node, name) in new[] { (chosen, "selected"), (plain, "unselected"), (comment, "comment") })
                {
                    var card = view.GetVisualDescendants().OfType<GraphNodeView>().Single(item => ReferenceEquals(item.DataContext, node));
                    var frame = card.GetVisualDescendants().OfType<Border>().Where(item => item.IsEffectivelyVisible && item.BorderThickness == CardFrame.Border)
                        .MaxBy(item => item.Bounds.Width * item.Bounds.Height)!;
                    var pixels = Pixels(frame, out var size, window.RenderScaling);
                    if (pictures is { Length: > 0 }) { Save(pixels, size, Path.Combine(pictures, $"corners-{name}-{scale * 100:0}.png")); continue; }
                    // The pixel in the inner angle of the frame: the round edge covers a part of it, the same part at the top as at the bottom.
                    var edge = (int)Math.Round(CardFrame.Border.Left * window.RenderScaling);
                    var line = At(pixels, size, size.Width / 2, 0);
                    var parts = new[] { (false, false), (true, false), (false, true), (true, true) }.Select(corner =>
                    {
                        Color Inside(int away) => At(pixels, size, corner.Item1 ? size.Width - 1 - away : away, corner.Item2 ? size.Height - 1 - away : away);
                        return Math.Round(1 - (double)Far(Inside(edge), line) / Far(Inside(edge + 5), line), 2);
                    }).ToArray();
                    Console.WriteLine($"Corners of a card, {name}, {scale:P0}: the frame covers {string.Join(", ", parts)} of the inner angle.");
                    if (parts.Min() < .15 || parts.Max() - parts.Min() > .25) wrong.Add($"{name} at {scale:P0}: {string.Join(", ", parts)}");
                }
            }
            if (pictures is { Length: > 0 }) return;
            // A header with nothing below it would need round corners at its bottom as well.
            foreach (var card in view.GetVisualDescendants().OfType<GraphNodeView>())
                if (card.GetVisualDescendants().OfType<Border>().FirstOrDefault(item => item.Name == "NodeHeader") is { } header &&
                    header.FindAncestorOfType<Border>() is { } body && header.Bounds.Bottom > body.Bounds.Height - 2 * CardFrame.Border.Bottom - CardFrame.Radius.BottomLeft)
                    wrong.Add($"{((GraphNodeViewModel)card.DataContext!).DisplayName}: the header is the whole card");
        }
        finally { window.Close(); }
        Headers();
        if (wrong.Count > 0) throw new InvalidOperationException("The corners of a card differ (top left, top right, bottom left, bottom right):" + string.Concat(wrong.Select(item => Environment.NewLine + "  " + item)));
        Console.WriteLine("Card corners tests passed.");
    }

    // Every kind of card has something below its header: its pins, a row or its kind.
    private static void Headers()
    {
        var low = new List<string>();
        var cards = 0;
        foreach (var kind in GraphNodeDefinition.All.Where(kind => kind.TypeName is not ("Reroute" or "Comment")))
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            GraphNodeViewModel node;
            try { node = graph.CreateNode(kind.Kind, 0, 0); }
            catch (Exception error) when (error is InvalidOperationException or ArgumentException or InvalidDataException) { continue; } // not in this graph
            if (node.IsReroute || node.IsComment) continue;
            cards++;
            var card = new GraphNodeView { DataContext = node };
            var window = new Window { Width = 700, Height = 500, Content = card };
            window.Show();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            if (card.GetVisualDescendants().OfType<Border>().FirstOrDefault(item => item.Name == "NodeHeader") is { } header &&
                header.FindAncestorOfType<Border>() is { } body && ((Control)body.Child!).DesiredSize.Height - header.Bounds.Bottom < CardFrame.Radius.BottomLeft)
                low.Add(kind.TypeName);
            window.Close();
        }
        Console.WriteLine($"Cards with something below the header: {cards - low.Count} of {cards}.");
        if (low.Count > 0) throw new InvalidOperationException("The header is the lowest part of these cards and needs round corners at its bottom: " + string.Join(", ", low));
    }

    private static Color At(byte[] pixels, PixelSize size, int x, int y)
    {
        var at = (y * size.Width + x) * 4;
        return Color.FromArgb(pixels[at + 3], pixels[at + 2], pixels[at + 1], pixels[at]);
    }

    private static int Far(Color a, Color b) => Math.Max(Math.Abs(a.R - b.R), Math.Max(Math.Abs(a.G - b.G), Math.Max(Math.Abs(a.B - b.B), Math.Abs(a.A - b.A))));

    private static byte[] Pixels(Control control, out PixelSize size, double scale)
    {
        size = new PixelSize((int)Math.Round(control.Bounds.Width * scale), (int)Math.Round(control.Bounds.Height * scale));
        using var bitmap = new RenderTargetBitmap(size, new Vector(96 * scale, 96 * scale));
        bitmap.Render(control);
        var pixels = new byte[size.Width * size.Height * 4];
        unsafe
        {
            fixed (byte* data = pixels) bitmap.CopyPixels(new PixelRect(size), (nint)data, pixels.Length, size.Width * 4);
        }
        return pixels;
    }

    // The four corners side by side, every pixel 16 x 16.
    private static void Save(byte[] pixels, PixelSize size, string file)
    {
        const int part = 12, zoom = 16, gap = 1;
        var all = new PixelSize((2 * part + gap) * zoom, (2 * part + gap) * zoom);
        using var picture = new WriteableBitmap(all, new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
        using (var target = picture.Lock())
            for (var y = 0; y < all.Height; y++)
                for (var x = 0; x < all.Width; x++)
                {
                    var (column, row) = (x / zoom, y / zoom);
                    if (column == part || row == part) continue;
                    var color = At(pixels, size, column < part ? column : size.Width - 2 * part - gap + column, row < part ? row : size.Height - 2 * part - gap + row);
                    System.Runtime.InteropServices.Marshal.WriteInt32(target.Address, y * target.RowBytes + x * 4, unchecked((int)color.ToUInt32()));
                }
        picture.Save(file, PngBitmapEncoderOptions.Default);
    }

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 6; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
