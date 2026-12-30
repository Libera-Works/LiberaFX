using System.Reflection;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

/// <summary>#599: a row of a list is as high as a row of the Inspector; Find Anything and the node search have one line for an entry.</summary>
internal static class ListRowTests
{
    // The height that a row had in the theme is only measured, for a comparison: LIBERAFX_LIST_ROWS_MEASURE=1 checks nothing.
    private static readonly bool Measure = Environment.GetEnvironmentVariable("LIBERAFX_LIST_ROWS_MEASURE") == "1";
    private const string NotDrawnRenderer = "Godot/compatibility";
    private const string Name = "Ribbon width that follows the speed of the particle and the distance to the camera of the player";
    private const string Detail = "ReferenceFire.lfxproj / Effect Graph / Flame body / Spawn / Curves / Width over the life of the particle";

    public static void Run()
    {
        _ = new ThemeSettingsService();
        FindAnything();
        NodeSearch();
        OtherLists();
        Console.WriteLine("List rows: heights, one line for an entry, keys, double click, mark and names are right.");
    }

    private static void FindAnything()
    {
        var main = new MainViewModel();
        var ran = 0;
        var window = new AnythingSearchWindow(main, [
            AnythingSearchWindow.Item("test/long", "Search.Node", Name, Detail, () => ++ran) with { IsFavorite = true },
            AnythingSearchWindow.Item("test/short", "Search.Panel", "Zzz short", "", () => ran += 10)]);
        window.Show();
        try
        {
            var query = window.GetVisualDescendants().OfType<TextBox>().Single();
            var list = window.GetVisualDescendants().OfType<ListBox>().Single();
            foreach (var scale in Scales)
            {
                if (scale > 0) InputHeightTests.Scale(window, scale);
                (window.Width, window.Height) = (760, 500);
                query.Text = "e";
                Pump(window);
                Heights("Find Anything", window, list);
                query.Text = "ribbon width that follows";
                Pump(window);
                if (list.Items.FirstOrDefault() is not AnythingSearchItem { Id: "test/long" }) throw new InvalidOperationException("The long entry was not found.");
                Whole(list, Name, Detail, LocalizationService.Shared.Get("Search.Node"));
                query.Text = "";
                Pump(window);
                query.Text = "ribbon";
                Pump(window);
                if (scale is 0 or 1.25) Picture(window, "find-anything");
            }
            query.Text = "zzz";
            Pump(window);
            Key(query, Avalonia.Input.Key.Down);
            Require(list.SelectedIndex == 1, "The keys do not select.");
            Key(query, Avalonia.Input.Key.Up);
            Require(list.SelectedItem is AnythingSearchItem { Id: "test/short" }, $"The keys select {(list.SelectedItem as AnythingSearchItem)?.Id} of {list.ItemCount}.");
            var container = list.ContainerFromIndex(0)!;
            Require(ControlAutomationPeer.CreatePeerForElement(container).GetName() == "Zzz short, " + LocalizationService.Shared.Get("Search.Panel"), $"A screen reader gets \"{ControlAutomationPeer.CreatePeerForElement(container).GetName()}\".");
            list.RaiseEvent(new TappedEventArgs(InputElement.DoubleTappedEvent, Pointer(container)));
            Pump(window);
            Require(ran == 10 && !window.IsVisible, "A double click does not run the entry.");
        }
        finally { window.Close(); main.DisposeStorageFiles(); }
    }

    private static void NodeSearch()
    {
        var main = new MainViewModel();
        var graph = main.RequireGraph();
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 900, Height = 700 };
        window.Show();
        try
        {
            // The popup has the scale of the monitor: it is opened once for the keys and the double click, then its content is measured in a window.
            var popup = view.FindControl<Popup>("NodeSearchPopup")!;
            var query = view.FindControl<TextBox>("NodeSearchBox")!;
            var list = view.FindControl<ListBox>("NodeSearchResults")!;
            Pump(window);
            typeof(GraphEditorView).GetMethod("ShowNodeSearch", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(view, [new Point(120, 120)]);
            query.Text = "a";
            Pump(window);
            Heights("Node search", TopLevel.GetTopLevel(list)!, list);
            Key(query, Avalonia.Input.Key.Down);
            Require(list.SelectedIndex == 1, "The keys do not select.");
            query.Text = "Scalar F-Curve";
            Pump(window);
            var count = graph.Nodes.Count;
            list.RaiseEvent(new TappedEventArgs(InputElement.DoubleTappedEvent, Pointer(list)));
            Pump(window);
            Require(graph.Nodes.Count == count + 1 && !popup.IsOpen, "A double click does not add the node.");

            var content = popup.Child!;
            popup.Child = null;
            var own = new Window { Width = 500, Height = 420, Content = content };
            own.Show();
            try
            {
                query.Text = "a";
                foreach (var scale in Scales)
                {
                    if (scale > 0) InputHeightTests.Scale(own, scale);
                    (own.Width, own.Height) = (500, 420);
                    // A long name, a long group and a node that is not drawn.
                    var entries = NodeCatalogViewModel.BuildEntries(graph, null, null).OrderByDescending(entry => entry.Name.Length + entry.Group.Length).Take(9).ToArray();
                    entries[1] = new NodeCatalogEntryViewModel(GraphNodeDefinition.All.First(item => item.Kind == GraphNodeKind.FloatFCurve)) { NotDrawn = NotDrawn(graph) };
                    list.ItemsSource = entries;
                    list.SelectedIndex = 0;
                    Pump(own);
                    Heights("Node search with a mark", own, list);
                    if (scale is 0 or 1.25) Picture(content, "node-search");
                    Whole(list, entries[0].Name, entries[0].Group);
                    if (scale is 0 or 1.25)
                    {
                        list.ItemsSource = NodeCatalogViewModel.BuildEntries(graph, null, null).Where(entry => entry.Name.StartsWith("Enum Select", StringComparison.Ordinal)).ToArray();
                        list.SelectedIndex = 0;
                        Pump(own);
                        Picture(content, "node-search-enum");
                        list.ItemsSource = entries;
                        list.SelectedIndex = 0;
                        Pump(own);
                    }
                    Require(list.ContainerFromIndex(1)!.GetVisualDescendants().OfType<NotDrawnMark>().Single() is { IsVisible: true, Jumps: false }, "The mark of a node that is not drawn is missing.");
                    Require(list.ContainerFromIndex(0)!.GetVisualDescendants().OfType<NotDrawnMark>().Single() is { IsVisible: false }, "A node that is drawn has the mark.");
                }
            }
            finally { own.Close(); }
            Distinct();
        }
        finally { window.Close(); main.DisposeStorageFiles(); }
    }

    /// <summary>With the names of all nodes, in English and in Japanese, no two rows look the same, in the popup and in Find Anything.</summary>
    private static void Distinct()
    {
        var text = LocalizationService.Shared;
        var (language, nodeLanguage) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var each in text.Languages)
            {
                text.SelectedLanguage = each;
                text.SelectedNodeLanguage = each;
                var main = new MainViewModel();
                var find = new AnythingSearchWindow(main);
                var popup = new Window { Width = 480, Height = 400 };
                try
                {
                    var graph = main.RequireGraph();
                    // The popup offers what fits in the open graph; with a wire in the hand also the conversions.
                    var nodes = GraphNodeDefinition.AuthoringCore.Where(node => !GraphConversionRegistry.IsNeverListed(node.Kind)).Select(node => (Entry: new NodeCatalogEntryViewModel(node), Places: node.Places.Usable))
                        .Concat(graph.GroupAssets!.Assets.Select(asset => (Entry: new NodeCatalogEntryViewModel(asset, graph.GroupAssets), Places: NodePlaces.All.Usable)));
                    popup.Show();
                    // The border and the padding of the popup, of a row, and the bar at the side.
                    Look("the node search", popup, 480 - 18 - 16 - 14, nodes.Select(node => (new SearchRow(new NotDrawnMark { Jumps = false }, node.Entry.Name, "", node.Entry.Group), node.Places)));
                    var items = (IReadOnlyList<AnythingSearchItem>)typeof(AnythingSearchWindow).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(find)!;
                    Look("Find Anything", popup, 760 - 24 - 16 - 14, items.Select(item => (new SearchRow(null, item.Name, item.Detail, item.Category), NodePlaces.All.Usable)));
                }
                finally { popup.Close(); main.DisposeStorageFiles(); }

                void Look(string what, Window window, double width, IEnumerable<(SearchRow Row, IEnumerable<NodePlace> Places)> made)
                {
                    var rows = made.ToArray();
                    var panel = new StackPanel { Width = width };
                    panel.Children.AddRange(rows.Select(item => item.Row));
                    window.Content = new ScrollViewer { Content = panel };
                    Pump(window);
                    var cut = 0;
                    var problems = new List<string>();
                    var seen = new Dictionary<(string, NodePlace), string>();
                    foreach (var (row, places) in rows)
                    {
                        var parts = row.Children.OfType<TextBlock>().ToArray();
                        if (parts[0].Text!.Contains('…')) cut++;
                        // Of a text that is cut at its end only the parts that are whole count.
                        var shown = string.Join(" | ", parts.Where(part => part == parts[0] || part.Opacity > 0 && !part.TextLayout.TextLines[0].HasCollapsed).Select(part => part.Text));
                        var whole = (string)ToolTip.GetTip(row)!;
                        foreach (var place in places)
                            if (!seen.TryAdd((shown, place), whole))
                                problems.Add($"Two rows of {what} look the same in {each.Id}: \"{shown}\": {whole.ReplaceLineEndings(" | ")} and {seen[(shown, place)].ReplaceLineEndings(" | ")} in {place}.");
                    }
                    Require(problems.Count == 0, string.Join(Environment.NewLine, problems));
                    Require(rows.Length > 400, $"Only {rows.Length} rows of {what}.");
                    Console.WriteLine($"{what}, {each.Id}: {rows.Length} rows look different; {cut} names are cut.");
                }
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodeLanguage); }
    }

    // A GPU particle in a renderer without it.
    private static NotDrawnState NotDrawn(GraphWorkspaceViewModel graph)
    {
        var before = TargetRenderers.Current;
        try
        {
            TargetRenderers.Current = [new(NotDrawnRenderer)];
            graph.RefreshTypeDiagnostics();
            return GraphNodeDefinition.All.Select(node => graph.NotDrawnKind(node)).First(state => state is { IsNotDrawn: true })!;
        }
        finally { TargetRenderers.Current = before; graph.RefreshTypeDiagnostics(); }
    }

    // The same row in the lists, drop-downs and menus that have the row of the theme.
    private static void OtherLists()
    {
        var main = new MainViewModel();
        var combo = new ComboBox { ItemsSource = new[] { "One", "Two", "Three" }, SelectedIndex = 0 };
        var menu = new MenuItem { Header = "Menu", ItemsSource = new[] { new MenuItem { Header = "First" }, new MenuItem { Header = "Second" } } };
        var catalog = new NodeCatalogView { DataContext = new NodeCatalogViewModel(new ActiveGraphProvider(main.RequireGraph())), Height = 400 };
        var tree = new TreeView { ItemsSource = new[] { new TreeViewItem { Header = "Leaf" } } };
        var window = new Window { Width = 400, Height = 700, Content = new StackPanel { Children = { new Menu { ItemsSource = new[] { menu } }, combo, tree, catalog } } };
        window.Show();
        try
        {
            foreach (var scale in Scales)
            {
                if (scale > 0) InputHeightTests.Scale(window, scale);
                (window.Width, window.Height) = (400, 700);
                combo.IsDropDownOpen = true;
                Pump(window);
                Row("Drop-down", window, combo.ContainerFromIndex(1)!);
                combo.IsDropDownOpen = false;
                menu.Open();
                Pump(window);
                Row("Menu", window, (Control)menu.Items[0]!);
                menu.Close();
                Row("Tree", window, (Control)tree.Items[0]!);
                Row("Node List", window, catalog.GetVisualDescendants().OfType<Border>().First(item => item.Classes.Contains("catalog-item")), 3);
            }
        }
        finally { window.Close(); main.DisposeStorageFiles(); }
    }

    private static double[] Scales => OperatingSystem.IsWindows() ? [1, 1.25, 1.5] : [0];

    private static void Row(string what, TopLevel window, Control row, double more = 1.4)
    {
        Console.WriteLine($"{what}: a row is {row.Bounds.Height:F1} high at {window.RenderScaling:P0}.");
        Require(row.Bounds.Height > 20 && row.Bounds.Height < InputSize.RowHeight + more, $"A row of {what} is {row.Bounds.Height:F1} high.");
    }

    private static void Heights(string what, TopLevel window, ListBox list)
    {
        var rows = list.GetVisualDescendants().OfType<ListBoxItem>().Where(item => item.IsEffectivelyVisible).ToArray();
        var heights = rows.Select(row => row.Bounds.Height).Distinct().Order().ToArray();
        Console.WriteLine($"{what}: {rows.Length} rows, {string.Join(" and ", heights.Select(height => height.ToString("F1")))} high at {window.RenderScaling:P0}.");
        Require(rows.Length > 3 && heights[0] >= InputSize.RowHeight - .4 && heights[^1] <= InputSize.RowHeight + .8 && heights[^1] - heights[0] < .7, $"The rows of {what} are not {InputSize.RowHeight} high.");
        Require(rows.SelectMany(row => row.GetVisualDescendants().OfType<TextBlock>()).All(text => text.TextLayout.TextLines.Count <= 1), $"An entry of {what} has two lines.");
    }

    // Every part is in the tooltip and in the name for a screen reader, and nothing lies over something else.
    private static void Whole(ListBox list, params string[] parts)
    {
        if (Measure) return;
        var row = list.ContainerFromIndex(0)!;
        var texts = row.GetVisualDescendants().OfType<TextBlock>().Where(text => text.Opacity > 0).ToArray();
        var tip = (ToolTip.GetTip(row.GetVisualDescendants().OfType<SearchRow>().Single()) as string ?? "").Split(Environment.NewLine);
        var name = ControlAutomationPeer.CreatePeerForElement(row).GetName() ?? "";
        foreach (var part in parts)
        {
            Require(tip.Any(line => line.EndsWith(part, StringComparison.Ordinal)), $"The tooltip does not have \"{part}\".");
            Require(name.Contains(part, StringComparison.Ordinal), $"A screen reader does not get \"{part}\".");
        }
        var places = texts.Select(text => new Rect(text.TranslatePoint(default, row)!.Value, text.Bounds.Size)).OrderBy(place => place.X).ToArray();
        Require(places.All(place => place.Width > 20) && places[^1].Right <= row.Bounds.Width && places.Zip(places.Skip(1)).All(pair => pair.First.Right <= pair.Second.X + .01), "The parts of an entry lie over each other.");
    }

    private static PointerEventArgs Pointer(Visual at) => new(InputElement.PointerMovedEvent, at, new Avalonia.Input.Pointer(1, PointerType.Mouse, true), TopLevel.GetTopLevel(at), default, 0, PointerPointProperties.None, KeyModifiers.None);

    private static void Key(InputElement at, Key key) => at.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key });

    private static void Picture(Control control, string name)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_PARAMETER_ROW_PICTURES") is not { Length: > 0 } folder) return;
        Directory.CreateDirectory(folder);
        var scale = TopLevel.GetTopLevel(control)!.RenderScaling;
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)(control.Bounds.Width * scale), (int)(control.Bounds.Height * scale)), new Vector(96 * scale, 96 * scale));
        bitmap.Render(control);
        bitmap.Save(System.IO.Path.Combine(folder, name + (Measure ? "-before" : "") + ".png"), PngBitmapEncoderOptions.Default);
    }

    private static void Pump(TopLevel window)
    {
        for (var pass = 0; pass < 4; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    private static void Require(bool good, string problem)
    {
        if (!good && !Measure) throw new InvalidOperationException(problem);
    }
}
