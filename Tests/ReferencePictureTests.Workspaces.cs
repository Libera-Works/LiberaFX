using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;

/// <summary>#363: the pictures where cards are built in code: the Fields.</summary>
internal static partial class ReferencePictureTests
{
    // A Field derived from a curve Point Set, beside one that names a set that does not exist.
    private static void Fields(string? output)
    {
        GraphNodeSnapshot Derived(string name, string set, double y)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "WorldFieldDerived");
            return new(Guid.NewGuid(), definition.Kind, name, 0, y, definition.PortType, definition.PortCategory, Parameters:
            [
                new("fieldName", "string", JsonSerializer.SerializeToElement(name)), new("source", definition.Parameters.Single(item => item.Id == "source").Type, JsonSerializer.SerializeToElement(2d)),
                new("pointSet", "string", JsonSerializer.SerializeToElement(set))
            ]);
        }
        var sample = BundledSamples.Open("GpuRibbonDust");
        var curve = GraphLayers.Find(sample, GraphLayer.Attribute)!.ChildGraph!.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind).Select(PointSetTable.OutputName).First();
        sample = GraphLayers.Ensure(sample, GraphLayer.Field, out var layer);
        sample = sample with { Nodes = [.. sample.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([Derived("Along the path", curve, 0), Derived("Lost", "Nobody", 200)], []) } : node)] };
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(sample);
        graph.EnterLayer(GraphLayer.Field);
        var view = new LayerFlowView { DataContext = graph };
        var window = new Window { Width = 900, Height = 560, Content = view };
        window.Show();
        try
        {
            CardReference[] Shown() => [.. view.GetVisualDescendants().OfType<ReferencePictureView>().Select(item => item.DataContext).OfType<CardReference>()];
            Until(window, () => Shown() is { Length: 2 } both && both.Any(item => item.Picture is not null) && both.Any(item => item.Text is { Length: > 0 }));
            Require(Shown() is { Length: 2 } shown && shown.Single(item => item.Name == curve).Picture is not null && shown.Single(item => item.Name == "Nobody").Picture is null,
                "A Field derived from a curve shows it, and says when there is none.");
            if (output is not null) SaveView(view, Path.Combine(output, "cards-fields.png"));
        }
        finally { window.Close(); }
    }

    // Points that only the running effect or the game has: an icon of their kind, on the cards that name the set.
    private static void WhilePlaying(string? output)
    {
        (string Kind, EditorIcon Icon)[] kinds =
        [
            (PointSetTable.ParticlesKind, EditorIcon.Particles), (PointSetTable.EventsKind, EditorIcon.Burst), (PointSetTable.TopologyKind, EditorIcon.Topology),
            (PointSetTable.SkeletalMeshKind, EditorIcon.Skeleton), (PointSetTable.EngineSplineKind, EditorIcon.Spline), (PointSetTable.ExternalPointsKind, EditorIcon.Gamepad),
            (PointSetTable.EngineMeshKind, EditorIcon.Image)
        ];
        var sources = kinds.Select((kind, index) => Node(kind.Kind) with { X = 0, Y = index * 200 }).ToArray();
        var outputs = kinds.Select((kind, index) => Node(PointSetTable.OutputKind, Text("name", "Set " + index)) with { X = 400, Y = index * 200 }).ToArray();
        var root = GraphLayers.Ensure(new([], []), GraphLayer.Attribute, out var layer);
        root = root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([.. sources, .. outputs],
            [.. sources.Select((source, index) => new GraphConnectionSnapshot(source.Id, outputs[index].Id, "model", "points"))]) } : node)] };
        using var pictures = new ReferencePictures();
        var cards = kinds.Select((_, index) =>
        {
            var card = new CardReference(ReferencedResources.PointSet(root, "Set " + index));
            var shown = pictures.Get(card.Resource)!;
            card.Show(shown.Picture, shown.Problem ?? "");
            return card;
        }).ToArray();
        Require(cards.All(card => card.HasIcon) && cards.Select(card => card.Icon).SequenceEqual(kinds.Select(kind => kind.Icon)), "Each kind of points has its icon: " + string.Join(", ", cards.Select(card => card.Icon)));
        Require(cards.SkipLast(1).All(card => card.Text == LocalizationService.Shared.Get("PictureNodes.Reference.WhilePlaying")), "Points of the running effect say so in words too.");
        Require(!new CardReference(new(ReferencedKind.NotFound, "Nobody")).HasIcon, "A wrong name has no icon.");

        var row = new WrapPanel { Margin = new(8) };
        row.Bind(Panel.BackgroundProperty, row.GetResourceObservable("EffectSurfaceBrush"));
        foreach (var card in cards) row.Children.Add(new ReferencePictureView { DataContext = card, Margin = new(4) });
        var window = new Window { Width = 760, Height = 110, Content = row };
        window.Show();
        try
        {
            var theme = new ThemeSettingsService();
            var (before, language) = (theme.Current, LocalizationService.Shared.SelectedLanguage);
            foreach (var scheme in new[] { ThemeSettingsService.SmokyQuartz, ThemeSettingsService.Moonstone })
                foreach (var id in new[] { "en", "ja" })
                {
                    theme.Apply(before with { ColorScheme = scheme });
                    LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == id);
                    foreach (var card in cards.SkipLast(1)) card.Show(null, LocalizationService.Shared.Get("PictureNodes.Reference.WhilePlaying"));
                    Until(window, () => false, seconds: .4);
                    Require(row.GetVisualDescendants().OfType<EditorIconView>().Where(icon => icon.IsEffectivelyVisible).All(icon => ReferenceEquals(icon.Stroke, PointPicture.Quiet) == icon.Parent is not DockPanel),
                        $"{scheme}: an icon on the dark box keeps its light colour, and one in a line has the colour of the texts.");
                    if (output is not null) SaveView(row, Path.Combine(output, $"while-playing-{scheme}-{id}.png"));
                }
            theme.Apply(before);
            LocalizationService.Shared.SelectedLanguage = language;
        }
        finally { window.Close(); }
    }

    private static void Until(Window window, Func<bool> done, double seconds = 60)
    {
        var end = DateTime.UtcNow.AddSeconds(seconds);
        do { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); if (done()) return; Thread.Sleep(5); } while (DateTime.UtcNow < end);
    }

    private static void SaveView(Control view, string file)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)view.Bounds.Width, (int)view.Bounds.Height));
        bitmap.Render(view);
        bitmap.Save(file, PngBitmapEncoderOptions.Default);
    }
}
