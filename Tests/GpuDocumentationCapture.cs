using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>
/// Pages screenshots of a Particle card that runs on the GPU, as the graph editor shows it: a node whose node pack is missing and
/// a Render Graph that reads a named attribute (English and Japanese), and the Update stage of the README.
/// </summary>
internal static class GpuDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var originalNodeLanguage = text.SelectedNodeLanguage;
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == language);
                CaptureMissingNode(directory, language);
                CaptureCustomAttribute(directory, language);
            }
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == "en");
            CaptureReadme(directory);
        }
        finally
        {
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }
    }

    /// <summary>The stage of the README: a small one that is seen as a whole, Update of the glitter of GpuFireworks. English only.</summary>
    private static void CaptureReadme(string directory)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(NodePackSampleTests.Load(File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "GpuFireworks.lfxproj"))));
        workspace.EnterLayer(GraphLayer.Effect);
        Enter(workspace, "Glitter", "Update");
        Draw(workspace, null, 1600, 700, Path.Combine(directory, "readme-gpu-kernel-en.png"));
    }

    /// <summary>#225: the Render Graph of a GPU Sprite Renderer whose colour is the named attribute Heat.</summary>
    private static void CaptureCustomAttribute(string directory, string language)
    {
        var gpu = LiberaFx.Tests.RenderParticleCustomTests.Gpu();
        var renderer = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        GraphNodeSnapshot Make(string name, double x, double y)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == name);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory);
        }
        var heat = Make(RenderGraphSchema.ParticleCustomKind, 80, 690) with { Parameters = RenderParticleCustomSchema.Choose(null, "Heat", GpuType.Float3) };
        var wide = Make("Vector3ToVector4", 345, 690) with { Parameters = [new("fill", "float", JsonSerializer.SerializeToElement(1d))] };
        var color = Make("Vector4ToColor", 592, 690);
        graph = graph with
        {
            Nodes = [.. graph.Nodes, heat, wide, color],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"),
                new(heat.Id, wide.Id, "a", "value"), new(wide.Id, color.Id, "a", null), new(color.Id, output.Id, "color", null)]
        };
        gpu = gpu with { ChildGraph = gpu.ChildGraph with { Nodes = [.. gpu.ChildGraph.Nodes.Select(node => node.Id == renderer.Id ? node with { ChildGraph = graph } : node)] } };
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new GraphSnapshot([gpu], []));
        workspace.EnterScopeGraph([gpu.Id, renderer.Id]);
        workspace.Nodes.Single(node => node.Id == heat.Id).IsDetailsExpanded = true;
        Draw(workspace, null, 1440, 1000, Path.Combine(directory, $"gpu-render-attribute-{language}.png"));
    }

    /// <summary>#320: the Update of a card that runs on the GPU, with a node whose node pack is not installed.</summary>
    private static void CaptureMissingNode(string directory, string language)
    {
        using var file = new MemoryStream(UnknownNodeTests.WithPackNode());
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(ProjectDocumentReader.LoadAsync(file).GetAwaiter().GetResult().Graph);
        Enter(workspace, "Pulse (GPU)", "Update");
        // The node with the cards before and after it: the whole stage would be too small to read.
        var missing = workspace.Nodes.Single(node => node.IsUnknownNode);
        var shown = workspace.Connections.Where(wire => wire.Source == missing || wire.Target == missing)
            .SelectMany(wire => new[] { wire.Source, wire.Target }).Distinct().ToArray();
        Draw(workspace, shown, 1440, 520,
            Path.Combine(directory, $"gpu-missing-operator-{language}.png"));
    }

    private static void Enter(GraphWorkspaceViewModel workspace, params string[] path)
    {
        foreach (var name in path)
            if (!workspace.EnterGraph(workspace.Nodes.Single(node => node.Name == name)))
                throw new InvalidOperationException($"The graph of {name} did not open.");
    }

    /// <param name="shown">The cards that fill the picture; without it, all.</param>
    private static void Draw(GraphWorkspaceViewModel workspace, GraphNodeViewModel[]? shown, double width, double height, string path)
    {
        var editor = new GraphEditorView { DataContext = workspace };
        var window = new Window { Content = editor, Width = width, Height = height, ShowActivated = false };
        try
        {
            window.Show();
            Pump(window);
            editor.FrameAll();
            Pump(window);
            if (shown is not null)
            {
                typeof(GraphEditorView).GetMethod("FrameNodes", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
                    .Invoke(editor, [shown, double.MaxValue]);
                Pump(window);
            }
            Save(window, path);
        }
        finally { window.Close(); }
    }

    private static void Save(Window window, string path)
    {
        DocumentationPicture.Ready(window);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
        bitmap.Render(window);
        bitmap.Save(path, PngBitmapEncoderOptions.Default);
    }

    private static void Pump(Window window)
    {
        for (var i = 0; i < 3; i++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
