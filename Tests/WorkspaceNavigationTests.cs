using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Procedural;

internal static class WorkspaceNavigationTests
{
    public static void Run()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var host = new GraphEditorView { DataContext = graph };
        var side = new Button { Content = "Preview remains visible" };
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,240"), Children = { host, side } };
        Grid.SetColumn(side, 1);
        var window = new Window { Width = 1200, Height = 700, Content = layout };
        window.Show();
        try
        {
            var (local, fluid) = LiberaFx.Tests.LocalFieldTestGraphs.AddFluid(graph);
            var fluidId = fluid.Id;
            var group = graph.CreateNode(GraphNodeKind.GraphGroup);
            Require(graph.MaximizeInlineGraph(group), "Parent group must open.");
            var cpu = graph.CreateNode(new("CpuParticle"));
            var procedural = graph.CreateNode(new("ProceduralTexture"));
            var proceduralId = procedural.Id;
            Require(graph.MaximizeInlineGraph(cpu) && graph.Breadcrumbs.Count == 4, "CPU Particle establishes the common hierarchy.");
            var history = graph.History.CurrentNodeId;
            Require(graph.EnterLocalFieldGraph([]), "The Local Field graph must open.");
            Require(graph.MaximizeInlineGraph(graph.GetNode(fluidId)), "A fluid must maximize.");
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            var workspace = host.FindControl<ContentControl>("SpecializedWorkspace")!;
            Require(workspace is { IsVisible: true, Content: FluidWorkspaceView } && side.IsEffectivelyVisible &&
                workspace.Bounds.Width <= host.Bounds.Width && workspace.Bounds.Height <= host.Bounds.Height &&
                graph.Breadcrumbs.Last().IsLocalField && graph.GraphPath.Count == 1,
                "A fluid must use the graph area and retain the parent hierarchy and preview.");
            host.GetVisualDescendants().OfType<Button>().Single(b => b.Tag is GraphBreadcrumb { IsLocalField: true })
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(!workspace.IsVisible && graph.IsLocalFieldLayer && graph.GraphPath.Count == 1 && graph.History.CurrentNodeId == history,
                "Parent navigation must close the specialized workspace without adding history.");
            graph.EnterScopeGraph([group.Id]);
            Require(graph.MaximizeInlineGraph(graph.GetNode(proceduralId)), "Procedural texture must maximize.");
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            Require(workspace is { IsVisible: true, Content: ProceduralWorkspaceView } &&
                graph.Breadcrumbs.Last().IsSpecialized && side.IsEffectivelyVisible &&
                workspace.Bounds.Width <= host.Bounds.Width && workspace.Bounds.Height <= host.Bounds.Height,
                "Procedural textures must share the bounds of a fluid and hierarchy.");
            graph.NavigateBack();
            Require(!workspace.IsVisible && graph.GraphPath.Count == 1, "Back from procedural must return to the parent graph.");
            graph.NavigateBack();
            Require(!workspace.IsVisible && graph.IsLocalFieldLayer, "Back must return to the Local Field graph.");
            graph.NavigateBack();
            Require(workspace.IsVisible && workspace.Content is FluidWorkspaceView, "Back must restore the prior fluid workspace.");
            for (var step = 0; step < 3; step++) graph.NavigateForward();
            Require(workspace.IsVisible && workspace.Content is ProceduralWorkspaceView && graph.History.CurrentNodeId == history,
                "Forward must restore procedural without editing the effect.");
            var other = new GraphWorkspaceViewModel(new UndoRedoManager());
            host.DataContext = other;
            Require(!workspace.IsVisible, "Switching documents must close the previous specialized workspace.");
            host.DataContext = graph;
            // The originating inline graph may be a different object from the document.
            graph.NavigateToGraph(0);
            Require(!ReferenceEquals(local, graph) && local.MaximizeInlineGraph(local.GetNode(fluidId)), "An inline fluid must maximize into the document area.");
            Require(graph.GraphPath.Count == 1 && workspace.IsVisible && workspace.Content is FluidWorkspaceView,
                "Maximizing an inline fluid must retain its absolute parent path.");
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            Require(graph.History.CurrentNodeId == history, "Workspace navigation must not edit the effect.");
        }
        finally { window.Close(); }
        Console.WriteLine("Particle, fluid and procedural workspace navigation passed.");
    }
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
