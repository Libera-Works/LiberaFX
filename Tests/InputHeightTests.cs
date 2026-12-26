using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Timeline;
using LiberaFx.Views.Windows;

/// <summary>An input of one line has one height in the whole editor, whatever stands beside it, and does not cut its text.</summary>
internal static class InputHeightTests
{
    // 26 of the style; at 125 % and 150 % whole pixels of the screen make it a little more. Two views ask for 28.
    private const double Tallest = 28.1;

    public static void Run()
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF") is { Length: > 0 } folder) Pictures(folder);
        var wrong = new Dictionary<string, string>(StringComparer.Ordinal);
        int screens = 0, inputs = 0;
        LanguageWindowsTests.Tour((screen, window) =>
        {
            ++screens;
            foreach (var scale in OperatingSystem.IsWindows() ? new[] { 1, 1.25, 1.5 } : [0])
            {
                if (scale > 0) Scale(window, scale);
                foreach (var input in window.GetVisualDescendants().OfType<Control>().Where(IsOneLine))
                {
                    ++inputs;
                    var fault = High(input) is > Tallest and var high ? $"is {high:F1} high" : Cut(input);
                    if (fault is not null) wrong.TryAdd(Place(input), $"{fault} at {scale:P0} ({screen})");
                }
            }
        });
        Console.WriteLine($"Input height: {screens} screens, {inputs} inputs of one line, {wrong.Count} wrong.");
        if (wrong.Count != 0)
            throw new InvalidOperationException("Inputs of one line that are too tall or cut their text:" + string.Concat(wrong.Select(item => $"{Environment.NewLine}  {item.Key} {item.Value}")));
        if (inputs < 500) throw new InvalidOperationException("The tour did not show the editor's inputs.");
    }

    private static bool IsOneLine(Control control) => control.IsEffectivelyVisible && control.Bounds.Height > 0 && control switch
    {
        TextBox box => !box.AcceptsReturn && box.TextWrapping == Avalonia.Media.TextWrapping.NoWrap && box.FontSize <= 14 && double.IsNaN(box.Height),
        ComboBox box => box.FontSize <= 14 && double.IsNaN(box.Height),
        NumericUpDown => true,
        CheckBox => true,
        _ => false
    };

    // The label of a check box may have several lines; the part with the box itself is one line.
    private static double High(Control input) => input is CheckBox
        ? input.GetVisualDescendants().OfType<Control>().First(part => part.Name == "NormalRectangle").GetVisualParent()!.Bounds.Height : input.Bounds.Height;

    // The line of text has its full height inside the box: the tails of g and y and the Japanese letters are in it.
    private static string? Cut(Control input) => input.GetVisualDescendants().OfType<ScrollViewer>().FirstOrDefault(part => part.Name == "PART_ScrollViewer") is { } text
        && input is TextBox { Text.Length: > 0 } && text.Extent.Height > text.Viewport.Height + .5 ? $"cuts its text ({text.Viewport.Height:F1} of {text.Extent.Height:F1})" : null;

    private static string Place(Control control) => string.Join(" < ", control.GetSelfAndVisualAncestors().OfType<Control>()
        .Where(item => item == control || item is UserControl or Window || item.Name is { Length: > 0 } name && !name.StartsWith("PART_", StringComparison.Ordinal)).Take(4)
        .Select(item => item.Name is { Length: > 0 } name ? name : item.GetType().Name));

    // What Windows sends when a window comes to a screen of another scale.
    private static void Scale(Window window, double scale)
    {
        if (window.TryGetPlatformHandle() is not { } handle) return;
        var (at, size) = (window.Position, window.ClientSize);
        var place = new[] { at.X, at.Y, at.X + (int)(size.Width * scale), at.Y + (int)(size.Height * scale) };
        var dpi = (int)(96 * scale);
        SendMessage(handle.Handle, 0x02E0, dpi | dpi << 16, place);
        Pump(window);
        if (Math.Abs(window.RenderScaling - scale) > .01) throw new InvalidOperationException($"The window is at {window.RenderScaling:P0}, not at {scale:P0}.");
    }

    [DllImport("user32.dll", EntryPoint = "SendMessageW")]
    private static extern nint SendMessage(nint window, uint message, nint first, int[] second);

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 3; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    // The editor in Japanese on a node with numbers on its card, and on one with many numbers in the Inspector, to look at. A text file says where the views are.
    private static void Pictures(string folder)
    {
        Directory.CreateDirectory(folder);
        var text = LocalizationService.Shared;
        var before = text.SelectedLanguage;
        text.SelectedLanguage = text.Languages.Single(item => item.Id == "ja");
        var main = new MainViewModel();
        var window = new MainWindow { Width = 1800, Height = 1200, DataContext = main };
        window.Show();
        try
        {
            foreach (var (sample, leaf) in new[] { ("CpuFountain", true), ("FluidFire", false) })
            {
                var open = main.OpenLocalProjectAsync(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj"));
                while (!open.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
                open.GetAwaiter().GetResult();
                main.ShowDockPanel("Properties");
                var graph = main.RequireGraph();
                var (path, node, _) = Most([], graph.CreateSnapshot(), leaf);
                graph.NavigateToNode(path, node);
                Pump(window);
                using var whole = new RenderTargetBitmap(new PixelSize((int)(window.Bounds.Width * 1.25), (int)(window.Bounds.Height * 1.25)), new Vector(120, 120));
                whole.Render(window);
                whole.Save(Path.Combine(folder, sample + ".png"), PngBitmapEncoderOptions.Default);
                File.WriteAllLines(Path.Combine(folder, sample + ".txt"), window.GetVisualDescendants().OfType<Control>()
                    .Where(view => view is PlaybackTransport or NodePropertiesView or GraphNodeView)
                    .Select(view => $"{view.GetType().Name} {view.TranslatePoint(default, window)} {view.TranslatePoint(new Point(view.Bounds.Width, view.Bounds.Height), window)}"));
            }
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
            text.SelectedLanguage = before;
        }

        static (Guid[] Path, Guid Node, int Count) Most(Guid[] path, LiberaFx.Models.Graph.GraphSnapshot graph, bool leaf) => graph.Nodes
            .SelectMany(node => new[] { (path, node.Id, leaf && node.ChildGraph is not null ? 0 : node.Parameters?.Count() ?? 0) }
                .Concat(node.ChildGraph is { } child ? [Most([.. path, node.Id], child, leaf)] : []))
            .MaxBy(item => item.Item3);
    }
}
