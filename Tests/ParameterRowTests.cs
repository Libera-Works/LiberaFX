using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

/// <summary>#599: one parameter is one row, at every width of the Inspector, and its icons stand in the middle of the input.</summary>
internal static partial class ParameterRowTests
{
    private static readonly double[] Scales = OperatingSystem.IsWindows() ? [1, 1.25, 1.5] : [0];

    public static void Run()
    {
        _ = new ThemeSettingsService(); // the padding follows the font
        Names();
        Rows();
        Quiet();
        LeastWidth();
        Console.WriteLine("Parameter rows: names, rows, icons, buttons and the smallest width of the Inspector are right.");
    }

    // A name has no type and no range in it; a unit and what tells two inputs apart may stay.
    [GeneratedRegex(@"[(（][^()（）]*(\d\s*(-|–|\.\.|to|〜|～)\s*\d|\d/\d|integer|整数|uint32|Float\b)[^()（）]*[)）]", RegexOptions.IgnoreCase)]
    private static partial Regex TypeOrRange();

    private static void Names()
    {
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        int names = 0, hints = 0;
        try
        {
            foreach (var next in text.Languages)
            {
                text.SelectedLanguage = next;
                foreach (var node in GraphNodeDefinition.All)
                {
                    foreach (var (key, name, hint) in (node.InputPorts ?? []).Select(item => (item.DisplayNameKey, item.Name, item.Hint))
                        .Concat((node.OutputPorts ?? []).Select(item => (item.DisplayNameKey, item.Name, item.Hint)))
                        .Concat(node.Parameters.Where(item => !item.Hidden).Select(item => (item.DisplayNameKey, item.Name, item.Hint))))
                    {
                        ++names;
                        var shown = text.GetOrDefault(key, name);
                        Require(!TypeOrRange().IsMatch(shown), $"{next.Id}: the name \"{shown}\" of {node.Kind.Value} says a type or a range; that is its hint.");
                        if (hint is null) continue;
                        ++hints;
                        Require(text.GetHint(key, hint) is { Length: > 0 }, $"{next.Id}: \"{shown}\" of {node.Kind.Value} has no hint.");
                        Require(next.Id == "en" || key is null || text.GetHint(key) != null, $"{next.Id}: the hint of {key} is not translated.");
                    }
                }
            }
        }
        finally { text.SelectedLanguage = language; }
        Console.WriteLine($"Names: {names} names of pins and values, {hints} with a hint.");
        Require(names > 1000 && hints > 100, "The definitions were not looked at.");
    }

    private static void Rows()
    {
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        try
        {
            foreach (var next in text.Languages)
            {
                text.SelectedLanguage = next;
                WithInspector(DockFactory.LeastInspectorWidth, (window, view, graph) =>
                {
                    // The narrow boxes, with a number that does not fit.
                    int rows = 0, icons = 0, cut = 0, vectors = 0;
                    foreach (var node in graph.Nodes.ToArray())
                    {
                        graph.SelectNode(node);
                        Pump(window);
                        foreach (var item in view.GetVisualDescendants().OfType<ParameterEditorHost>().Select(host => host.DataContext).OfType<NodeParameterEditorViewModel>().ToArray())
                            if (item.Type == "vector4" && item.CanEditValue) (item.X, item.W) = ("-1234.56789", "0.0");
                        foreach (var scale in Scales)
                        {
                            if (scale > 0) InputHeightTests.Scale(window, scale);
                            (window.Width, window.Height) = (DockFactory.LeastInspectorWidth, 1400); // the change of scale takes the frame off
                            Pump(window);
                            if (scale == 1.25 && node.Definition.Kind.Value is "RibbonPointHistory" or "FloatX4" or "GpuParticle") Picture(window, $"least-{next.Id}-{node.Definition.Kind.Value}");
                            Look(window, view, $"{next.Id}, {node.Name}, {window.RenderScaling:P0}", ref rows, ref icons, ref cut, ref vectors);
                        }
                    }
                    Console.WriteLine($"Rows at the smallest width ({next.Id}): {rows} rows, {icons} icons, {vectors} values of several numbers, {cut} cut numbers.");
                    if (Faults.Count != 0) throw new InvalidOperationException($"{Faults.Count} faults in the rows:{Environment.NewLine}  " + string.Join(Environment.NewLine + "  ", Faults.Take(60)));
                    Require(rows > 60 && icons > 180 && vectors > 10 && cut > 0, "The rows were not looked at.");
                });
            }
        }
        finally { text.SelectedLanguage = language; }
    }

    private static void Look(Window window, Control view, string place, ref int rows, ref int icons, ref int cut, ref int vectors)
    {
        var scale = window.RenderScaling;
        foreach (var row in view.GetVisualDescendants().OfType<ParameterRow>().Where(row => row.IsEffectivelyVisible && row.DataContext is NodeParameterEditorViewModel))
        {
            var parameter = (NodeParameterEditorViewModel)row.DataContext!;
            var at = $"{parameter.Name} ({place})";
            var name = row.GetVisualDescendants().OfType<TextBlock>().First(item => item.Classes.Contains("parameter-name"));
            ++rows;
            Expect(name.TextLayout.TextLines.Count == 1, $"The name has two lines: {at}.");
            Expect(name.Bounds.Width >= ParameterRow.LeastLabel - 1, $"Nothing is left of the name: {at}.");
            Expect((ToolTip.GetTip(name) as string)?.StartsWith(parameter.Name, StringComparison.Ordinal) == true, $"The tooltip does not say the whole name: {at}.");
            var boxes = row.GetVisualDescendants().OfType<TextBox>().Where(box => box.IsEffectivelyVisible && !box.AcceptsReturn).Select(box => (Box: box, Place: Place(box, window))).ToArray();
            var oneLine = parameter.Type is "float" or "int" or "bool" or "vector2" or "vector3" or "vector4" or "color" || parameter.Type.StartsWith("enum:", StringComparison.Ordinal);
            if (oneLine) Expect(row.Bounds.Height is >= InputSize.Height + 6 and < InputSize.Height + 9, $"A row of one line is {row.Bounds.Height:F1} high: {at}.");
            if (parameter.Type is "vector2" or "vector3" or "vector4")
            {
                ++vectors;
                Expect(boxes.Length == parameter.Type[^1] - '0' && boxes.All(item => Math.Abs(item.Place.Y - boxes[0].Place.Y) < .01), $"The numbers are not in one row: {at}.");
                Expect(boxes.Max(item => item.Place.Width) - boxes.Min(item => item.Place.Width) <= 1.01 / scale, $"The boxes are not equally wide: {at}.");
                Expect(boxes.All(item => item.Place.Width >= ParameterRow.LeastPart - 1), $"A box is {boxes.Min(item => item.Place.Width):F1} wide, the row {row.Bounds.Width:F0}, the name {name.Bounds.Width:F0}: {at}.");
            }
            foreach (var (box, _) in boxes.Where(item => !item.Box.IsFocused))
            {
                if (box.GetVisualParent() is not Grid cell || cell.Children.OfType<TextBlock>().FirstOrDefault(item => item.Name == "NumberDisplay") is not { } display) continue;
                Expect(display.Text == box.Text && display.TextTrimming == TextTrimming.CharacterEllipsis && display.IsVisible, $"A number is not shown as it is: {at}.");
                if (display.TextLayout.TextLines is not [{ HasCollapsed: true }]) continue;
                ++cut;
                Expect((ToolTip.GetTip(box) as string)?.EndsWith(box.Text!, StringComparison.Ordinal) == true, $"The tooltip does not have the whole number: {at}.");
            }
            // Every icon: the middle of its lines is in the middle of the input beside it, and the steps between them are the same.
            var buttons = row.GetVisualDescendants().OfType<IconButton>().Where(item => item.IsVisible && item.Name?.EndsWith("ParameterButton", StringComparison.Ordinal) == true)
                .Select(item => (Button: item, Middle: InkMiddle(item, window))).OrderBy(item => item.Middle.X).ToArray();
            Expect(buttons.Length >= 3, $"The buttons are missing: {at}.");
            var input = boxes.Length > 0 ? boxes[0].Place.Center.Y : double.NaN;
            foreach (var (button, middle) in buttons)
            {
                ++icons;
                if (!double.IsNaN(input) && oneLine) Expect(Math.Abs(middle.Y - input) * scale < .51, $"{button.Name} is {(middle.Y - input) * scale:F2} px off the middle: {at}.");
                Expect(Math.Abs(middle.Y - buttons[0].Middle.Y) * scale < .01, $"{button.Name} is not on the line of the others: {at}.");
            }
            foreach (var thumb in row.GetVisualDescendants().OfType<Slider>().SelectMany(slider => slider.GetVisualDescendants().OfType<Avalonia.Controls.Primitives.Thumb>()))
                Expect(Math.Abs(Place(thumb, window).Center.Y - input) * scale < .51, $"The slider's knob is {(Place(thumb, window).Center.Y - input) * scale:F2} px off the middle: {at}.");
            var steps = buttons.Zip(buttons.Skip(1), (a, b) => (b.Middle.X - a.Middle.X) * scale).ToArray();
            Expect(steps.Max() - steps.Min() < .01, $"The distances between the icons are not even ({string.Join(", ", steps.Select(step => step.ToString("F2")))}): {at}.");
        }
    }

    // The pictures for a review: LIBERAFX_PARAMETER_ROW_PICTURES is a folder.
    private static void Picture(Control control, string name)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_PARAMETER_ROW_PICTURES") is not { Length: > 0 } folder) return;
        Directory.CreateDirectory(folder);
        var scale = TopLevel.GetTopLevel(control)!.RenderScaling;
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)(control.Bounds.Width * scale), (int)(control.Bounds.Height * scale)), new Vector(96 * scale, 96 * scale));
        bitmap.Render(control);
        bitmap.Save(System.IO.Path.Combine(folder, name + ".png"), PngBitmapEncoderOptions.Default);
    }

    private static Rect Place(Visual item, Window window) => new(item.TranslatePoint(default, window)!.Value, item.Bounds.Size);

    private static Point InkMiddle(IconButton button, Window window)
    {
        var path = (Avalonia.Controls.Shapes.Path)button.Content!;
        return path.TranslatePoint(path.Data!.Bounds.Center, window)!.Value;
    }

    // The buttons that say nothing are not drawn, but keep their place; the pointer, the keyboard and a tap bring them.
    private static void Quiet()
    {
        WithInspector(480, (window, view, graph) =>
        {
            graph.SelectNode(graph.Nodes.First(node => node.Definition.Parameters.Any(item => item.Type == "vector3" && !item.Hidden && !item.Advanced)));
            Pump(window);
            var row = view.GetVisualDescendants().OfType<ParameterRow>().First(item => item.DataContext is NodeParameterEditorViewModel { Type: "vector3" });
            var parameter = (NodeParameterEditorViewModel)row.DataContext!;
            IconButton Button(string name) => row.GetVisualDescendants().OfType<IconButton>().Single(item => item.Name == name + "ParameterButton");
            bool Seen(string name) => Button(name).Opacity > .9 && Button(name).IsHitTestVisible;
            var place = Place(Button("Lock"), window);
            Require(!Seen("Lock") && !Seen("Disconnect") && !Seen("Reset") && place.Width > 0, "The buttons that say nothing are drawn.");
            Require(Button("Lock").Focusable && Button("Lock").IsEffectivelyVisible && Button("Lock").IsTabStop, "The keyboard cannot reach the lock.");
            Button("Lock").Focus(Avalonia.Input.NavigationMethod.Tab);
            Pump(window);
            Require(Seen("Lock") && Seen("Disconnect"), "The keyboard focus does not show the buttons.");
            window.FocusManager?.Focus(null);
            Pump(window);
            Require(!Seen("Lock"), "The buttons stay without the focus.");
            row.Classes.Set("selected", true);
            Pump(window);
            Require(Seen("Lock"), "The selected row does not show its buttons.");
            row.Classes.Set("selected", false);
            parameter.X = "4.5";
            parameter.ToggleLockCommand.Execute(null);
            Pump(window);
            Require(Seen("Lock") && !Seen("Reset"), "A locked value does not show its lock, or can be reset.");
            parameter.ToggleLockCommand.Execute(null);
            Pump(window);
            Require(Seen("Reset") && !Seen("Lock") && Place(Button("Lock"), window) == place, "A changed value does not offer the reset, or the buttons moved.");
        });
    }

    private static void LeastWidth()
    {
        var main = new MainViewModel();
        var window = new MainWindow { Width = 1280, Height = 800, DataContext = main };
        window.Show();
        try
        {
            var factory = (DockFactory)main.Layout.Factory!;
            main.ShowDockPanel("Properties");
            Pump(window);
            foreach (var scale in Scales)
            {
                if (scale > 0) InputHeightTests.Scale(window, scale);
                window.Width = 1280;
                Pump(window);
                foreach (var ratio in new[] { .02, .98 })
                {
                    // A saved layout that is narrower, and the splitter pulled to its end, are both a proportion.
                    var layout = factory.CaptureLayout();
                    foreach (var (part, share) in layout.Main.Children.Where(item => item.Kind != "splitter").Zip([1 - ratio, ratio])) part.Proportion = share;
                    factory.ApplyLayout(layout);
                    Pump(window);
                    var inspector = window.GetVisualDescendants().OfType<NodePropertiesView>().Single(item => item.IsEffectivelyVisible);
                    var graph = window.GetVisualDescendants().OfType<LiberaFx.Views.Graph.GraphEditorView>().First(item => item.IsEffectivelyVisible);
                    Console.WriteLine($"Inspector {inspector.Bounds.Width:F0}, graph {graph.Bounds.Width:F0} wide in a window of {window.ClientSize.Width:F0} at {window.RenderScaling:P0}, share {ratio}.");
                    Require(inspector.Bounds.Width >= DockFactory.LeastInspectorWidth - 8, $"The Inspector is {inspector.Bounds.Width:F0} wide.");
                    Require(graph.Bounds.Width >= DockFactory.LeastDocumentWidth - 8, $"The graph is {graph.Bounds.Width:F0} wide.");
                    if (ratio < .5 && scale is 1 or 0) Picture(window, "least-window");
                }
            }

            // In a window of its own.
            var tool = factory.Tools.OfType<NodePropertiesPaneViewModel>().First();
            factory.EnableFloatingWindows();
            factory.FloatDockable(tool);
            Pump(window);
            var host = factory.HostWindows.OfType<Window>().Single(item => item.GetVisualDescendants().OfType<NodePropertiesView>().Any());
            host.Width = 150;
            for (var pass = 0; pass < 10; pass++) { Pump(host); Thread.Sleep(20); }
            var view = host.GetVisualDescendants().OfType<NodePropertiesView>().First();
            Console.WriteLine($"Inspector {view.Bounds.Width:F0} wide in a window of its own, {host.ClientSize.Width:F0}.");
            Require(view.Bounds.Width >= DockFactory.LeastInspectorWidth - 8, $"The floating Inspector is {view.Bounds.Width:F0} wide.");
            host.Close();
        }
        finally { window.Close(); main.DisposeStorageFiles(); }
    }

    private static void WithInspector(double width, Action<Window, NodePropertiesView, GraphWorkspaceViewModel> look)
    {
        var graph = new GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        // One node of every kind that has values and may stand in an effect.
        foreach (var kind in GraphNodeDefinition.All.Where(node => node.Parameters.Any(item => !item.Hidden)).Select(node => node.Kind))
        {
            try { graph.CreateNode(kind); }
            catch (Exception error) when (error is InvalidOperationException or ArgumentException) { }
        }
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Width = width, Height = 1400, Content = view };
        window.Show();
        try { Pump(window); look(window, view, graph); }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 4; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    private static readonly HashSet<string> Faults = [];

    private static void Expect(bool good, string problem)
    {
        if (!good) Faults.Add(problem);
    }

    private static void Require(bool good, string problem)
    {
        if (!good) throw new InvalidOperationException(problem);
    }
}
