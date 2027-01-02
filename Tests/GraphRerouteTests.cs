using System.Reflection;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;

internal static class GraphRerouteTests
{
    public static void Run()
    {
        Verify("OnStart", "then", "SpawnableGroup", "spawn", "Signal", GraphPortCategory.Signal);
        Verify("FloatX3", null, "AddVector3", "a", "FloatX3", GraphPortCategory.Parameter);
        VerifyMcp("OnStart", "then", "SpawnableGroup", "spawn", GraphPortCategory.Signal);
        VerifyMcp("FloatX3", null, "AddVector3", "a", GraphPortCategory.Parameter);
        VerifyNamedReroutes();
        VerifyPointer();
        Console.WriteLine("Signal, typed, named and MCP multihop reroute tests passed.");
    }

    // The dot of a reroute draws a wire and leaves it where it is; the ring around the dot moves it and draws none (#358).
    private static void VerifyPointer()
    {
        foreach (var zoom in new[] { 1d, .5d })
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var source = graph.CreateNode(GraphNodeKind.Float, 40, 80);
            var first = graph.CreateNode(GraphNodeKind.Add, 700, 80);
            var second = graph.CreateNode(GraphNodeKind.Add, 700, 330);
            Require(graph.TryConnectNodes(source, first, out _, "a"), "Fixture wiring failed.");
            var reroute = graph.InsertRerouteOnConnection(graph.Connections.Single(), 450, 140)!;
            var view = new GraphEditorView { DataContext = graph };
            var window = new Window { Width = 1300, Height = 750, Content = view };
            window.Show();
            try
            {
                void Pump() { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
                Pump();
                typeof(GraphEditorView).GetMethod("SetZoom", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(view, [zoom, new Point(0, 0)]);
                Pump();
                Point At(Control control, Point point) => control.TranslatePoint(point, window)!.Value;
                Control Body() => view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => card.DataContext is GraphNodeViewModel { IsReroute: true })
                    .GetVisualDescendants().OfType<Grid>().Single(grid => grid.Name == "RerouteBody");
                // Presses what is really under the pointer, so a covered or clipped grip fails here.
                void Drag(Point from, Point to, KeyModifiers keys = KeyModifiers.None)
                {
                    // The hit test follows the last drawn frame.
                    var wait = System.Diagnostics.Stopwatch.StartNew();
                    bool OnReroute() => window.InputHitTest(from) is Visual found && (found == Body() || Body().IsVisualAncestorOf(found));
                    while (!OnReroute() && wait.ElapsedMilliseconds < 3000) { Thread.Sleep(15); Pump(); }
                    Require(OnReroute(), $"The reroute is not under the pointer at {from}, zoom {zoom:P0}: {window.InputHitTest(from)}.");
                    var hit = (Interactive)window.InputHitTest(from)!;
                    var pointer = new Avalonia.Input.Pointer(Avalonia.Input.Pointer.GetNextFreeId(), PointerType.Mouse, true);
                    hit.RaiseEvent(new PointerPressedEventArgs(hit, pointer, window, from, 0, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), keys, 1));
                    var held = pointer.Captured as Interactive ?? hit;
                    if (to != from)
                        held.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, held, pointer, window, to, 1, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), keys));
                    held.RaiseEvent(new PointerReleasedEventArgs(held, pointer, window, to, 2, new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), keys, MouseButton.Left));
                    Pump();
                }
                var start = graph.History.CurrentNodeId;
                var place = (reroute.X, reroute.Y);
                var pin = view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => card.DataContext == second)
                    .GetVisualDescendants().OfType<Button>().Single(button => button.Tag is GraphInputPortDefinition { Id: "a" });
                Drag(At(Body(), new(12, 12)), At(pin, new(pin.Bounds.Width / 2, pin.Bounds.Height / 2)));
                Require(graph.Connections.Count(edge => edge.Source == reroute) == 2 && graph.Connections.Count == 3, $"Dragging the dot must add a second wire at {zoom:P0} zoom.");
                Require((reroute.X, reroute.Y) == place, "Drawing a wire must not move the reroute.");
                Require(graph.History.Undo() && graph.History.CurrentNodeId == start, "The second wire must be one undo step.");
                Require(graph.History.Redo(), "Redo of the second wire failed.");
                Pump();
                reroute = graph.Nodes.Single(node => node.IsReroute);
                foreach (var grip in new Point[] { new(-9, 12), new(33, 12), new(12, -2), new(12, 26) })
                {
                    var before = (reroute.X, reroute.Y);
                    var from = At(Body(), grip);
                    Drag(from, from + new Vector(40, 30));
                    Require(Math.Abs(reroute.X - before.X - 40 / zoom) < 1 && Math.Abs(reroute.Y - before.Y - 30 / zoom) < 1, $"Dragging the ring at {grip} must move the reroute at {zoom:P0} zoom.");
                    Require(graph.Connections.Count == 3, "Moving a reroute must not change its wires.");
                }
                graph.SetSelection([]);
                var middle = At(Body(), new(12, 12));
                Drag(middle, middle);
                Require(reroute.IsSelected && graph.Connections.Count == 3 && graph.ConnectionPreviewPoint is null, "A click on the dot must select the reroute.");
                Drag(middle, middle, KeyModifiers.Control);
                Require(!reroute.IsSelected, "Ctrl and a click on the dot must toggle the selection.");

                // #358: with a wire into it a pull to the left is still one from the output; without one it goes to the input.
                Control OutputPin() => view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => card.DataContext == graph.Nodes.Single(node => node.Id == source.Id))
                    .GetVisualDescendants().OfType<Control>().First(pin => pin.Tag is GraphOutputPortDefinition or "OutputPort" && pin.IsEffectivelyVisible);
                Point Output() { var pin = OutputPin(); return At(pin, new(pin.Bounds.Width / 2, pin.Bounds.Height / 2)); }
                var into = graph.Connections.Single(edge => edge.Target.IsReroute);
                Drag(At(Body(), new(12, 12)), Output());
                Require(graph.Connections.Contains(into) && graph.Connections.Count == 3, "A reroute with a wire into it must keep it when the dot is pulled to the left.");
                graph.CancelConnection();
                view.GetVisualDescendants().OfType<Avalonia.Controls.Primitives.Popup>().Single(popup => popup.Name == "NodeSearchPopup").IsOpen = false;
                Pump();
                graph.DisconnectConnection(into);
                Pump();
                var open = graph.History.CurrentNodeId;
                Drag(At(Body(), new(12, 12)), Output());
                Require(graph.Connections.Count(edge => edge.Source.Id == source.Id && edge.Target.IsReroute) == 1 && graph.Connections.Count == 3,
                    $"Pulling the dot of an open reroute to the left must wire its input at {zoom:P0} zoom.");
                Require(graph.PendingInputNode is null && graph.PendingOutputNode is null && graph.ConnectionPreviewPoint is null, "No wire may be left in the hand.");
                Require(graph.History.Undo() && graph.History.CurrentNodeId == open && graph.Connections.Count == 2, "The wire into the reroute must be one undo step.");
            }
            finally { window.Close(); }
        }
    }

    private static void VerifyNamedReroutes()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var vec = graph.CreateNode(new GraphNodeKind("FloatX3"));
        var add = graph.CreateNode(new GraphNodeKind("AddVector3"));
        Require(graph.TryConnectNodes(vec, add, out _, "a", null), "Baseline A connection failed.");
        Require(graph.TryConnectNodes(vec, add, out _, "b", null), "Baseline B connection failed.");
        var expectedBinary = Compile(graph.CreateSnapshot(), GraphPortCategory.Parameter);
        var baselineA = graph.Connections.Single(edge => edge.Target == add && edge.TargetPortId == "a");
        var baselineB = graph.Connections.Single(edge => edge.Target == add && edge.TargetPortId == "b");
        graph.RemoveConnection(baselineA);
        graph.RemoveConnection(baselineB);

        var declaration = graph.CreateNode(new GraphNodeKind("NamedRerouteDeclaration"));
        SetName(graph, declaration, "vec3");
        var usage = graph.CreateNode(new GraphNodeKind("NamedRerouteUsage"));
        SetName(graph, usage, "vec3");

        Require(graph.TryConnectNodes(vec, declaration, out _, "in", null), "Declaration input connection failed.");
        Require(graph.TryConnectNodes(declaration, add, out _, "a", "out"), "Declaration passthrough connection failed.");
        Require(graph.TryConnectNodes(usage, add, out _, "b", "out"), "Usage output connection failed.");

        Require(declaration.Definition.PortType == "FloatX3" && usage.Definition.PortType == "FloatX3",
            "Named reroutes did not inherit FloatX3 type.");
        Require(declaration.DisplayName == "vec3 ▶" && usage.DisplayName == "vec3 ▶",
            "Named reroute DisplayName did not format as 'vec3 ▶'.");

        var snapshot = graph.CreateSnapshot();
        GraphValidator.Validate(snapshot);
        Require(GraphTypeDiagnostics.Analyze(snapshot).Count == 0, "Unexpected type diagnostic on named reroute.");
        Require(expectedBinary.SequenceEqual(Compile(snapshot, GraphPortCategory.Parameter)),
            "Named reroutes changed compiled behavior.");

        var duplicate = graph.CreateNode(new GraphNodeKind("NamedRerouteDeclaration"));
        SetName(graph, duplicate, "vec3");
        var threwDuplicate = false;
        try { GraphValidator.Validate(graph.CreateSnapshot()); }
        catch (InvalidDataException) { threwDuplicate = true; }
        Require(threwDuplicate, "Duplicate named reroute declaration should fail validation.");
        Require(graph.History.Undo(), "Undo duplicate declaration failed.");
        Require(graph.History.Undo(), "Undo duplicate node failed.");

        graph.Nodes.Single(n => n.IsNamedRerouteUsage).SetParametersValue(
            [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("missing"))]);
        var threwMissing = false;
        try { GraphValidator.Validate(graph.CreateSnapshot()); }
        catch (InvalidDataException) { threwMissing = true; }
        Require(threwMissing, "Missing named reroute declaration should fail validation.");
    }

    private static void SetName(GraphWorkspaceViewModel graph, GraphNodeViewModel node, string name) =>
        graph.History.Execute(new SetNodeParametersCommand(
            node,
            node.Parameters,
            [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement(name))],
            "Set named reroute name"));

    private static void Verify(string sourceKind, string? output, string targetKind, string input,
        string expectedType, GraphPortCategory category)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var source = graph.CreateNode(new GraphNodeKind(sourceKind));
        var target = graph.CreateNode(new GraphNodeKind(targetKind));
        Require(graph.TryConnectNodes(source, target, out _, input, output), "Original connection failed.");
        var original = graph.CreateSnapshot();
        var originalBinary = Compile(original, category);
        var first = graph.InsertRerouteOnConnection(graph.Connections.Single(), 200, 200);
        Require(first is not null, "First reroute was not inserted.");
        var second = graph.InsertRerouteOnConnection(graph.Connections.Single(edge => edge.Source == first), 400, 200);
        Require(second is not null, "Second reroute was not inserted.");
        Require(first!.Definition.PortCategory == category && second!.Definition.PortCategory == category &&
            first.Definition.PortType == expectedType && second.Definition.PortType == expectedType,
            "Reroute chain did not inherit endpoint type and category.");
        GraphValidator.Validate(graph.CreateSnapshot());
        Require(GraphTypeDiagnostics.Analyze(graph.CreateSnapshot()).Count == 0, "Unexpected type diagnostic.");
        Require(originalBinary.SequenceEqual(Compile(graph.CreateSnapshot(), category)),
            "Reroutes changed compiled behavior.");
        if (category == GraphPortCategory.Signal)
        {
            var extra = graph.CreateNode(new GraphNodeKind("SpawnableGroup"));
            Require(!graph.CanConnectNodes(second!, extra, out _, "spawn", "out"),
                "A rerouted Signal output must not branch.");
            Require(graph.History.Undo(), "Undo extra node failed.");
        }
        Require(graph.History.Undo() && graph.History.Undo() &&
            GraphSnapshot.ContentEquals(original, graph.CreateSnapshot()), "Undo did not restore original connection.");
        Require(graph.History.Redo() && graph.History.Redo(), "Redo did not restore reroutes.");
    }

    private static void VerifyMcp(string sourceKind, string? output, string targetKind, string input,
        GraphPortCategory category)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var source = graph.CreateNode(new GraphNodeKind(sourceKind));
        var target = graph.CreateNode(new GraphNodeKind(targetKind));
        Complete(LiberaFxMcpTools.ConnectNodes(provider, source.Id.ToString(), target.Id.ToString(), input, output));
        var original = graph.CreateSnapshot();
        var binary = Compile(original, category);
        var firstJson = Complete(LiberaFxMcpTools.InsertReroute(provider, source.Id.ToString(),
            target.Id.ToString(), 200, 200, output, input));
        using var firstDocument = JsonDocument.Parse(firstJson);
        var firstNode = firstDocument.RootElement;
        var firstId = firstNode.GetProperty("id").GetGuid();
        Require(firstNode.GetProperty("effectivePortCategory").GetString() == category.ToString() &&
            firstNode.GetProperty("effectivePortType").GetString() ==
                (category == GraphPortCategory.Signal ? "Signal" : "FloatX3"),
            "MCP inspection did not report the effective reroute type.");
        var secondJson = Complete(LiberaFxMcpTools.InsertReroute(provider, firstId.ToString(),
            target.Id.ToString(), 400, 200, "out", input));
        var secondId = JsonDocument.Parse(secondJson).RootElement.GetProperty("id").GetGuid();
        var read = Complete(LiberaFxMcpTools.GetGraph(provider));
        Require(read.Contains(firstId.ToString(), StringComparison.OrdinalIgnoreCase) &&
            read.Contains(secondId.ToString(), StringComparison.OrdinalIgnoreCase), "MCP graph read omitted reroutes.");
        GraphValidator.Validate(graph.CreateSnapshot());
        Require(binary.SequenceEqual(Compile(graph.CreateSnapshot(), category)), "MCP reroutes changed compilation.");
        var compiled = category == GraphPortCategory.Signal
            ? Complete(LiberaFxMcpTools.CompileSpawnable(provider))
            : Complete(LiberaFxMcpTools.CompileGraph(provider));
        Require(!string.IsNullOrWhiteSpace(compiled), "MCP compilation returned no result.");
        Complete(LiberaFxMcpTools.RemoveReroute(provider, firstId.ToString()));
        Require(graph.Connections.Any(edge => edge.Source.Id == source.Id && edge.Target.Id == secondId),
            "Removing a reroute did not reconnect the chain.");
        GraphValidator.Validate(graph.CreateSnapshot());
        Require(binary.SequenceEqual(Compile(graph.CreateSnapshot(), category)), "Removal changed compilation.");
        Require(graph.History.Undo() && graph.Nodes.Any(node => node.Id == firstId), "Undo removal failed.");
        Complete(LiberaFxMcpTools.RemoveReroute(provider, secondId.ToString()));
        Complete(LiberaFxMcpTools.RemoveReroute(provider, firstId.ToString()));
        Require(GraphSnapshot.ContentEquals(original, graph.CreateSnapshot()), "MCP removal did not restore original graph.");
        Require(binary.SequenceEqual(Compile(graph.CreateSnapshot(), category)), "Restored graph did not compile identically.");
        Require(graph.History.Undo() && graph.History.Undo(), "Undo removal chain failed.");
        Require(graph.History.Undo() && graph.History.Undo() &&
            GraphSnapshot.ContentEquals(original, graph.CreateSnapshot()), "MCP insertion undo failed.");
    }

    private static T Complete<T>(Task<T> task)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromSeconds(10));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted)
        {
            throw new TimeoutException("MCP reroute operation timed out.");
        }
        return task.GetAwaiter().GetResult();
    }

    private static byte[] Compile(GraphSnapshot graph, GraphPortCategory category)
    {
        return category == GraphPortCategory.Signal
            ? SpawnableGroupPackage.Compile(graph).ParentBytecode
            : VfxProgram.Compile(graph).ToBinary();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
