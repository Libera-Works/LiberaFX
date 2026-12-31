using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Settings;

/// <summary>What every documentation picture needs: nothing in mid-movement, nothing cut off, and no folder or name of the PC that takes it.</summary>
internal static class DocumentationPicture
{
    /// <summary>Waits until transitions (the arrow of an Expander, cards that fade in) have ended, and checks the texts.</summary>
    public static void Ready(Window window, int milliseconds = 700)
    {
        var until = DateTime.UtcNow + TimeSpan.FromMilliseconds(milliseconds);
        while (DateTime.UtcNow < until)
        {
            Pump(window);
            Thread.Sleep(30);
        }
        Pump(window);
        ShowUsualFolders(window);
    }

    public static void Pump(Window window)
    {
        for (var pass = 0; pass < 3; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    /// <summary>Waits for work in the background while the window goes on.</summary>
    public static void WaitFor(Window window, Func<bool> done, string what)
    {
        for (var until = DateTime.UtcNow + TimeSpan.FromSeconds(60); !done(); Thread.Sleep(20))
        {
            if (DateTime.UtcNow > until) throw new TimeoutException($"The documentation capture waited too long for {what}.");
            Pump(window);
        }
        Pump(window);
    }

    /// <summary>Makes the window so high that all of the list is seen, or only <paramref name="part"/> of it.</summary>
    public static void Fit(Window window, ScrollViewer list, Control? part = null)
    {
        const double margin = 6;
        // A docked list gets only a part of what the window grows.
        for (var pass = 0; pass < 12; pass++)
        {
            Pump(window);
            var missing = (part is null ? list.Extent.Height : part.Bounds.Height + 2 * margin) - list.Viewport.Height;
            if (missing > .5 || missing < -.5 && part is not null) window.Height += Math.Ceiling(missing);
        }
        Pump(window);
        list.Offset = new Vector(0, part is null ? 0 : Math.Max(0, list.Offset.Y + part.TranslatePoint(default, list)!.Value.Y - margin));
        Pump(window);
    }

    /// <summary>The upper part of a picture, without the empty end of its window.</summary>
    public static void Upper(string from, string to, int height)
    {
        using var whole = new Bitmap(from);
        var part = new PixelRect(0, 0, whole.PixelSize.Width, Math.Min(height, whole.PixelSize.Height));
        using var upper = new WriteableBitmap(part.Size, new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
        using (var target = upper.Lock()) whole.CopyPixels(part, target.Address, target.RowBytes * part.Height, target.RowBytes);
        upper.Save(to, PngBitmapEncoderOptions.Default);
    }

    /// <summary>The data folder of the capture is shown as the usual one; any other folder or name of this PC stops the capture.</summary>
    private static void ShowUsualFolders(Window window)
    {
        var folder = AppDataDirectory.Root;
        var texts = window.GetVisualDescendants().OfType<Control>().Where(control => control.IsEffectivelyVisible && control is TextBlock or TextPresenter).ToArray();
        foreach (var control in texts)
            if (Text(control) is { } text && (text.Contains(folder, StringComparison.OrdinalIgnoreCase) || DataFolder.IsMatch(text)))
            {
                text = DataFolder.Replace(text.Replace(folder, "%LOCALAPPDATA%", StringComparison.OrdinalIgnoreCase), "%LOCALAPPDATA%");
                if (control is TextBlock block) block.Text = text;
                else ((TextPresenter)control).Text = text;
            }
        window.UpdateLayout();
        string[] own = [folder, Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), Environment.CurrentDirectory, AppContext.BaseDirectory.TrimEnd('\\', '/')];
        foreach (var control in texts)
            if (Text(control) is { } text && (Regex.IsMatch(text, @"\b[A-Za-z]:\\") || own.Any(item => item.Length > 3 && text.Contains(item, StringComparison.OrdinalIgnoreCase)) ||
                Regex.IsMatch(text, $@"\b{Regex.Escape(Environment.UserName)}\b", RegexOptions.IgnoreCase)))
                throw new InvalidOperationException("A documentation picture would show a folder or a name of this PC: " + text);
    }

    // A data folder up to its LiberaFx: a part of the editor that started earlier keeps the folder of that time.
    private static readonly Regex DataFolder = new(@"([A-Za-z]:\\|/)\S*?(?=[\\/]LiberaFx[\\/])", RegexOptions.IgnoreCase);

    private static string? Text(Control control) => control is TextBlock block ? block.Text : ((TextPresenter)control).Text;
}
