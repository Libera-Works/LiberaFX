using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

/// <summary>
/// The Inspector of a group: every value can be told from the others by its name, the node that it comes from stands once above its
/// values, and "where it can be used" is one quiet line at the end. What is folded is one line of text in the whole editor.
/// </summary>
internal static class InspectorGroupTests
{
    /// <summary>With a folder it writes a picture of the Inspector of the standard group Billboard in two languages, before it looks at anything.</summary>
    public static void Run(string? folder)
    {
        _ = new ThemeSettingsService();
        var text = LocalizationService.Shared;
        var original = text.SelectedLanguage;
        var root = Path.Combine(AppDataDirectory.Root, "inspector-group");
        try
        {
            using var catalog = new GroupAssetCatalog(new TeamProfilesService(Path.Combine(root, "profiles.json")));
            var mistakes = new List<string>();
            foreach (var language in new[] { "ja", "en" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
                graph.InitializeFromSnapshot(new GraphSnapshot([StandardModuleInstance.Create(StandardModules.BillboardId, Guid.NewGuid(), null, 0, 0).Node], []));
                Look(graph, folder is null ? null : Path.Combine(folder, $"billboard-{language}.png"), mistakes, shown =>
                {
                    Check(shown.Names.Length == 8 && shown.Names.Distinct().Count() == 8, $"Eight values with eight names, not {string.Join(", ", shown.Names)}.");
                    Check(!shown.Names.Any(name => name.StartsWith("Orientation", StringComparison.Ordinal)) && shown.Headings.Length == 0, "Where all the values are of one kind, that kind is not written at each of them.");
                    Check(shown.Names.All(name => shown.Tips[name].StartsWith(name, StringComparison.Ordinal)), "A name that is cut is whole in its tooltip.");
                    Check(!shown.Texts.Contains("1E-06"), "The smallest distance that counts is nothing that a person sets.");
                });
            }
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            var own = Own();
            Look(own, folder is null ? null : Path.Combine(folder, "own.png"), mistakes, shown =>
            {
                Check(shown.Names is ["Power", "A", "B", "A", "B"] && shown.Headings is ["First", "Second"], $"A node with more values stands once above them: {string.Join(", ", shown.Headings)} above {string.Join(", ", shown.Names)}.");
                var window = new GroupExposedEditorWindow(own, own.Nodes.Single().Id) { ShowActivated = false };
                window.Show();
                try
                {
                    var selector = window.FindControl<ComboBox>("ItemSelector")!;
                    var items = selector.ItemsSource!.Cast<object>().Select(item => item.ToString()!).ToArray();
                    Check(items is ["Power", "A — First", "B — First", "A — Second", "B — Second"], $"The list of \"{text.Get("Panels.ConfigureGroupItems")}\" has the same names: {string.Join(", ", items)}.");
                }
                finally { window.Close(); }
            });
            if (mistakes.Count > 0) throw new InvalidOperationException(string.Join(Environment.NewLine, mistakes));

            void Check(bool condition, string message) { if (!condition) mistakes.Add($"{text.SelectedLanguage.Id}: {message}"); }
        }
        finally { text.SelectedLanguage = original; }
    }

    // A group with a value node and two nodes of two values, all exposed from the inside.
    private static GraphWorkspaceViewModel Own()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var group = graph.CreateNode(GraphNodeKind.GraphGroup);
        var id = group.Id;
        if (!graph.EnterGraph(group)) throw new InvalidOperationException("Cannot enter the group.");
        void Expose(string kind, string name, params string[] values)
        {
            var node = graph.CreateNode(new GraphNodeKind(kind));
            graph.RenameNode(node, name);
            foreach (var value in values) graph.PublishGroupParameter(graph.GetNode(node.Id), value);
        }
        Expose("Float", "Power", "value");
        Expose("Add", "First", "a", "b");
        Expose("Add", "Second", "a", "b");
        graph.NavigateToGraph(0);
        graph.SelectNode(graph.GetNode(id));
        return graph;
    }

    private sealed record Shown(string[] Names, IReadOnlyDictionary<string, string> Tips, string[] Headings, string[] Texts);

    private static void Look(GraphWorkspaceViewModel graph, string? picture, List<string> mistakes, Action<Shown> check)
    {
        graph.SelectNode(graph.Nodes.Single());
        var view = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph)) };
        var window = new Window { Width = 480, Height = 640, Content = view, ShowActivated = false };
        window.Show();
        try
        {
            void Pump() { for (var frame = 0; frame < 5; frame++) { window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); } window.UpdateLayout(); }
            Pump();
            if (picture is not null)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(picture)!);
                using var bitmap = new RenderTargetBitmap(new PixelSize(480, 640));
                bitmap.Render(window);
                bitmap.Save(picture, PngBitmapEncoderOptions.Default);
            }
            void Check(bool condition, string message) { if (!condition) mistakes.Add(message); }
            T[] All<T>() where T : Visual => [.. view.GetVisualDescendants().OfType<T>().Where(item => item.IsEffectivelyVisible)];
            var hosts = All<ParameterEditorHost>();
            var names = hosts.Select(host => (NodeParameterEditorViewModel)host.DataContext!).ToArray();
            check(new([.. names.Select(item => item.Name)], names.DistinctBy(item => item.Name).ToDictionary(item => item.Name, item => item.NameTip),
                [.. All<TextBlock>().Where(block => block.Name == "ParameterHeading").Select(block => block.Text ?? "")], [.. All<TextBox>().Select(box => box.Text ?? "")]));

            var places = All<Expander>().SingleOrDefault(item => Equals(item.Header, LocalizationService.Shared.Get("NodeAvailability.GroupPlaces")));
            if (places is null) { mistakes.Add("The Inspector does not say where the group can be used."); return; }
            double Top(Visual item) => item.TranslatePoint(default, view)!.Value.Y;
            Check(!places.IsExpanded && places.Bounds.Height <= 24, $"Where a group can be used is one closed line of text, not {places.Bounds.Height:0} high.");
            Check(hosts.All(host => Top(host) < Top(places)), "It stands below the values.");
            var head = places.GetVisualDescendants().OfType<ToggleButton>().First();
            Check(head.Background is null or ISolidColorBrush { Color.A: 0 } or ISolidColorBrush { Opacity: 0 } && head.BorderThickness == default, "It is no box: it has no ground and no frame.");
            var closed = places.Bounds.Height;
            head.IsChecked = true;
            Pump();
            Check(places.IsExpanded && places.Bounds.Height > closed + 20 && All<CheckBox>().Length > 1, "Opened it shows the places.");
        }
        finally { window.Close(); }
    }
}
