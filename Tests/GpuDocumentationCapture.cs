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
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;

/// <summary>
/// Pages screenshots of the GPU Particle workspace, English and Japanese: the Flow (ending with a
/// GPU Sprite renderer and a Ribbon renderer drawing ◆ Trail) and the Update kernel graph.
/// Source: the bundled GpuCurlTurbulence sample with a Trail added to its Topology Graph.
/// </summary>
internal static class GpuDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = "Dark" });
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var originalNodeLanguage = text.SelectedNodeLanguage;
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == language);
                CaptureLanguage(directory, language);
            }
        }
        finally
        {
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }
    }

    private static void CaptureLanguage(string directory, string language)
    {
        var sample = LiberaFx.Services.Samples.ParticleSamples.Create("GpuCurlTurbulence");
        var particle = sample.Nodes.First(node => GraphLayers.IsParticle(node.Kind));
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var trail = Node(TopologyLayer.TrailKind, 0, 200);
        var output = Node(TopologyLayer.OutputKind, 0, 400, (TopologyLayer.OutputParameter, "Trail"));
        var topology = container with
        {
            ChildGraph = new GraphSnapshot([source, trail, output],
                [new(source.Id, trail.Id, TopologyLayer.DrawPort), new(trail.Id, output.Id, TopologyLayer.DrawPort)])
        };
        var ribbon = Node(RibbonRendererSchema.GpuKind, 720, 600, (TopologyLayer.DrawParameter, "Trail"),
            (RendererBounds.ModeParameterId, RendererBounds.Fixed)) with { Name = "GPU Ribbon Renderer" };
        var child = withTopology.ChildGraph!;
        particle = withTopology with
        {
            ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => node.Id == container.Id ? topology : node), ribbon] }
        };
        var graph = sample with { Nodes = sample.Nodes.Select(node => node.Id == particle.Id ? particle : node).ToArray() };
        GraphValidator.ValidateDocument(graph);
        _ = SpawnableGroupPackage.Compile(LiberaFx.Tests.RibbonTestGraphs.Direct(graph));

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        workspace.EnterLayer(GraphLayer.Effect);
        var view = new GpuWorkspaceView();
        var window = new Window { Content = view, Width = 1440, Height = 900, ShowActivated = false };
        try
        {
            view.Open(workspace, particle.Id);
            window.Show();
            Pump(window);
            var flow = view.FindControl<ScrollViewer>("FlowScroll")!;
            flow.ScrollToEnd();
            Pump(window);
            Save(window, Path.Combine(directory, $"gpu-flow-{language}.png"));
            var vm = view.Workspace!;
            var update = vm.State.Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
            vm.EnterKernel(update.Id);
            Pump(window);
            Save(window, Path.Combine(directory, $"gpu-kernel-{language}.png"));
        }
        finally
        {
            window.Close();
        }
        CaptureMissingOperator(directory, language);
    }

    /// <summary>#320: a GPU graph with a node whose node pack is not installed, selected.</summary>
    private static void CaptureMissingOperator(string directory, string language)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(UnknownNodeTests.WithMissingGpuOperator(out var particle));
        var update = GpuParticleEditorService.ReadProgram(workspace.CreateSnapshot().Nodes.Single(node => node.Id == particle)).Kernels.Single(kernel => kernel.Id == "update");
        GpuParticleEditorService.Apply(workspace, particle, [.. GpuGraphLayout.CreatePositions(update).Select(item =>
            new GpuEdit { Action = "move", KernelId = "update", NodeId = item.Key[(item.Key.IndexOf('/') + 1)..], Position = item.Value })]);
        var view = new GpuWorkspaceView();
        // The main window shows this pane in its Inspector.
        var inspector = new ContentControl { Content = view.FindControl<ScrollViewer>("GpuInspectorHost"), Margin = new Thickness(12) };
        Grid.SetColumn(inspector, 1);
        var window = new Window
        {
            Content = new Grid { ColumnDefinitions = new("*,320"), Children = { view, inspector } },
            Width = 1440, Height = 520, ShowActivated = false
        };
        try
        {
            view.Open(workspace, particle);
            window.Show();
            Pump(window);
            view.Workspace!.EnterKernel("update");
            Pump(window);
            typeof(GpuWorkspaceView).GetMethod("SelectVisualNode", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
                .Invoke(view, ["pulse", false]);
            Pump(window);
            Save(window, Path.Combine(directory, $"gpu-missing-operator-{language}.png"));
        }
        finally { window.Close(); }
    }

    private static void Save(Window window, string path)
    {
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

    private static GraphNodeSnapshot Node(GraphNodeKind kind, double x, double y, params (string Id, string Value)[] parameters)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        // A renderer always has a Render Graph; WithDefault gives one to renderers and leaves other nodes alone.
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, x, y,
            definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters
                .Select(parameter => new NodeParameterSnapshot(parameter.Id, "string", JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
    }
}
