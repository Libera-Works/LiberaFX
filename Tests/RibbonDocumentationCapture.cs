using LiberaFx.Services.Assets;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

/// <summary>
/// Pages screenshots for the Ribbon renderers (ribbon-renderer-plan, #155), English and Japanese:
/// a CPU particle's CPU Ribbon Renderer with its ◆ topology picked in the Inspector, and a
/// Ribbon Point List wired into a Direct Draw's Direct Ribbon Renderer (a rope with fixed ends).
/// </summary>
internal static class RibbonDocumentationCapture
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
                CaptureRenderer(directory, language);
                CaptureRope(directory, language);
            }
        }
        finally
        {
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }
    }

    // The CpuFountain particle with a Trail named "Wake" in its Topology Graph and a Ribbon renderer drawing it.
    private static void CaptureRenderer(string directory, string language)
    {
        var sample = BundledSamples.Open("CpuFountain");
        var particle = sample.Nodes.First(node => TopologyLayer.IsParticleProducer(node.Kind));
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind) with { X = 0, Y = 0 };
        var trail = Node(TopologyLayer.TrailKind, 0, 200);
        var output = Node(TopologyLayer.OutputKind, 0, 400, (TopologyLayer.OutputParameter, "Wake"));
        var topology = container with
        {
            ChildGraph = new GraphSnapshot([source, trail, output],
                [new(source.Id, trail.Id, TopologyLayer.DrawPort), new(trail.Id, output.Id, TopologyLayer.DrawPort)])
        };
        var ribbon = Node(RibbonRendererSchema.CpuKind, 720, 600, (TopologyLayer.DrawParameter, "Wake")) with { Name = "CPU Ribbon Renderer" };
        withTopology = ParticleConnect.WithGraph(withTopology, topology.Id, topology.ChildGraph!);
        var child = withTopology.ChildGraph!;
        particle = withTopology with
        {
            ChildGraph = child with { Nodes = [.. child.Nodes, ribbon] }
        };
        var graph = sample with { Nodes = sample.Nodes.Select(node => node.Id == particle.Id ? particle : node).ToArray() };
        GraphValidator.ValidateDocument(graph);
        _ = SpawnableGroupPackage.Compile(LiberaFx.Tests.RibbonTestGraphs.Direct(graph));

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        workspace.EnterLayer(GraphLayer.Effect);
        var owner = workspace.Nodes.Single(node => node.Id == particle.Id);
        if (!workspace.EnterGraph(owner)) throw new InvalidOperationException("The particle Flow did not open.");
        workspace.SelectNode(workspace.Nodes.Single(node => node.Id == ribbon.Id));
        Shoot(directory, $"ribbon-renderer-{language}.png", workspace, requireFlow: true);
    }

    // A rope: two fixed ends and a sagging middle point, wired into a Direct Draw's Direct Ribbon Renderer.
    private static void CaptureRope(string directory, string language)
    {
        var ends = new[] { new[] { -2.0, 1.5, 0.0 }, new[] { 0.0, 0.2, 0.0 }, new[] { 2.0, 1.5, 0.0 } };
        var names = language == "ja" ? new[] { "左端", "中央（アニメーション）", "右端" } : new[] { "Left end", "Middle (animate)", "Right end" };
        var points = ends.Select(end => new { position = end, width = 1.0, color = new[] { 1.0, 1.0, 1.0, 1.0 } }).ToArray();
        var listDefinition = GraphNodeDefinition.Find(Kind("RibbonPointList"))!;
        var list = new GraphNodeSnapshot(Guid.NewGuid(), listDefinition.Kind, "Rope", 520, 160, listDefinition.PortType, listDefinition.PortCategory,
            Parameters: [new NodeParameterSnapshot("pointCount", "int", JsonSerializer.SerializeToElement(3)),
                new NodeParameterSnapshot("pointData", "string", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(points)))]);
        var draw = Node(RibbonRendererSchema.CpuKind, 820, 160) with { Name = "Direct Ribbon Renderer" };
        var vector = GraphNodeDefinition.Find(GraphNodeKind.FloatX3)!;
        var inputs = ends.Select((end, index) => new GraphNodeSnapshot(Guid.NewGuid(), vector.Kind, names[index], 80, 40 + index * 160,
            vector.PortType, vector.PortCategory, Parameters: [new NodeParameterSnapshot("value", "vector3", JsonSerializer.SerializeToElement(end))])).ToArray();
        var graph = LiberaFx.Tests.RibbonTestGraphs.Direct(new GraphSnapshot([.. inputs, list, draw],
            [.. inputs.Select((input, index) => new GraphConnectionSnapshot(input.Id, list.Id, $"position{index}")),
                new GraphConnectionSnapshot(list.Id, draw.Id, TopologyLayer.DrawPort)]));
        var direct = graph.Nodes.Single(node => node.Kind == DirectDrawSchema.Kind) with { Name = "Rope Draw", X = 940, Y = 160 };
        // #181: as in the editor, the card comes with its Material input, so the Direct Draw shows the card's Material pin.
        var directChild = direct.ChildGraph!;
        var (materialInputs, materialWires) = RendererInputs.Create(directChild.Nodes.Single(node => node.Id == draw.Id));
        direct = direct with
        {
            ChildGraph = directChild with
            {
                Nodes = [.. directChild.Nodes, .. materialInputs],
                Connections = [.. directChild.Connections, .. materialWires]
            }
        };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == direct.Id ? direct : node).ToArray() };
        GraphValidator.ValidateDocument(graph);
        _ = SpawnableGroupPackage.Compile(graph);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        workspace.EnterLayer(GraphLayer.Effect);
        workspace.SelectNode(workspace.Nodes.Single(node => node.Id == direct.Id));
        Shoot(directory, $"ribbon-point-list-{language}.png", workspace, requireFlow: false);
    }

    private static void Shoot(string directory, string file, GraphWorkspaceViewModel workspace, bool requireFlow)
    {
        var active = new ActiveGraphProvider(workspace);
        using var pane = new NodePropertiesPaneViewModel(active);
        var editor = new GraphEditorView { DataContext = workspace };
        var inspector = new NodePropertiesView { DataContext = pane };
        var content = new Grid { ColumnDefinitions = new("*,520") /* the names of the Inspector whole */ };
        content.Children.Add(editor);
        Grid.SetColumn(inspector, 1);
        content.Children.Add(inspector);
        var window = new Window { Title = "LIBERA FX - Ribbon renderer", Width = 1560, Height = 840, Content = content };
        window.Show();
        try
        {
            Pump(window);
            editor.FrameAll();
            Pump(window);
            // The whole Flow: the renderers are at its end.
            foreach (var scroll in editor.GetVisualDescendants().OfType<ScrollViewer>().Where(s => s.Name == "FlowContent" && s.IsEffectivelyVisible))
                DocumentationPicture.Fit(window, scroll);
            DocumentationPicture.Ready(window);
            if (requireFlow && !workspace.IsCpuParticleOverview)
                throw new InvalidOperationException("The Ribbon documentation capture expected the particle Flow.");
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(directory, file), PngBitmapEncoderOptions.Default);
        }
        finally
        {
            window.Close();
        }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    private static GraphNodeKind Kind(string typeName) => GraphNodeDefinition.Core.Single(item => item.TypeName == typeName).Kind;

    private static GraphNodeSnapshot Node(GraphNodeKind kind, double x, double y, params (string Id, string Value)[] parameters)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        // A renderer always has a Render Graph; WithDefault gives one to renderers and leaves other nodes alone.
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, x, y,
            definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters
                .Select(parameter => new NodeParameterSnapshot(parameter.Id, "string", JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
    }
}
