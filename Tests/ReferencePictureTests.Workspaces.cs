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
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;

/// <summary>#363: the pictures where cards are built in code: the nodes of a GPU stage and the Fields.</summary>
internal static partial class ReferencePictureTests
{
    // No sample stores the places of its kernel nodes, so what is measured here is GpuGraphLayout with the real cards.
    private static void Kernels(string? output)
    {
        _ = new ThemeSettingsService();
        var seen = 0;
        foreach (var name in new[] { "GpuFireworks", "GpuPointSetBand", "GpuRibbonDust" })
        {
            var sample = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(ParticleSamples.Create(name));
            foreach (var particle in sample.Nodes.Where(node => node.Kind.Value == "GpuParticle"))
                foreach (var kernel in GpuParticleEditorService.ReadProgram(particle).Kernels.Where(kernel => kernel.Nodes.Any(GpuGraphLayout.ShowsPointSet)))
                {
                    seen++;
                    Kernel(sample, particle, kernel, output is null ? null : Path.Combine(output, $"gpu-{name}-{particle.Name}-{kernel.Id}.png"));
                }
        }
        Require(seen >= 4, $"The samples have stages with a Point Set: {seen}.");
    }

    private static void Kernel(GraphSnapshot sample, GraphNodeSnapshot particle, KernelGraph kernel, string? file)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(sample);
        graph.EnterLayer(GraphLayer.Effect);
        var view = new GpuWorkspaceView();
        var window = new Window { Width = 1600, Height = 1000, Content = view };
        try
        {
            view.Open(graph, particle.Id);
            window.Show();
            view.Workspace!.EnterKernel(kernel.Id);
            var with = kernel.Nodes.Where(GpuGraphLayout.ShowsPointSet).Select(node => node.Id).ToArray();
            Border[] Cards() => [.. view.GetVisualDescendants().OfType<Border>().Where(border => border.Tag is string id && kernel.Nodes.Any(node => node.Id == id))];
            ReferencePictureView[] Shown() => [.. Cards().Where(card => with.Contains((string)card.Tag!)).SelectMany(card => card.GetVisualDescendants().OfType<ReferencePictureView>())];
            Until(window, () => Shown() is { } shown && shown.Length == with.Length && shown.All(item => item.DataContext is CardReference shows && (shows.Picture is not null || shows.Text is { Length: > 0 })));
            var pictures = Shown().Select(item => (CardReference)item.DataContext!).ToArray();
            Require(pictures.Length == with.Length && pictures.All(item => item.Picture is not null || item.Text == LocalizationService.Shared.Get("PictureNodes.Reference.WhilePlaying")), $"{particle.Name}/{kernel.Id}: every node with a Point Set shows it, or says that its points come while playing: {string.Join(", ", pictures.Select(item => item.Name + " " + item.Text))}.");
            var boxes = Cards().Select(card => (Node: kernel.Nodes.Single(node => node.Id == (string)card.Tag!), card.Bounds.Size))
                .Select(card => (card.Node, Box: new Rect(new Point(view.Workspace.GetPosition(card.Node).X, view.Workspace.GetPosition(card.Node).Y), card.Size))).ToArray();
            for (var i = 0; i < boxes.Length; i++)
                for (var j = i + 1; j < boxes.Length; j++)
                    Require(!boxes[i].Box.Intersects(boxes[j].Box), $"{particle.Name}/{kernel.Id}: {boxes[i].Node.Op} and {boxes[j].Node.Op} overlap by {boxes[i].Box.Intersect(boxes[j].Box).Size}.");
            foreach (var (node, box) in boxes.Where(item => with.Contains(item.Node.Id)))
                Console.WriteLine($"{particle.Name}/{kernel.Id}: {node.Op} is {box.Height:0} high, the layout counts {GpuGraphLayout.NodeHeight(node):0}; nearest card below {boxes.Where(item => item.Box.Y > box.Y && item.Box.X < box.Right && item.Box.Right > box.X).Select(item => item.Box.Y - box.Bottom).DefaultIfEmpty(-1).Min():0}.");
            if (file is null) return;
            typeof(GpuWorkspaceView).GetMethod("SelectVisualNode", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.Invoke(view, [with[0], false]);
            typeof(GpuWorkspaceView).GetMethod("OnFrame", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.Invoke(view, [null, null]);
            Until(window, () => false, seconds: .3);
            SaveView(view, file);
        }
        finally { view.CloseWorkspace(); window.Close(); }
    }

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
        var sample = ParticleSamples.Create("GpuRibbonDust");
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
                    Require(row.GetVisualDescendants().OfType<EditorIconView>().All(icon => ReferenceEquals(icon.Stroke, PointPicture.Quiet)), $"{scheme}: an icon on the dark box keeps its light colour.");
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
