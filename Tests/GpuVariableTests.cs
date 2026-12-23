using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using static ValueLogicTests;

/// <summary>#359 variables in the kernel editor (docs/design/variables.md). Their values are in Converter/Gpu.Tests/VariableTests.cs.</summary>
internal static class GpuVariableTests
{
    public static void Run()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var particle = GpuParticleEditorService.Create(graph);
        KernelGraph Kernel() => GpuParticleEditorService.ReadProgram(graph.CreateSnapshot().Nodes.Single(item => item.Id == particle.Id)).Kernels.Single(kernel => kernel.Id == "update");
        GpuNode Node(string id) => Kernel().Nodes.Single(node => node.Id == id);
        var view = new GpuWorkspaceView();
        var inspector = view.FindControl<ScrollViewer>("GpuInspectorHost")!;
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,420") };
        layout.Children.Add(view);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        var window = new Window { Width = 1200, Height = 900, Content = layout, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, particle.Id);
            Dispatcher.UIThread.RunJobs();
            var workspace = view.Workspace!;
            workspace.EnterKernel("spawn");
            Require(workspace.Palette.All(item => !GpuVariables.Is(item.Op)), "Spawn offers no variables.");
            workspace.EnterKernel("update");
            Require(workspace.Palette.Count(item => GpuVariables.Is(item.Op)) == 3 && GpuNodeCards.Name(GpuOp.SetVariable) == "Set Variable" &&
                GpuNodeCards.SearchTerms(GpuOp.Variable).Contains("memory"), "Update has the three cards, with the names and search words of the other graphs.");
            void Select(string id)
            {
                Dispatcher.UIThread.RunJobs();
                typeof(GpuWorkspaceView).GetMethod("SelectVisualNode", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.Invoke(view, [id, false]);
                Dispatcher.UIThread.RunJobs();
            }
            T Find<T>(string name) where T : Control => inspector.GetLogicalDescendants().OfType<T>().Single(item => item.Name == name);
            var (kept, other) = (workspace.Add(GpuOp.Variable, GpuType.Float).Id, workspace.Add(GpuOp.Variable, GpuType.Float).Id);
            Require(Node(kept) is { Attribute: "Variable", Value: [0] } && Node(other).Attribute == "Variable 2", "Each new card has a name of its own.");
            var (read, set, sum) = (workspace.Add(GpuOp.ReadVariable, GpuType.Float).Id, workspace.Add(GpuOp.SetVariable, GpuType.Float).Id, workspace.Add(GpuOp.Add, GpuType.Float).Id);
            Require(workspace.Diagnostics.Count(item => item.Code == "VariableName") == 2, "A Read and a Set that name no variable say so.");
            foreach (var id in new[] { read, set })
            {
                Select(id);
                Find<ComboBox>("GpuVariablePick").SelectedItem = "Variable";
                Dispatcher.UIThread.RunJobs();
                Require(Node(id).Attribute == "Variable", "The Inspector chooses the variable.");
            }
            Require(!workspace.CompatibleInputs(kept).Any() && !workspace.CompatibleInputs(set).Any(), "A Variable and a Set Variable have no output to wire.");
            workspace.Edit(new() { Action = "connect", KernelId = "update", NodeId = sum, SourceId = read, Input = 0 },
                new GpuEdit { Action = "connect", KernelId = "update", NodeId = set, SourceId = sum, Input = 1 });
            Require(workspace.Diagnostics.Count == 0, "Read, add and Set make a valid kernel: " + string.Join("; ", workspace.Diagnostics.Select(item => item.Message)));
            var before = graph.CreateSnapshot();
            Select(kept);
            var name = Find<TextBox>("GpuVariableName");
            name.Text = "hits";
            name.RaiseEvent(new Avalonia.Input.KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Avalonia.Input.Key.Enter });
            Dispatcher.UIThread.RunJobs();
            Require(Node(kept).Attribute == "hits" && Node(read).Attribute == "hits" && Node(set).Attribute == "hits" && Node(sum).Inputs[0] == read,
                "A new name goes to the cards that use it, and the wires stay.");
            Select(kept);
            Find<ComboBox>("GpuVariableType").SelectedIndex = Array.IndexOf(GpuVariableEdits.Types, GpuType.Float3);
            Dispatcher.UIThread.RunJobs();
            Require(Node(kept) is { Type: GpuType.Float3, Value.Count: 3 } && Node(read).Type == GpuType.Float3 && Node(set) is { Type: GpuType.Float3, Inputs: ["", ""] } &&
                Node(sum).Inputs[0] == "", "A new type goes to the cards that use it, without the wires it does not fit.");
            Require(workspace.Diagnostics.Count == 0, "And the kernel stays valid.");
            history.Undo();
            history.Undo();
            Require(LiberaFx.Models.Graph.GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo for each change.");

            // Right click: the variable becomes an attribute and back.
            GpuProgram Program() => GpuParticleEditorService.ReadProgram(graph.CreateSnapshot().Nodes.Single(item => item.Id == particle.Id));
            var landed = workspace.Add(GpuOp.Constant, GpuType.Bool).Id;
            workspace.Edit(new() { Action = "connect", KernelId = "update", NodeId = set, SourceId = landed, Input = 0 });
            var named = GpuVariableEdits.Change(Kernel(), Node(kept), "my hits", GpuType.Float, [2]);
            workspace.Edit(named[0], named[1..]);
            Require(GpuAttributeConversion.Offered(Kernel(), Node(kept)) == true && GpuAttributeConversion.Offered(Kernel(), Node(sum)) is null, "The Variable card offers it.");
            before = graph.CreateSnapshot();
            workspace.ConvertVariable(kept);
            var write = Kernel().Writes.Single(item => item.Attribute == "my_hits");
            Require(Program().Attributes.Any(item => item is { Id: "my_hits", Type: GpuType.Float }) && Node(read) is { Op: GpuOp.ReadAttribute, Attribute: "my_hits" } && Node(sum).Inputs[0] == read &&
                Node(write.Value) is { Op: GpuOp.Choose } choose && choose.Inputs.SequenceEqual([landed, read, sum]) && Kernel().Nodes.All(node => node.Id != kept && node.Id != set),
                "The variable is an attribute that is written when the condition holds.");
            var spawn = Program().Kernels.Single(kernel => kernel.Id == "spawn");
            Require(spawn.Nodes.Single(node => node.Id == spawn.Writes.Single(item => item.Attribute == "my_hits").Value).Value.SequenceEqual([2]), "Spawn writes the initial value.");
            Require(workspace.Diagnostics.Count == 0, "The kernels stay valid: " + string.Join("; ", workspace.Diagnostics.Select(item => item.Message)));
            workspace.ConvertVariable(read);
            var back = Kernel().Nodes.Single(node => node is { Op: GpuOp.Variable, Attribute: "my_hits" });
            Require(back.Value.SequenceEqual([2]) && Node(read).Op == GpuOp.ReadVariable && Program().Attributes.All(item => item.Id != "my_hits") &&
                Kernel().Nodes.Count(node => node is { Op: GpuOp.SetVariable, Attribute: "my_hits" }) == 1 && workspace.Diagnostics.Count == 0, "The attribute is a variable again.");
            history.Undo();
            history.Undo();
            Require(LiberaFx.Models.Graph.GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo for each conversion.");
        }
        finally
        {
            view.CloseWorkspace();
            window.Close();
        }
    }
}
