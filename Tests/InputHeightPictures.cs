using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

/// <summary>A card, the Inspector and one input as pictures, and where the digits stand in an input (#598).</summary>
internal static class InputHeightPictures
{
    /// <summary>The rows of pixels in a box of one line: free above the digits, the digits, free below them. The border is not counted.</summary>
    internal readonly record struct Middle(int Above, int Digits, int Below, double Box)
    {
        public override string ToString() => $"box {Box:0.##}, above {Above}, digits {Digits}, below {Below}";
    }

    // Digits have no tails, so their ink is the same from the first to the last row for every number.
    internal static Middle Measure(TextBox box)
    {
        var scale = TopLevel.GetTopLevel(box)!.RenderScaling;
        var size = new PixelSize((int)Math.Round(box.Bounds.Width * scale), (int)Math.Round(box.Bounds.Height * scale));
        using var bitmap = new RenderTargetBitmap(size, new Vector(96 * scale, 96 * scale));
        bitmap.Render(box);
        var pixels = new byte[size.Width * size.Height * 4];
        unsafe
        {
            fixed (byte* data = pixels) bitmap.CopyPixels(new PixelRect(size), (nint)data, pixels.Length, size.Width * 4);
        }
        var border = (int)Math.Max(1, Math.Round(scale));
        // The colour of the free space: in the middle of the row, just inside the border.
        int At(int x, int y) => (y * size.Width + x) * 4;
        var edge = border + 1;
        var (first, last) = (-1, -1);
        for (var y = border; y < size.Height - border; y++)
        {
            var strongest = 0;
            // Away from the round corners.
            for (var x = 4 * edge; x < size.Width - 4 * edge; x++)
                for (var c = 0; c < 4; c++)
                    strongest = Math.Max(strongest, Math.Abs(pixels[At(x, y) + c] - pixels[At(3 * edge, size.Height / 2) + c]));
            if (strongest < 60) continue;
            if (first < 0) first = y;
            last = y;
        }
        return first < 0 ? new(0, 0, 0, box.Bounds.Height) : new(first - border, last - first + 1, size.Height - border - 1 - last, box.Bounds.Height);
    }

    public static void Write(string folder)
    {
        _ = new ThemeSettingsService();
        FontManager.Current.AddFontCollection(new Avalonia.Fonts.Inter.InterFontCollection()); // as Program.cs of the editor
        // LIBERAFX_INPUT_HEIGHTS "24 22:0": heights, and the space above the text, in place of those of InputSize.
        var resources = Application.Current!.Resources;
        foreach (var size in (Environment.GetEnvironmentVariable("LIBERAFX_INPUT_HEIGHTS") ?? "").Split(' ').Select(item => item.Split(':')))
        {
            var where = Path.Combine(folder, size[0].Length > 0 ? size[0] : "now");
            Directory.CreateDirectory(where);
            if (size[0].Length > 0) resources["EditorInputHeight"] = double.Parse(size[0], System.Globalization.CultureInfo.InvariantCulture);
            if (size.Length > 1) resources["EditorInputPadding"] = new Thickness(6, double.Parse(size[1], System.Globalization.CultureInfo.InvariantCulture));
            Console.WriteLine($"== {where}");
            One(where);
            Letters(where);
            Pair(where);
            Card(where);
            Inspector(where);
        }
    }

    private static void One(string folder)
    {
        foreach (var font in new[] { "", "Inter", "Segoe UI", "Yu Gothic UI", "Meiryo UI" })
        {
            var boxes = new StackPanel { Spacing = 8, Margin = new Thickness(8) };
            var number = new TextBox { Text = "0123456789", Width = 110 };
            var spinner = new NumericUpDown { Value = 123456789, Width = 170, FormatString = "0" };
            var bare = new NumericUpDown { Value = 123456789, Width = 110, ShowButtonSpinner = false, FormatString = "0" };
            boxes.Children.AddRange([number, spinner, bare]);
            var window = new Window { Width = 190, Height = 125, Content = boxes };
            if (font.Length > 0) window.FontFamily = font == "Inter" ? new FontFamily("fonts:Inter#Inter") : new FontFamily(font);
            if (font.Length > 0) window.Resources["EditorInputPadding"] = InputSize.PaddingFor(window.FontFamily, ThemeSettings.DefaultFontSize);
            window.Show();
            try
            {
                Pump(window);
                foreach (var (name, control) in new (string, Control)[] { ("TextBox", number), ("NumericUpDown", spinner), ("NumericUpDown without buttons", bare) })
                {
                    var box = control as TextBox ?? control.GetVisualDescendants().OfType<TextBox>().First();
                    var line = box.GetVisualDescendants().OfType<Avalonia.Controls.Presenters.TextPresenter>().First();
                    Console.WriteLine($"{(font.Length == 0 ? "default font " + FontManager.Current.DefaultFontFamily.Name : font)}, {name}: {Measure(box)}; whole control {control.Bounds.Height:0.##}, line of text {line.Bounds.Height:0.##}");
                }
                if (font.Length == 0) Save(boxes, Path.Combine(folder, "input.png"), 6);
            }
            finally { window.Close(); }
        }
    }

    // Tails, accents and Japanese letters, with a selection and with the caret, in three fonts and three scales of the screen.
    private static void Letters(string folder)
    {
        const string words = "gjpqy \u00c9 ぱぶプ漢字鷹";
        foreach (var font in new[] { "", "Yu Gothic UI", "Meiryo UI" })
            foreach (var scale in new[] { 1, 1.25, 1.5 })
            {
                var chosen = new TextBox { Text = words, Width = 190 };
                var typed = new TextBox { Text = words, Width = 190 };
                var number = new NumericUpDown { Value = 1234567, Width = 190, FormatString = "0" };
                var list = new ComboBox { ItemsSource = new[] { words }, SelectedIndex = 0, Width = 190 };
                var check = new CheckBox { Content = words, IsChecked = true };
                var window = new Window { Width = 220, Height = 220, Content = new StackPanel { Spacing = 8, Margin = new Thickness(8), Children = { chosen, typed, number, list, check } } };
                if (font.Length > 0)
                {
                    window.FontFamily = new FontFamily(font);
                    window.Resources["EditorInputPadding"] = InputSize.PaddingFor(window.FontFamily, ThemeSettings.DefaultFontSize);
                }
                window.Show();
                try
                {
                    InputHeightTests.Scale(window, scale);
                    var name = $"letters-{(font.Length > 0 ? font : "Segoe UI")}-{scale * 100:0}-";
                    foreach (var (control, part) in new (Control, string)[] { (chosen, "1"), (typed, "2"), (number, "3"), (list, "4"), (check, "5") })
                    {
                        if (control is TextBox box)
                        {
                            box.Focus();
                            Pump(window);
                            box.CaretIndex = 5;
                            if (box == chosen) (box.SelectionStart, box.SelectionEnd) = (2, 9);
                        }
                        Pump(window);
                        Save(control, Path.Combine(folder, name + part + ".png"), 4);
                        var scroll = control.GetVisualDescendants().OfType<ScrollViewer>().FirstOrDefault(item => item.Name == "PART_ScrollViewer");
                        Console.WriteLine($"{name}{part} {control.GetType().Name}: {control.Bounds.Height:0.##}" + (scroll is null ? "" : $", text {scroll.Extent.Height:0.##} in {scroll.Viewport.Height:0.##}"));
                    }
                }
                finally { window.Close(); }
            }
    }

    // A text and a number in one row: one height, one line of letters.
    private static void Pair(string folder)
    {
        var text = new TextBox { Text = "Sparks 0123 火花" };
        var number = new TextBox { Text = "0123.45" };
        var arrows = new NumericUpDown { Value = 1234, FormatString = "0" };
        var row = new Grid { ColumnDefinitions = new("130,8,80,8,120"), Margin = new Thickness(8), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Top };
        foreach (var (control, column) in new (Control, int)[] { (text, 0), (number, 2), (arrows, 4) })
        {
            Grid.SetColumn(control, column);
            row.Children.Add(control);
        }
        var window = new Window { Width = 380, Height = 60, Content = row };
        window.Show();
        try
        {
            Pump(window);
            Save(row, Path.Combine(folder, "pair.png"), 6);
            Console.WriteLine($"pair: text box {text.Bounds.Height:0.##}, number box {number.Bounds.Height:0.##}, with arrows {arrows.Bounds.Height:0.##}");
        }
        finally { window.Close(); }
    }

    private static void Card(string folder)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(new GraphNodeKind(CardKind()), 60, 60);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1200, Height = 900, Content = view };
        window.Show();
        try
        {
            Pump(window);
            var card = view.GetVisualDescendants().OfType<GraphNodeView>().Single(item => item.DataContext == graph.GetNode(node.Id));
            Save(card, Path.Combine(folder, "card.png"), 2);
            Console.WriteLine($"card {node.Definition.Kind.Value}: {card.Bounds.Size}, layout reckons {LiberaFx.Services.Project.GraphFlowLayout.Bounds(graph.GetNode(node.Id)).Size}");
        }
        finally { window.Close(); }
    }

    // Numbers, and a vector.
    private static string CardKind()
    {
        var kinds = GraphNodeDefinition.All.Where(item => item.InputPorts is { Count: >= 3 and <= 6 } ports &&
            ports.Count(port => item.Parameters.Any(value => value.Id == port.Id && value.Type == "float")) >= 3 &&
            ports.Any(port => item.Parameters.Any(value => value.Id == port.Id && value.Type == "vector3"))).Select(item => item.Kind.Value).ToArray();
        Console.WriteLine("cards with numbers and a vector: " + string.Join(", ", kinds));
        return kinds[0];
    }

    private static void Inspector(string folder)
    {
        var main = new MainViewModel();
        var window = new MainWindow { Width = 1800, Height = 1200, DataContext = main };
        window.Show();
        try
        {
            var open = main.OpenLocalProjectAsync(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj"));
            while (!open.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            open.GetAwaiter().GetResult();
            main.ShowDockPanel("Properties");
            var graph = main.RequireGraph();
            // One with as many kinds of input as there are, and one with a check box.
            foreach (var (name, type) in new[] { ("inspector", "vector3"), ("inspector-check-box", "bool") })
            {
                var node = GraphNodeDefinition.All.Where(kind => kind.Parameters.Any(item => item.Type == type && !item.Hidden && !item.Advanced))
                    .OrderByDescending(Kinds).ThenBy(kind => kind.Parameters.Count).Select(kind =>
                    {
                        try { return graph.CreateNode(kind.Kind, 60, 60); }
                        catch (InvalidOperationException) { return null; } // not in this graph
                    }).First(item => item is not null)!;
                graph.SelectNode(node);
                Pump(window);
                var view = window.GetVisualDescendants().OfType<NodePropertiesView>().First(item => item.IsEffectivelyVisible);
                Console.WriteLine($"{name}: {node.Definition.Kind.Value}, {view.Bounds.Size}");
                Save(view, Path.Combine(folder, name + ".png"), 2);
            }
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    // How many of these it shows: a number, a vector, a check box, a combo box.
    private static int Kinds(GraphNodeDefinition kind)
    {
        var shown = kind.Parameters.Where(item => !item.Hidden && !item.Advanced && item.EnabledWhen is null).ToArray();
        return shown.Length > 12 ? 0 : (shown.Any(item => item.Type == "float") ? 1 : 0) + (shown.Any(item => item.Type == "vector3") ? 1 : 0) + (shown.Any(item => item.Type == "bool") ? 1 : 0) +
            (shown.Any(item => item.Type.StartsWith("enum", StringComparison.Ordinal) || item.Editor?.Kind == "choices") ? 1 : 0);
    }

    // The part of the window, with what is behind it. Every pixel of the screen becomes zoom x zoom.
    private static void Save(Control control, string file, int zoom)
    {
        var window = TopLevel.GetTopLevel(control)!;
        var scale = window.RenderScaling * zoom;
        using var whole = new RenderTargetBitmap(new PixelSize((int)Math.Ceiling(window.Bounds.Width * scale), (int)Math.Ceiling(window.Bounds.Height * scale)), new Vector(96 * scale, 96 * scale));
        whole.Render(window);
        var at = control.TranslatePoint(default, window)!.Value;
        var size = new PixelSize((int)Math.Ceiling(control.Bounds.Width * scale), (int)Math.Ceiling(control.Bounds.Height * scale));
        using var part = new RenderTargetBitmap(size);
        using (var context = part.CreateDrawingContext())
            context.DrawImage(whole, new Rect(at * scale, control.Bounds.Size * scale), new Rect(0, 0, size.Width, size.Height));
        part.Save(file, PngBitmapEncoderOptions.Default);
    }

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 4; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
