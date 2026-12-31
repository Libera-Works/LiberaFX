using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.PointSets;

/// <summary>
/// Pages screenshots for Point Sets (#103), English and Japanese: the CpuMeshSurface Attribute Graph with its Point Set
/// Output selected, the particle system that reads the Point Set, the Point Set viewer, and the World Field and Topology
/// graphs of CpuPointSetTopology (its ring is the longest route).
/// </summary>
internal static class PointSetDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        _ = new ThemeSettingsService();
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var originalNodeLanguage = text.SelectedNodeLanguage;
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == language);
                var surface = ParticleSamples.Create("CpuMeshSurface");
                Layer(directory, $"point-set-attribute-graph-{language}.png", surface, GraphLayer.Attribute,
                    graph => graph.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind).Id);
                Layer(directory, $"point-set-emitter-{language}.png", surface, GraphLayer.Effect, null, workspace =>
                {
                    Enter(workspace, workspace.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Definition.Kind)));
                    Enter(workspace, workspace.Nodes.Single(node => CpuParticleSchema.Name(node.Definition.Kind) == "CpuParticleSpawn"));
                    workspace.SelectNode(workspace.Nodes.Single(node => node.Definition.TypeName == "PointSetSample"));
                });
                Viewer(directory, $"point-set-viewer-{language}.png", surface);
                CurveViewer(directory, $"point-set-curve-viewer-{language}.png");
                TextDialog(directory, $"text-dialog-{language}.png");
                Layer(directory, $"point-set-attributes-{language}.png", ParticleSamples.Create("CpuPointAttributes"), GraphLayer.Attribute,
                    graph => graph.Nodes.Single(node => node.Kind.Value == PointSetTable.AttributesKind).Id, height: 1240);
                var route = ParticleSamples.Create("CpuPointSetTopology");
                Layer(directory, $"point-set-route-attribute-{language}.png", route, GraphLayer.Attribute,
                    graph => graph.Nodes.First(node => node.Kind.Value == PointSetTable.TopologyKind).Id);
                Layer(directory, $"point-set-route-field-{language}.png", route, GraphLayer.Field,
                    graph => graph.Nodes.First().Id);
                Layer(directory, $"point-set-route-topology-{language}.png", route, GraphLayer.Topology,
                    graph => graph.Nodes.Last(node => node.Kind == TopologyLayer.SourceKind).Id);
            }
        }
        finally
        {
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }
    }

    private static void Enter(GraphWorkspaceViewModel workspace, GraphNodeViewModel node)
    {
        if (!workspace.EnterGraph(node)) throw new InvalidOperationException("The Point Set documentation graph was not navigable.");
    }

    private static void Layer(string directory, string file, GraphSnapshot graph, GraphLayer layer, Func<GraphSnapshot, Guid>? select,
        Action<GraphWorkspaceViewModel>? navigate = null, double height = 840)
    {
        GraphValidator.ValidateDocument(graph);
        _ = SpawnableGroupPackage.Compile(graph);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        workspace.EnterLayer(layer);
        if (select is not null)
        {
            var id = select(workspace.CreateCurrentSnapshot());
            workspace.SelectNode(workspace.Nodes.Single(node => node.Id == id));
        }
        navigate?.Invoke(workspace);
        // #106: the Attribute cards show point counts and thumbnails computed in the background; wait for them.
        if (layer == GraphLayer.Attribute)
            foreach (var node in workspace.CreateCurrentSnapshot().Nodes)
                for (var spin = 0; spin < 600 && LiberaFx.Services.PointSets.PointSetCardStats.Get(node) is null &&
                     (ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel" || node.Kind.Value == PointSetTable.ProceduralSplineKind); spin++)
                {
                    Dispatcher.UIThread.RunJobs();
                    Thread.Sleep(5);
                }
        var active = new ActiveGraphProvider(workspace);
        using var pane = new NodePropertiesPaneViewModel(active);
        var editor = new GraphEditorView { DataContext = workspace };
        var inspector = new NodePropertiesView { DataContext = pane };
        var content = new Grid { ColumnDefinitions = new("*,400") };
        content.Children.Add(editor);
        Grid.SetColumn(inspector, 1);
        content.Children.Add(inspector);
        Shoot(directory, file, new Window { Title = "LIBERA FX - Point Sets", Width = 1440, Height = height, Content = content },
            () => editor.FrameAll());
    }

    private static void Viewer(string directory, string file, GraphSnapshot sample)
    {
        var graph = GraphLayers.Find(sample, GraphLayer.Attribute)!.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var model = PointSetViewerWindow.SourceModel(graph, output.Id)!;
        var window = new PointSetViewerWindow(ParticleSamples.MeshSurfacePointSet, model) { Width = 1280, Height = 720 };
        window.Show();
        var load = window.LoadAsync();
        for (var spin = 0; spin < 2000 && !load.IsCompleted; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        load.GetAwaiter().GetResult();
        window.SelectRows([0, 1, 2, 3, 4, 5]);
        Shoot(directory, file, window, null);
    }

    // #116: only the font of the editor is listed, not the fonts of the PC that takes the picture.
    internal static void TextDialog(string directory, string file)
    {
        var window = new TextEditorWindow(new("LIBERA", "", "", 700), null, null);
        window.Font.Search.Text = "editor";
        if (LocalizationService.Shared.SelectedLanguage.Id == "ja") window.Font.Search.Text = "エディター";
        Shoot(directory, file, window, null);
    }

    // #116: the viewer with a text as curves.
    internal static void TextCurves(string directory, string file, GraphNodeSnapshot text)
    {
        var window = new PointSetViewerWindow("Word", text) { Width = 1280, Height = 720 };
        window.Show();
        window.LoadAsync().GetAwaiter().GetResult();
        Shoot(directory, file, window, null);
    }

    // #105: a Procedural Spline (Catmull-Rom wave) in the viewer, knot 2 selected to show its frame.
    public const string CurveDocumentationKnots = "[{\"position\":[-2,0,0]},{\"position\":[-1,0.8,0.6]},{\"position\":[0,0,1.2],\"roll\":0.6}," +
        "{\"position\":[1,-0.8,0.6]},{\"position\":[2,0,0]}]";

    private static void CurveViewer(string directory, string file)
    {
        var root = LiberaFx.Tests.PointSetGpuTests.Spline(ParticleSamples.Create("CpuMeshSurface"), CurveDocumentationKnots, closed: false);
        var graph = GraphLayers.Find(root, GraphLayer.Attribute)!.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var model = PointSetViewerWindow.SourceModel(graph, output.Id)!;
        var window = new PointSetViewerWindow("Wave", model, setKnots: _ => { }) { Width = 1280, Height = 720 };
        window.Show();
        window.LoadAsync().GetAwaiter().GetResult();
        window.SelectRows([2]);
        Shoot(directory, file, window, null);
    }

    private static void Shoot(string directory, string file, Window window, Action? frame)
    {
        if (!window.IsVisible) window.Show();
        try
        {
            Pump(window);
            frame?.Invoke();
            DocumentationPicture.Ready(window);
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(directory, file), PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }
}
