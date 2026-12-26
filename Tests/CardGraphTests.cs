using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>#114: one graph with two displays, Stack and Nodes: which cards and chips the stack shows, the switch, and edits in one seen in the other.</summary>
internal static class CardGraphTests
{
    private const uint Uv = 0, Radial = 5, Ring = 6, Noise = ProceduralResourceSchema.NoiseKind, Warp = 16, Multiply = 18, Power = 23, Saturate = 24, Invert = 25, ParticleParam = 38;

    public static void Run()
    {
        Cells();
        RandomCells();
        Layout();
        Switching();
        Screen();
        Models();
        Branches();
        Sweep();
        Revolve();
        Copies();
        SingleValuePictureTests.Run();
        Console.WriteLine("Card graphs passed: cards and chips, the Stack / Nodes switch with undo, pictures, edits in both, copies.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static string Text(IEnumerable<CardGraph.Cell> cells) => string.Join(' ', cells.Select(cell =>
        (cell.IsChip ? "[" + string.Join(',', cell.Rows) + "]" : string.Join(',', cell.Rows)) + (cell.Unused ? "-" : "") + (cell.Shared ? "+" : "")));

    private static void Cells()
    {
        string Stack(string calculations, int[] outputs, params int[][] inputs) =>
            Text(CardGraph.Stack(inputs, outputs, row => calculations[row] == 'c'));
        Require(Stack("kcck", [3], [], [0], [1], [2]) == "0 [1,2] 3", "Connected calculations between two cards are one chip.");
        Require(Stack("kckck", [4], [], [0], [1], [1, 2], [3]) == "0 [1]+ 2 [3] 4",
            "A calculation before a card and one after it must be two chips, also when they are joined by a wire.");
        Require(Stack("kkcck", [4], [], [], [0], [1], [2, 3]) == "0 1 [2] [3] 4", "Calculations that are not joined are two chips.");
        Require(Stack("kkkc", [1], [], [], [0], [2]) == "1 0- 2- [3]-", "What does not reach the result comes last.");
        Require(Stack("kc", [1], [], [0, 0]) == "0 [1]", "Reading one stage twice is one reader.");
        var calculations = GraphNodeDefinition.All.Where(definition => definition.IsCalculation).ToArray();
        Require(calculations.Length > 0 && calculations.All(definition => definition.PixelOperator is not null), "Only image nodes are calculations today.");
        Require(new[] { "ImageMultiply", "ImageSaturate", "ImageInvert" }.All(kind => GraphNodeDefinition.Find(new(kind))!.IsCalculation) &&
            new[] { "ImageRing", "ImageColorRamp", "ImageWarpUV", "ImageResult" }.All(kind => !GraphNodeDefinition.Find(new(kind))!.IsCalculation),
            "Maths is a calculation, an image operation is a card.");
    }

    // Every row has one place, and every place comes after the places it reads.
    private static void RandomCells()
    {
        var random = new Random(114);
        for (var round = 0; round < 500; round++)
        {
            var count = random.Next(1, 33);
            var inputs = Enumerable.Range(0, count).Select(row => (IReadOnlyList<int>)Enumerable.Range(0, random.Next(0, 4))
                .Where(_ => row > 0).Select(_ => random.Next(row)).Distinct().ToArray()).ToArray();
            var calculation = Enumerable.Range(0, count).Select(_ => random.Next(3) > 0).ToArray();
            var stack = CardGraph.Stack(inputs, [random.Next(count)], row => calculation[row]);
            Require(stack.SelectMany(cell => cell.Rows).Order().SequenceEqual(Enumerable.Range(0, count)), "Every stage must have one place.");
            var seen = new HashSet<int>();
            foreach (var cell in stack)
            {
                Require(cell.Rows.SelectMany(row => inputs[row]).All(source => seen.Contains(source) || cell.Rows.Contains(source)),
                    "A card must come after what it reads: " + Text(stack));
                Require(cell.IsChip ? cell.Rows.All(row => calculation[row]) : cell.Rows.Count == 1 && !calculation[cell.Rows[0]], "Only calculations are in chips.");
                seen.UnionWith(cell.Rows);
            }
        }
    }

    private static ProceduralPixelOperation Op(uint kind, uint a = 0, uint b = 0) => ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = a, InputB = b };

    private static ProceduralRecipe Branched() => new()
    {
        OutputRegister = 7, Operations = [Op(Noise), Op(Warp, 0, 1), Op(Ring, 2), Op(Radial), Op(Multiply, 3, 4), Op(Power, 5), Op(Multiply, 6, 1), Op(Noise)]
    };

    private static void Layout()
    {
        var graph = ProceduralPixelGraph.FromRecipe(Branched(), Guid.NewGuid());
        var places = string.Join(' ', graph.Nodes.Select(node => $"{(node.X - 80) / 300:0},{(node.Y - 80) / 280:0}"));
        Require(places == "0,0 1,2 2,2 0,1 3,1 4,1 5,0 0,2 6,0", "The long wire must have a row without nodes: " + places);
    }

    private static string Program(GraphWorkspaceViewModel graph, Guid id)
    {
        var node = graph.CreateSnapshot().Nodes.Single(item => item.Id == id);
        return ProceduralDefinitionWriter.Encode(ProceduralResourceSchema.Name(node.Kind)!,
            ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(node)), node, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
    }

    private static void Switching()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), Branched());
        Require(!CardGraph.OpensAsNodes(graph.GetNode(id).Parameters), "A new texture opens as Stack.");
        var before = Program(graph, id);
        graph.OpenCardDisplay(graph.GetNode(id), true);
        Require(graph.IsCardGraph && graph.HasCardDisplays && graph.GraphPath.SequenceEqual([id]) && graph.Nodes.Count == 9, "Nodes must show the texture's own graph.");
        Require(Program(graph, id) == before, "The display must not be part of the program.");
        var node = graph.CreateNode(new("ImageRing"), 900, 900);
        Require(graph.Nodes.Contains(node), "An image node can be added in Nodes.");
        graph.NavigateToGraph(0);
        Require(CardGraph.OpensAsNodes(graph.GetNode(id).Parameters), "The choice must stay on the node.");
        Require(ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single()).Operations.Any(op => op.Id == node.Id), "The stack must show a node added in Nodes.");
        graph.OpenProceduralEditor(graph.GetNode(id));
        Require(graph.IsCardGraph, "The node must open with its last display.");
        // A stage edit keeps the choice.
        graph.NavigateToGraph(0);
        graph.ApplyProceduralRecipe(graph.GetNode(id), Branched() with { Resolution = 64 });
        Require(CardGraph.OpensAsNodes(graph.GetNode(id).Parameters), "An edit in the stack must keep the choice.");
    }

    internal static void Pump(Window window, Func<bool> done)
    {
        var until = DateTime.UtcNow.AddSeconds(15);
        do { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Thread.Sleep(5); } while (!done() && DateTime.UtcNow < until);
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
    }

    private static void Screen()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        var value = graph.CreateNode(GraphNodeKind.Float, -300, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), Branched());
        var ring = ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == id)).Operations[2].Id;
        var pin = ProceduralResourceSchema.ScalarPort(ring, 2);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1300, Height = 900 };
        window.Show();
        try
        {
            graph.OpenProceduralEditor(graph.GetNode(id));
            Pump(window, () => graph.IsCardStackOpen);
            Button[] Chips() => view.GetVisualDescendants().OfType<Button>().Where(button => button.Name == "CalculationChip").ToArray();
            // "Expose as pin" beside a value of the selected card: only then the node has the pin.
            var editor = view.GetVisualDescendants().OfType<LiberaFx.Views.Procedural.ProceduralWorkspaceView>().Single(item => item.IsVisible);
            editor.SelectStage(ring);
            Button[] Pins() => view.GetVisualDescendants().OfType<Button>().Where(button => button.Name == "ExposePin").ToArray();
            Pump(window, () => Pins().Length == 5);
            bool HasPin() => graph.GetNode(id).Definition.InputPorts!.Any(port => port.Id == pin);
            Require(Pins().Length == 5 && !HasPin(), "Each value of a ring can be exposed; none is at first.");
            Pins()[2].RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump(window, HasPin);
            Require(HasPin(), "Expose as pin must give the node the pin.");
            Require(graph.TryConnectNodes(graph.GetNode(value), graph.GetNode(id), out var problem, targetPortId: pin), problem ?? "The pin must take a wire.");
            Require(graph is { IsCardStackOpen: true, HasCardDisplays: true, IsCardGraph: false } && Chips().Length == 1, "The stack must show its three calculations as one chip.");
            Chips()[0].RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => graph.IsCardGraph);
            Require(graph is { IsCardGraph: true, IsCardStackOpen: false } && graph.SelectedNodes.Count == 3 &&
                graph.SelectedNodes.All(node => node.BaseDefinition.IsCalculation), "A click on the chip must show its nodes, selected, in Nodes.");
            Pump(window, () => graph.Nodes.All(node => node.Picture is not null));
            Require(graph.Nodes.All(node => node is { HasPicture: true, Picture: not null, HasPictureProblem: false }), "Every image node must show its result.");
            // Only the picture of a node that changed, and of those after it, is drawn again.
            var radial = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == "ImageRadial");
            var multiply = graph.Nodes.Single(node => node.Id == graph.Connections.Single(edge => edge.Source == radial).Target.Id);
            var (unchanged, changed) = (graph.GetNode(ring).Picture, multiply.Picture);
            graph.SetParameter(radial, "scale", System.Text.Json.JsonSerializer.SerializeToElement(.2f));
            Pump(window, () => !ReferenceEquals(multiply.Picture, changed));
            Require(!ReferenceEquals(multiply.Picture, changed) && ReferenceEquals(graph.GetNode(ring).Picture, unchanged), "An edit must redraw what it changes, and only that.");
            // The same button in the Inspector of Nodes: hiding a pin takes its wire, one undo brings both back.
            var softness = graph.GetNode(ring).Definition.Parameters.Single(parameter => parameter.Id == "softness");
            var row = new NodeParameterEditorViewModel(graph, graph.GetNode(ring), softness);
            Require(row is { ShowPublish: true, IsPinExposed: false }, "A value of an image node can be exposed in Nodes.");
            row.PublishCommand.Execute(null);
            Require(row.IsPinExposed && Read().Exposed == 0b10100, "Expose as pin must keep the pins that are there.");
            graph.SetPinExposed(graph.GetNode(ring), "radius", false);
            Require(Read().Exposed == 0b10000 && graph.CreateSnapshot().Connections.Count == 0, "Hiding a pin must take its wire away.");
            Require(graph.History.Undo() && graph.CreateSnapshot().Connections.Count == 1 && Read().Exposed == 0b10100, "Undo must bring the pin and its wire back.");
            ProceduralPixelOperation Read() => ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == id))
                .Operations.Single(op => op.Id == ring);
            // Removing the stage an outside wire goes to removes the wire; one undo brings both back.
            graph.DeleteNode(graph.GetNode(ring));
            var snapshot = graph.CreateSnapshot();
            Require(snapshot.Connections.Count == 0, "The wire to a pin of a removed node must go.");
            Pump(window, () => multiply.Picture is not null);
            Require(graph.History.Undo() && graph.CreateSnapshot().Connections.Count == 1, "Undo must bring the node and its outside wire back.");
            // Opening Nodes shows the whole graph, also after the canvas was moved.
            graph.SwitchCardDisplay(false);
            Pump(window, () => graph.IsCardStackOpen);
            graph.SwitchCardDisplay(true);
            GraphNodeView[] Shown() => [.. view.GetVisualDescendants().OfType<GraphNodeView>().Where(node => node.IsEffectivelyVisible)];
            Pump(window, () => Shown().Length == 9);
            var canvas = view.GetVisualDescendants().OfType<ScrollViewer>().Single(item => item.Name == "GraphScrollViewer");
            bool Whole() => Shown().All(node =>
                node.TranslatePoint(default, canvas) is { X: >= 0, Y: >= 0 } && node.TranslatePoint(new(node.Bounds.Width, node.Bounds.Height), canvas) is { } end &&
                end.X <= canvas.Viewport.Width + 1 && end.Y <= canvas.Viewport.Height + 1);
            Pump(window, Whole);
            Require(Whole(), "Opening Nodes must show every node.");
            graph.SelectNode(graph.GetNode(ring));
            graph.SwitchCardDisplay(false);
            Pump(window, () => graph.IsCardStackOpen);
            Require(graph is { IsCardStackOpen: true, IsCardGraph: false } && graph.GraphPath.Count == 0 && Chips().Length == 1, "The switch must show the stack again.");
            Require(graph.History.Undo(), "The switch is one step of the history.");
            Pump(window, () => graph.IsCardGraph);
            Require(graph.IsCardGraph, "Undo of the switch must show the display it brings back.");
            Require(graph.History.Redo(), "The switch can be done again.");
            Pump(window, () => graph.IsCardStackOpen);
            Require(graph.IsCardStackOpen, "Redo must show the stack.");
            graph.NavigateBack();
            Pump(window, () => graph.IsCardGraph);
            Require(graph.IsCardGraph, "Back must show the display that was open before.");
        }
        finally { window.Close(); }
    }

    // #192: a Procedural Model of the Attribute Graph opens as Nodes too, with a picture of the mesh on every node.
    private static void Models()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        Require(graph.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        var model = graph.CreateNode(new("ProceduralModel"), 0, 0);
        graph.ApplyProceduralRecipe(model, new ProceduralRecipe { Shape = 8, Size = [1, 3, 1], Modifiers = [ProceduralGeometryGraph.CreateModifier(0), ProceduralGeometryGraph.CreateModifier(5)] });
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1300, Height = 900 };
        window.Show();
        try
        {
            graph.OpenCardDisplay(graph.GetNode(model.Id), true);
            Require(graph is { IsCardGraph: true, CurrentLayer: GraphLayer.Effect } && graph.Nodes.Count == 4, $"The model's own graph is an ordinary canvas: {graph.IsCardGraph} {graph.CurrentLayer} {graph.Nodes.Count} {string.Join(',', graph.GraphPath)}.");
            Pump(window, () => graph.Nodes.All(node => node.Picture is not null));
            Require(graph.Nodes.All(node => node is { Picture: not null, HasPictureProblem: false }), "Every geometry node must show its mesh: " +
                string.Join("; ", graph.Nodes.Select(node => node.PictureProblem)));
            if (Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF") is { Length: > 0 } capture)
            {
                Directory.CreateDirectory(capture);
                using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(new PixelSize(1300, 900));
                bitmap.Render(view);
                bitmap.Save(Path.Combine(capture, "model-nodes.png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
            }
            var bend = graph.CreateNode(new("GeometryBend"), 300, 600);
            Pump(window, () => bend.HasPictureProblem);
            Require(bend.PictureProblem.Contains("needs a geometry", StringComparison.Ordinal), "A node without a wire says what it needs.");
            var twist = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == "GeometryTwist");
            graph.SetPinExposed(twist, "angle", true);
            var snapshot = GraphLayers.Find(graph.CreateSnapshot(), GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => node.Id == model.Id);
            Require(ProceduralResourceSchema.ReadEffective(snapshot).Modifiers is [{ Exposed: 1 }, { Exposed: 0 }], "The unwired node is kept and not in the model; the angle is a pin.");
        }
        finally { window.Close(); }
    }

    // #192: the stack of a model with branches: every row is a card, and an edit of one keeps the others.
    private static void Branches()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(LiberaFx.Services.Samples.ParticleSamples.Create("DirectPetals"));
        GraphNodeViewModel Model() => graph.Nodes.Single(node => ProceduralGraph.IsModel(node.BaseDefinition.Kind));
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1500, Height = 1100 };
        window.Show();
        try
        {
            graph.OpenCardDisplay(Model(), false);
            Pump(window, () => graph.IsCardStackOpen);
            var flow = view.GetVisualDescendants().OfType<StackPanel>().Single(panel => panel.Name == "FlowPanel");
            Button[] Cards() => flow.Children.OfType<Button>().ToArray();
            string Name(Button card) => Avalonia.Automation.AutomationProperties.GetName(card)!;
            Require(Cards().Length == 10, "Nine rows and the result: " + string.Join(", ", Cards().Select(Name)));
            Require(Model().ChildGraph is not null && Cards()[6].GetVisualDescendants().OfType<TextBlock>().Any(text => text.Text!.Contains("#4, #5", StringComparison.Ordinal)), "A Merge names the steps it reads.");
            Proof(view, "petals-stack.png");
            void Choose(int card, string menu, string? item = null)
            {
                var entry = Cards()[card].ContextMenu!.ItemsSource!.OfType<MenuItem>().Single(value => Equals(value.Header, T(menu)));
                if (item is not null) entry = entry.ItemsSource!.OfType<MenuItem>().Single(value => Equals(value.Header, T(item)));
                entry.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
                Pump(window, () => true);
            }
            string Rows() => string.Join(' ', ProceduralGeometryGraph.Read(Model().ChildGraph!).Select(row => row.Kind.Value["Geometry".Length..]));
            foreach (var row in new[] { 3, 6, 8 })
            {
                var owner = graph.CreateSnapshot().Nodes.Single(node => ProceduralGraph.IsModel(node.Kind));
                var mesh = new LiberaFx.Views.Procedural.ProceduralMeshPreviewView { Width = 800, Height = 800 };
                mesh.Show(LiberaFx.Services.Procedural.ProceduralMeshPreview.Render(ProceduralGraph.Showing(owner, ProceduralGeometryGraph.Read(owner.ChildGraph!)[row].Id), 0, default));
                mesh.Measure(new(800, 800)); mesh.Arrange(new(0, 0, 800, 800));
                Proof(mesh, $"mesh{row}.png");
            }
            Choose(5, "AddBelow", "Modifier.Twist");
            Require(Rows() == "Shape Transform Bend Array Transform Shape Twist Merge Shape CopyToPoints", "A card goes into the branch of the card above it: " + Rows());
            Choose(9, "Remove");
            Require(Rows() == "Shape Transform Bend Array Transform Shape Twist Merge", "The points go with the Copy to Points: " + Rows());
            Require(graph.History.Undo() && graph.History.Undo(), "Both edits can be undone.");
            Require(Rows() == "Shape Transform Bend Array Transform Shape Merge Shape CopyToPoints" && graph.Connections.Any(edge => edge.Target == Model()), "Undo brings the branches back.");
            // The points from a Point Set that the effect does not have yet: the Points input, and what only it read, go.
            Pump(window, () => true);
            Cards()[8].RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => true);
            ComboBox PointsFrom() => view.GetVisualDescendants().OfType<ComboBox>().Single(box => box.ItemsSource!.Cast<object>().Contains("Point Set"));
            PointsFrom().SelectedIndex = 1;
            Pump(window, () => true);
            Require(Rows() == "Shape Transform Bend Array Transform Shape Merge CopyToPoints" &&
                Cards()[7].GetVisualDescendants().OfType<TextBlock>().Any(text => text.Text!.Contains("#6, ", StringComparison.Ordinal)), "The card names its Point Set: " + Rows());
            Proof(view, "petals-point-set.png");
            // The stack stays open when an edit of another graph is undone, and its lists follow: what it shows itself did not change.
            string[] Sets() => [.. view.GetVisualDescendants().OfType<ComboBox>().Single(box => box.ItemsSource!.Cast<object>().Contains(LiberaFx.Services.Settings.LocalizationService.Shared.Get("PointSet.None"))).ItemsSource!.Cast<string>()];
            graph.AddShapeFor("Sphere", (root, _) => root);
            Pump(window, () => true);
            Require(Sets().Any(name => name.Contains("Sphere", StringComparison.Ordinal)), "A new Point Set is in the list: " + string.Join(", ", Sets()));
            Require(graph.History.Undo(), "The new Point Set can be undone.");
            Pump(window, () => true);
            Require(graph.IsCardStackOpen && !Sets().Any(name => name.Contains("Sphere", StringComparison.Ordinal)), "Undo takes the Point Set out of the list: " + string.Join(", ", Sets()));
            Require(graph.History.Undo(), "The choice can be undone.");
            Pump(window, () => true);
            graph.OpenCardDisplay(Model(), true);
            Pump(window, () => graph.IsCardGraph && graph.Nodes.All(node => node.Picture is not null));
            Require(graph.Nodes.All(node => node is { Picture: not null, HasPictureProblem: false }), "Every node shows its mesh: " +
                string.Join("; ", graph.Nodes.Select(node => node.PictureProblem)));
            var merge = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == ProceduralGeometryGraph.MergeKind);
            Proof(view, "petals-nodes.png");
            Require(merge.VisibleInputPorts.Select(port => port.Id).SequenceEqual(["geometry1", "geometry2", "geometry3"]), "A Merge shows one free input.");
            graph.Connections.Remove(graph.Connections.Single(edge => edge.Target == merge && edge.TargetPortId == "geometry2"));
            Require(merge.VisibleInputPorts.Count == 2, "A freed input takes the next one away.");
            var copies = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == ProceduralGeometryGraph.CopyKind);
            graph.SetParameter(copies, ProceduralGeometryGraph.PointsFrom, System.Text.Json.JsonSerializer.SerializeToElement(ProceduralGeometryGraph.FromPointSet));
            Require(copies.VisibleInputPorts.Count == 2, "A wired input stays in sight.");
            graph.Connections.Remove(graph.Connections.Single(edge => edge.Target == copies && edge.TargetPortId == ProceduralGeometryGraph.PointsPort));
            Require(copies.VisibleInputPorts.Select(port => port.Id).SequenceEqual(["geometry"]), "With a Point Set there is no Points input.");
        }
        finally { window.Close(); }
    }

    // #192: the card of a Sweep: it starts a model as a Shape does, its numbers can be pins and its curves are edited in place.
    private static void Sweep()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(LiberaFx.Services.Samples.ParticleSamples.Create(LiberaFx.Services.Samples.ParticleSamples.TornadoName));
        GraphNodeViewModel Model() => graph.Nodes.Single(node => ProceduralGraph.IsModel(node.BaseDefinition.Kind) && node.Name == "Funnel");
        GeometrySweep? Read() => ProceduralGeometryGraph.Read(Model().ChildGraph!)[0].Sweep;
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1500, Height = 1500 };
        window.Show();
        try
        {
            graph.OpenCardDisplay(Model(), false);
            Pump(window, () => graph.IsCardStackOpen);
            Button[] Cards() => view.GetVisualDescendants().OfType<StackPanel>().Single(panel => panel.Name == "FlowPanel").Children.OfType<Button>().ToArray();
            string[] Texts() => [.. view.GetVisualDescendants().OfType<TextBlock>().Select(text => text.Text ?? "")];
            Cards()[0].RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => true);
            Require(Texts().Contains(T("Modifier.Sweep")) && Texts().Any(text => text.Contains("48×96", StringComparison.Ordinal)), "The first card is the Sweep, with its numbers.");
            Proof(view, "tornado-stack.png");
            LiberaFx.Views.Controls.CurveKeysEditor Curve(int index) => view.GetVisualDescendants().OfType<LiberaFx.Views.Controls.CurveKeysEditor>().ElementAt(index);
            Require(Curve(0).Curve.Keys.Count == 4 && Curve(1).Curve.Keys.Count == 2, "The curves of the radius and the twist.");
            Curve(0).GetVisualDescendants().OfType<Button>().Last().RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => true);
            Require(Read()!.RadiusCurve.Keys.Select(key => key.Value).SequenceEqual([0d, 1, 0]) && Read()!.TwistCurve.Keys.Count == 2, "A ready curve of the radius.");
            Require(graph.History.Undo() && Read()!.RadiusCurve.Keys is { Count: 4 } keys && keys[3].Value == 1, "One undo brings the curve back.");
            Pump(window, () => true);
            ComboBox Choice(string item) => view.GetVisualDescendants().OfType<ComboBox>().Single(box => box.ItemsSource!.Cast<object>().Contains(T(item)));
            Choice("SweepPath.Helix").SelectedIndex = 2;
            Pump(window, () => true);
            Require(Read()!.Path == 2 && Texts().Contains(T("SweepPathRadiusTo")), "A helix shows its radii and turns.");
            Choice("SweepPath.Helix").SelectedIndex = GeometrySweep.PointSetPath;
            Pump(window, () => true);
            Require(Read()!.Path == GeometrySweep.PointSetPath && !Texts().Contains(T("SweepPathRadiusTo")) && !Texts().Contains(T("SweepLength")) &&
                Texts().Contains(LiberaFx.Services.Settings.LocalizationService.Shared.Get("PointSet.PointSet")), "A spline has the choice of its Point Set only.");
            Require(graph.History.Undo() && Read()!.Path == 2, "Back to the helix.");
            Pump(window, () => true);
            Choice("Modifier.Sweep").SelectedIndex = 0;
            Pump(window, () => true);
            Require(Read() is null && ProceduralGeometryGraph.Read(Model().ChildGraph!) is [{ Shape: not null }, _], "The card starts from a Shape.");
            Choice("Modifier.Sweep").SelectedIndex = 2;
            Pump(window, () => true);
            Require(ProceduralGeometryGraph.Read(Model().ChildGraph!) is [{ Mesh.PointSet: "" }, _] && Texts().Any(text => text.Contains(T("GeometryPointSetDesc"), StringComparison.Ordinal)),
                "The card starts from a Point Set, and none is chosen yet.");
            Proof(view, "point-set-start-stack.png");
            Require(graph.History.Undo(), "Back to the Shape.");
            Require(graph.History.Undo() && Read()!.Path == 2 && graph.History.Undo() && Read()!.Path == 0, "Both choices can be undone.");
            Require(graph.Connections.Any(edge => edge.Target == Model()), "The wire of End is there again.");
            graph.OpenCardDisplay(Model(), true);
            Pump(window, () => graph.IsCardGraph && graph.Nodes.All(node => node.Picture is not null));
            var node = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == ProceduralGeometryGraph.SweepKind);
            Require(!node.HasPictureProblem, "The Sweep's node shows its mesh: " + node.PictureProblem);
            graph.SetPinExposed(node, "twist", true);
            Require(Read0().Exposed == 10, "The twist is a pin too.");
            graph.SelectNode(node);
            Pump(window, () => true);
            Proof(view, "tornado-nodes.png");
            // In the Inspector of the node.
            var curves = graph.GetNode(node.Id).InlineParameters.Single(parameter => parameter.Id == "radiusCurve");
            var field = new Window { Content = new LiberaFx.Views.Controls.ParameterEditorHost { DataContext = curves } };
            field.Show();
            Pump(field, () => true);
            var editor = field.GetVisualDescendants().OfType<LiberaFx.Views.Controls.CurveKeysEditor>().Single();
            editor.GetVisualDescendants().OfType<Button>().First().RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(field, () => true);
            Require(Read0().RadiusCurve.Keys.Select(key => key.Value).SequenceEqual([0d, 1]), "The Inspector edits the same curve.");
            Require(graph.History.Undo() && Read0().RadiusCurve.Keys.Count == 4, "And undo brings it back.");
            field.Close();
            GeometrySweep Read0() => ProceduralGeometryGraph.Read(graph.CreateSnapshot().Nodes.Single(n => ProceduralGraph.IsModel(n.Kind) && n.Name == "Funnel").ChildGraph!)[0].Sweep!;
        }
        finally { window.Close(); }
    }

    // #192: the card of a Revolve: it starts a model, each profile shows its own numbers, and a number that means something else starts again.
    private static void Revolve()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(LiberaFx.Services.Samples.ParticleSamples.Create(LiberaFx.Services.Samples.ParticleSamples.DomeBurstName));
        GraphNodeViewModel Model(string name) => graph.Nodes.Single(node => ProceduralGraph.IsModel(node.BaseDefinition.Kind) && node.Name == name);
        GeometrySweep Read() => ProceduralGeometryGraph.Read(Model("Wave").ChildGraph!)[0].Sweep!;
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1500, Height = 1500 };
        window.Show();
        try
        {
            graph.OpenCardDisplay(Model("Wave"), false);
            Pump(window, () => graph.IsCardStackOpen);
            view.GetVisualDescendants().OfType<StackPanel>().Single(panel => panel.Name == "FlowPanel").Children.OfType<Button>().First().RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => true);
            string[] Texts() => [.. view.GetVisualDescendants().OfType<TextBlock>().Select(text => text.Text ?? "")];
            ComboBox Choice(string item) => view.GetVisualDescendants().OfType<ComboBox>().Single(box => box.ItemsSource!.Cast<object>().Contains(T(item)));
            Require(Texts().Contains(T("Modifier.Revolve")) && Texts().Any(text => text.Contains("96×32", StringComparison.Ordinal)), "The first card is the Revolve, with its numbers.");
            Require(Texts().Contains(T("RevolveInnerRadius")) && Texts().Contains(T("RevolveOuterRadius")) && Texts().Contains(T("Parameter.Height")) && !Texts().Contains(T("Parameter.Radius")) &&
                Texts().Contains(T("RevolveCurve.Flat")), "A flat profile has two radii, and its curve is a height.");
            Proof(view, "revolve-flat-stack.png");
            Choice("RevolveProfile.Upright").SelectedIndex = 0;
            Pump(window, () => true);
            Require(Read() is { Path: 0, Radius: .5f, Revolves: true } && Texts().Contains(T("RevolveHeight")) && !Texts().Contains(T("RevolveInnerRadius")), "An upright profile has a height, and a radius to start with.");
            Choice("RevolveProfile.Upright").SelectedIndex = 2;
            Pump(window, () => true);
            Require(Read() is { Path: GeometrySweep.PointSetPath, Radius: 1 } && Texts().Contains(LiberaFx.Services.Settings.LocalizationService.Shared.Get("PointSet.PointSet")), "A spline has its Point Set and a factor of 1.");
            Require(graph.History.Undo() && graph.History.Undo() && Read() is { Path: GeometrySweep.FlatPath, Radius: .3f }, "Both choices can be undone.");
            Pump(window, () => true);
            Choice("Modifier.Revolve").SelectedIndex = 0;
            Pump(window, () => true);
            Choice("Modifier.Revolve").SelectedIndex = 3;
            Pump(window, () => true);
            Require(Read() is { Revolves: true, Path: 0 }, "A model starts from a Shape or a Revolve.");
            Require(graph.History.Undo() && graph.History.Undo() && Read().Path == GeometrySweep.FlatPath, "Back to the wave.");
            graph.OpenCardDisplay(Model("Dome"), true);
            Pump(window, () => graph.IsCardGraph && graph.Nodes.All(node => node.Picture is not null));
            var node = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == ProceduralGeometryGraph.RevolveKind);
            Require(!node.HasPictureProblem, "The Revolve's node shows its mesh: " + node.PictureProblem);
            graph.SelectNode(node);
            Pump(window, () => true);
            Proof(view, "revolve-dome-nodes.png");
        }
        finally { window.Close(); }
    }

    private static string T(string key) => LiberaFx.Services.Settings.LocalizationService.Shared.Get("Procedural." + key);

    internal static void Proof(Control view, string name)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF") is not { Length: > 0 } capture) return;
        Directory.CreateDirectory(capture);
        using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(new PixelSize((int)view.Bounds.Width, (int)view.Bounds.Height));
        bitmap.Render(view);
        bitmap.Save(Path.Combine(capture, name), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
    }

    private static void Copies()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var (first, second) = (graph.CreateNode(new("ProceduralMaterial"), 0, 0).Id, graph.CreateNode(new("ProceduralMaterial"), 0, 600).Id);
        graph.ApplyProceduralRecipe(graph.GetNode(first), new() { Operations = [Op(ParticleParam), Op(Invert, 1), Op(Saturate, 2)], OutputRegister = 3 });
        Guid[] Links(Guid owner) => ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == owner)))
            .Select(parameter => parameter.Id).ToArray();
        var link = Links(first).Single();
        var copied = graph.CreateSnapshot().Nodes.Single(node => node.Id == first).ChildGraph!;
        copied = copied with { Nodes = copied.Nodes.Where(node => !ProceduralPixelGraph.IsResult(node.Kind)).ToArray(),
            Connections = copied.Connections.Where(edge => edge.TargetPortId != "color").ToArray() };
        graph.OpenCardDisplay(graph.GetNode(first), true);
        graph.PasteSnapshot(copied, 0, 900);
        Require(Links(first) is [var kept, var own] && kept == link && own != link, "A particle parameter copied beside its original needs its own link.");
        graph.NavigateToGraph(0);
        graph.OpenCardDisplay(graph.GetNode(second), true);
        var count = graph.Nodes.Count;
        graph.PasteSnapshot(copied, 0, 900);
        Require(Links(second).Single() == link, "A particle parameter copied to another material keeps its link.");
        Require(graph.Nodes.Count == count + 3, "Nodes copied to another material must be in its graph.");
    }
}
