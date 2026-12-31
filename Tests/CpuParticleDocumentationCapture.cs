using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Converter.Cpu;

internal static class CpuParticleDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
        {
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        }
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
                CaptureLanguage(language);
            }
        }
        finally
        {
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }

        void CaptureLanguage(string language)
        {
            const double usualHeight = 840;
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.EnterLayer(GraphLayer.Effect);
            var system = Create("CpuParticle", 640, 140);
            var matrix = workspace.CreateNode(GraphNodeDefinition.Core.Single(item => item.Kind.ToString() == "MatrixCompose" || item.Name == "Compose Matrix").Kind, 80, 140);
            matrix.Name = "Emitter transform";
            if (!workspace.TryConnectNodes(matrix, system, out var error, targetPortId: "emitterMatrix", sourcePortId: "value"))
                throw new InvalidOperationException(error);
            _ = SpawnableGroupPackage.Compile(workspace.CreateSnapshot());
            var active = new ActiveGraphProvider(workspace);
            using var pane = new NodePropertiesPaneViewModel(active);
            var editor = new GraphEditorView { DataContext = workspace };
            var inspector = new NodePropertiesView { DataContext = pane };
            var content = new Grid { ColumnDefinitions = new("*,400") };
            content.Children.Add(editor);
            Grid.SetColumn(inspector, 1);
            content.Children.Add(inspector);
            var window = new Window
            {
                Title = "LIBERA FX - CPU particles",
                Width = 1440,
                Height = usualHeight,
                Content = content
            };
            window.Show();
            try
            {
                workspace.SelectNode(system);
                Save("root");
                Enter(system);
                Save("stages");
                // Connect (#469): a Constraint without links with its way out, then what the button makes, and a second card below.
                Guid[] effect = [.. workspace.CurrentGraphPath.SkipLast(1)];
                var constraint = workspace.AddConnectCard(effect, system.Id, GraphLayers.ParticleConstraintKind);
                Save("connect-problem", connect: true);
                workspace.RepairConstraint(effect, system.Id, constraint);
                workspace.AddConnectCard(effect, system.Id, GraphLayers.ParticleTopologyKind);
                Save("connect", connect: true);
                foreach (var item in workspace.ConnectCards(system.Id)) workspace.RemoveConnectCard(effect, system.Id, item.Card.Id);
                var spawn = Find("CpuParticleSpawn");
                Enter(spawn);
                workspace.SelectNode(Find("CpuParticleAttributesOutput"));
                Save("spawn");
                workspace.NavigateToGraph(1);
                Enter(Find("CpuParticleUpdate"));
                workspace.SelectNode(Find("CpuParticleIntegrateMotion"));
                Save("update");
                workspace.NavigateToGraph(1);
                workspace.SelectNode(Find("CpuParticleSpriteDraw"));
                Save("draw");
                GraphValidator.ValidateDocument(workspace.CreateSnapshot());
            }
            finally
            {
                window.Close();
            }

            GraphNodeViewModel Create(string kind, double x, double y) =>
                workspace.CreateNode(GraphNodeDefinition.Core.Single(item => item.TypeName == kind).Kind, x, y);
            GraphNodeViewModel Find(string kind) =>
                workspace.Nodes.Single(item => CpuParticleSchema.Name(item.Definition.Kind) == kind);
            void Enter(GraphNodeViewModel node)
            {
                if (!workspace.EnterGraph(node))
                {
                    throw new InvalidOperationException("The CPU documentation graph was not navigable.");
                }
            }
            void Save(string name, bool connect = false)
            {
                // The Inspector is seen when it shows something.
                inspector.IsVisible = workspace.SelectedNode is not null;
                content.ColumnDefinitions[1].Width = new(inspector.IsVisible ? 400 : 0);
                (window.Width, window.Height) = (inspector.IsVisible ? 1440 : 1040, usualHeight);
                Pump();
                editor.FrameAll();
                Pump();
                if (workspace.IsCpuParticleOverview)
                    DocumentationPicture.Fit(window, editor.GetVisualDescendants().OfType<ScrollViewer>().Single(item => item.Name == "FlowContent" && item.IsEffectivelyVisible),
                        connect ? editor.GetVisualDescendants().OfType<ConnectStageView>().Single(view => view.IsEffectivelyVisible) : null);
                DocumentationPicture.Ready(window);
                if (workspace.IsCpuParticleOverview)
                {
                    if (editor.GetVisualDescendants().OfType<Button>().Count(button =>
                        button.IsEffectivelyVisible && button.Tag is CpuParticleFlowStage) < 4)
                    {
                        throw new InvalidOperationException("The CPU documentation Flow has missing stage actions.");
                    }
                }
                else if (editor.GetVisualDescendants().OfType<GraphNodeView>().Count() < workspace.Nodes.Count)
                {
                    throw new InvalidOperationException("The CPU documentation graph has missing node views.");
                }
                using var bitmap = new RenderTargetBitmap(new PixelSize(
                    (int)window.Bounds.Width, (int)window.Bounds.Height));
                bitmap.Render(window);
                bitmap.Save(Path.Combine(directory, $"cpu-particles-{name}-{language}.png"),
                    PngBitmapEncoderOptions.Default);
            }
            void Pump()
            {
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                Dispatcher.UIThread.RunJobs();
            }
        }
    }
}
