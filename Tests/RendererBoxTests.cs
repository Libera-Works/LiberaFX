using System.Text;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

// #413: what the preview drew outside the Bounds of a GPU renderer (docs/design/bounds.md §5): the engines' message, the distance and
// the side in the problems, the box at the camera, and the button that makes the box fit.
internal static class RendererBoxTests
{
    public static void Run()
    {
        Message();
        Warning(ribbon: false);
        Warning(ribbon: true);
        Nested();
        OnGpuCard();
        Camera();
        Unmeasured();
        Views();
        Console.WriteLine("Renderer boxes: the message, the distance per side, the camera, the fitted box in one undo step and the views passed.");
    }

    /// <summary>
    /// The effects of draw_box_smoke.gd: bounds-draw-sprite / -model draw every particle at (7, 0, 0), 2 m past the default box, -inside draws
    /// them at the origin, -ribbon is a trail of moving particles, -grows is a model that gets 2 m deep in the first second (-grows-cpu: as a
    /// Direct Draw). bounds-draw.json names their GPU Particle and renderer.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        var names = new Dictionary<string, object>();
        void Write(string name, GraphSnapshot graph, bool ribbon)
        {
            File.WriteAllBytes(Path.Combine(directory, $"bounds-draw-{name}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            var particle = graph.Nodes.Single(node => GpuParticleEditorService.IsGpu(node.Kind));
            var renderer = particle.ChildGraph!.Nodes.First(node => ribbon ? RibbonRendererSchema.Is(node.Kind) : GpuRenderGraph.IsRenderer(node.Kind));
            names[name] = new { node = particle.Id.ToString("D"), renderer = Key(renderer) };
        }
        Write("sprite", DrawnAt(Sprite(), 7), false);
        Write("model", DrawnAt(GpuModelRendererTests.ProceduralSample(out _), 7), false);
        Write("grows", Growing(DrawnAt(GpuModelRendererTests.ProceduralSample(out _), 7)), false);
        File.WriteAllBytes(Path.Combine(directory, "bounds-draw-grows-cpu.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            Growing(MaterialParameterFixtures.ShapeGraph("direct-shape", "", material: RenderTargetTests.RingMaterial())))));
        Write("inside", DrawnAt(Sprite(), 0), false);
        Write("ribbon", Ribbon(), true);
        File.WriteAllText(Path.Combine(directory, "bounds-draw.json"), JsonSerializer.Serialize(names));
    }

    // The Procedural Model is a flat square of one metre. In the first second two of its corners go 1 m to the front and two 1 m to the back.
    private static GraphSnapshot Growing(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => !ProceduralGraph.IsModel(node.Kind) ? node : ProceduralGraph.WithRecipe(node with { ChildGraph = null, Parameters = null },
            new ProceduralRecipe
            {
                Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Plane"), SegmentsU = 1, SegmentsV = 1,
                // Wave along Z: amplitude, frequency along U, phase and speed in turns.
                Modifiers = [new() { Kind = 3, Flags = 1 | 16, Axis = 2, Values = [1, .5f, 0, .25f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }]
            }, ownStages: false))]
    };

    private static GraphSnapshot Sprite()
    {
        var graph = RenderTargetTests.GpuSample(out var gpu, null);
        return graph with { Nodes = [.. graph.Nodes.Where(node => node.Id == gpu.Id)], Connections = [] };
    }

    private static GraphSnapshot Ribbon() => TopologyLayerTests.GpuParticles(Node(TopologyLayer.TrailKind.Value));

    private static GraphNodeSnapshot Node(string type, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
    }

    // The Render Graph's Position does not read the particle, but a fixed place.
    private static GraphSnapshot DrawnAt(GraphSnapshot graph, double x)
    {
        GraphSnapshot Placed(GraphSnapshot render)
        {
            var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            var matrix = Node("MatrixCompose", ("row0", "vector4", new[] { 1, 0, 0, x }), ("row1", "vector4", new double[] { 0, 1, 0, 0 }),
                ("row2", "vector4", new double[] { 0, 0, 1, 0 }), ("row3", "vector4", new double[] { 0, 0, 0, 1 }));
            var place = Node("DecomposeTransform");
            return render with
            {
                Nodes = [.. render.Nodes, matrix, place],
                Connections = [.. render.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "position"),
                    new(matrix.Id, place.Id, "matrix", "value"), new(place.Id, output.Id, "position", "position")]
            };
        }
        GraphSnapshot Visit(GraphSnapshot level) => level with
        {
            Nodes = [.. level.Nodes.Select(node => node.ChildGraph is not { } child ? node :
                node with { ChildGraph = GpuRenderGraph.IsRenderer(node.Kind) ? Placed(child) : Visit(child) })]
        };
        return Visit(graph);
    }

    private static string Key(GraphNodeSnapshot renderer) =>
        RibbonRendererSchema.Is(renderer.Kind) ? renderer.Id.ToString("D") : GpuRenderGraph.FlowId(renderer)!;

    private static PreviewDrawnBox Drawn(Guid node, string renderer, double[] min, double[] max, bool camera = false, DrawnBox? near = null) =>
        new(node, renderer, camera, new(min, max), near ?? new([90, 90, 90], [99, 99, 99]));

    private static void Message()
    {
        var telemetry = new PreviewTelemetryStore();
        var engine = Guid.NewGuid();
        telemetry.Connect(engine, 3, _ => Task.CompletedTask);
        Require(telemetry.Receive(engine, """{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["statistics"]}"""u8.ToArray()), "The peer says hello.");
        const string box = """{"node":"6f0c7d1e-58a2-4d0b-9f3e-2b1a4c5d6e7f","renderer":"render","camera":false,"min":[-1,0,-1.5],"max":[1,2,1],"nearMin":[-3,-3,-3],"nearMax":[3,3,3]}""";
        bool Send(string boxes) => telemetry.Receive(engine, Encoding.UTF8.GetBytes(
            $$"""{"type":"statistics","programSequence":3,"counters":{},"limits":{},"boxes":[{{boxes}}]}"""));
        Require(Send(box) && telemetry.Clients(engine).Single().Statistics!.Boxes.Single() is { Renderer: "render", Camera: false } read &&
            read.Box.Equals(new DrawnBox([-1, 0, -1.5], [1, 2, 1])) && read.Near.Equals(new DrawnBox([-3, -3, -3], [3, 3, 3])), "A box is read.");
        foreach (var wrong in new[] { box.Replace("[1,2,1]", "[1,2]"), box.Replace("[1,2,1]", "[1,-2,1]"), box.Replace("\"render\"", "\"\""), box.Replace("false", "0"),
                     box.Replace("6f0c", "zz"), box.Replace("\"min\"", "\"low\""), string.Join(",", Enumerable.Repeat(box, 65)) })
            Require(!Send(wrong), "A wrong box is refused: " + wrong[..Math.Min(wrong.Length, 250)]);
    }

    private static GraphWorkspaceViewModel Open(GraphSnapshot graph)
    {
        var root = new GraphWorkspaceViewModel(new UndoRedoManager());
        root.InitializeFromSnapshot(RibbonTestGraphs.Direct(graph));
        return root;
    }

    private static (GraphNodeSnapshot Particle, GraphNodeSnapshot Renderer) Find(GraphSnapshot graph, bool ribbon)
    {
        var particle = graph.Nodes.Single(node => GpuParticleEditorService.IsGpu(node.Kind));
        return (particle, particle.ChildGraph!.Nodes.First(node => ribbon ? RibbonRendererSchema.Is(node.Kind) : GpuRenderGraph.IsRenderer(node.Kind)));
    }

    private static string[] Problems(GraphWorkspaceViewModel graph) =>
        [.. graph.TypeProblems.Select(problem => problem.Message).Where(message => message.Contains(LocalizationService.Shared.Get("Bounds.Outside", "|").Split('|')[0], StringComparison.Ordinal))];

    private static void Warning(bool ribbon)
    {
        var label = ribbon ? "ribbon" : "sprite";
        var graph = ribbon ? Ribbon() : Sprite();
        var root = Open(graph);
        var (particle, renderer) = Find(graph, ribbon);
        var place = new[] { particle.Id };
        Require(root.Measured(place, renderer.Id) is null && Problems(root).Length == 0, $"The {label}: nothing drawn, nothing said.");
        root.SetDrawnBoxes([Drawn(particle.Id, Key(renderer), [-1, -1, -1], [5.004, 5, 5])]);
        Require(root.Measured(place, renderer.Id) is { Outside: null } && Problems(root).Length == 0, $"The {label}: drawn inside its box, nothing said.");
        // Two engines, each with another part of it.
        var steps = root.History.CurrentNodeId;
        root.SetDrawnBoxes([Drawn(particle.Id, Key(renderer), [-1, -1, -1], [7.5, 1, 1]), Drawn(particle.Id, Key(renderer), [-1, -6, -1], [1, 1, 1])]);
        var problem = Problems(root).Single();
        var text = LocalizationService.Shared;
        Require(problem.Contains(renderer.Name) && problem.Contains(text.Get("Bounds.Side.Right", "2.5") + text.Get("Bounds.SideSeparator") + text.Get("Bounds.Side.Down", "1")) &&
            !problem.Contains(text.Get("Bounds.FollowsCamera")), $"The {label}: both sides and distances, the farthest first: {problem}");
        Require(root.Nodes.Single(node => node.Id == particle.Id).DiagnosticText.Contains(problem), $"The {label}: the card of the GPU Particle has the warning.");
        Require(root.History.CurrentNodeId == steps && Resolve(root, ribbon).Extent!.All(value => value == 5), $"The {label}: no box changes by itself.");

        root.FitBoundsToPreview(place, renderer.Id);
        var fitted = Resolve(root, ribbon);
        // 8.5 x 7 x 2 m, and 10 % more.
        Require(fitted.Center!.SequenceEqual([3.25, -2.5, 0]) && fitted.Extent!.Zip(new[] { 4.68, 3.85, 1.1 }).All(pair => Math.Abs(pair.First - pair.Second) < 1e-9),
            $"The {label}: the box holds everything seen, with room: {string.Join(" ", fitted.Center!)} / {string.Join(" ", fitted.Extent!)}");
        Require(Problems(root).Length == 0 && root.Measured(place, renderer.Id) is { Outside: null }, $"The {label}: the warning is gone.");
        Require(root.History.Undo() && Resolve(root, ribbon) is { } before && before.Extent!.All(value => value == 5) && before.Center!.All(value => value == 0) &&
            Problems(root).Length == 1, $"The {label}: one undo step brings the box and the warning back.");
        root.SetDrawnBoxes([]);
        Require(Problems(root).Length == 0, $"The {label}: a new program starts without a warning.");
    }

    private static RendererBoundsPayload Resolve(GraphWorkspaceViewModel root, bool ribbon) =>
        RendererBounds.Resolve(Find(root.CreateSnapshot(), ribbon).Renderer, gpu: true);

    /// <summary>#562: a Particle card with an automatic box, on the GPU: it is compiled, and what is drawn outside of the box is said and fitted.</summary>
    private static void OnGpuCard()
    {
        var root = new GraphWorkspaceViewModel(new UndoRedoManager());
        var card = root.CreateNode(new("CpuParticle")).Id;
        root.SetParameter(root.GetNode(card), RunsOnSetting.ParameterId, System.Text.Json.JsonSerializer.SerializeToElement(RunsOnSetting.Gpu));
        var renderer = root.CreateSnapshot().Nodes.Single(node => node.Id == card).ChildGraph!.Nodes.First(node => CpuParticleSchema.IsRenderer(node.Kind));
        RendererBoundsPayload Bounds() => RendererBounds.Resolve(RendererBounds.OnGpu(root.CreateSnapshot().Nodes.Single(node => node.Id == card).ChildGraph!.Nodes.Single(node => node.Id == renderer.Id)), gpu: true);
        Require(Bounds() is { Mode: "fixed" } box && box.Extent!.All(value => value == 5), "Automatic is the box of a GPU renderer.");
        root.SetDrawnBoxes([Drawn(card, renderer.Id.ToString("N"), [-1, -1, -1], [5, 5, 5])]);
        Require(root.Measured([card], renderer.Id) is { Outside: null } && Problems(root).Length == 0, "A card on the GPU says nothing while all is inside.");
        root.SetDrawnBoxes([Drawn(card, renderer.Id.ToString("N"), [-1, -1, -1], [7.5, 1, 1])]);
        Require(Problems(root).Length == 1, "A card on the GPU says what is drawn outside of its box.");
        root.FitBoundsToPreview([card], renderer.Id);
        Require(Bounds() is { Mode: "fixed" } fitted && Math.Abs(fitted.Center![0] - 3.25) < 1e-9 && Problems(root).Length == 0, "The button makes the box fixed, and it holds everything.");
        Converter.Cpu.SpawnableGroupPackage.Compile(root.DocumentSnapshot());
        root.SetParameter(root.GetNode(card), RunsOnSetting.ParameterId, System.Text.Json.JsonSerializer.SerializeToElement(RunsOnSetting.Cpu));
        Require(root.Measured([card], renderer.Id) is null, "On the CPU the numbers of the GPU say nothing.");
    }

    // The GPU Particle is inside a Spawnable Group: the group's card says it, with the names.
    private static void Nested()
    {
        var graph = Sprite();
        var (particle, renderer) = Find(graph, false);
        var definition = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        var group = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Shot", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: graph);
        var measured = RendererBoxCheck.Measured(new GraphSnapshot([group], []), [Drawn(particle.Id, Key(renderer), [0, 0, 0], [1, 9, 1])]).Single();
        Require(measured.Path.SequenceEqual([group.Id]) && measured.Outside is { } past && past.SequenceEqual([0, 0, 0, 0, 4, 0]), "A renderer inside a group is found.");
        Require(RendererBoxCheck.Measured(new GraphSnapshot([group], []), [Drawn(Guid.NewGuid(), Key(renderer), [0, 0, 0], [1, 9, 1]),
            Drawn(particle.Id, "gone", [0, 0, 0], [1, 9, 1])]).Count == 0, "Nodes and renderers that are gone say nothing.");
    }

    private static void Camera()
    {
        var graph = Sprite();
        var (particle, renderer) = Find(graph, false);
        var follows = LocalizationService.Shared.Get("Bounds.FollowsCamera");
        var near = new DrawnBox([-4, -4, -4], [4, 4, 4]);
        string Said(GraphNodeSnapshot owner, bool camera, DrawnBox around) => RendererBoxCheck.OfParticle(owner,
            [Drawn(owner.Id, Key(renderer), [-1, -1, -1], [60, 1, 1], camera, around)]).Select(RendererBoxCheck.Describe).SingleOrDefault() ?? "none";
        Require(Said(particle, false, near).Contains(follows), "Drawn around a moving camera: the text names the mode for it.");
        Require(!Said(particle, false, new([-90, -4, -4], [4, 4, 4])).Contains(follows), "An effect that stays behind does not follow the camera.");
        var boxed = BoundsTests.WithBounds(graph, (RendererBounds.ModeParameterId, "string", RendererBounds.Camera)).Nodes.Single();
        Require(Said(boxed, false, near) == "none", "Numbers of the other mode are not compared.");
        Require(Said(boxed, true, near) is { Length: > 0 } said && !said.Contains(follows), "A box at the camera warns too, without that advice.");
    }

    private static void Unmeasured()
    {
        var graph = Sprite();
        var (particle, renderer) = Find(graph, false);
        var root = Open(graph);
        try { root.FitBoundsToPreview([particle.Id], renderer.Id); }
        catch (InvalidOperationException) { return; }
        throw new InvalidOperationException("Without a measured box nothing can be fitted.");
    }

    // The cards of the GPU Particle, and the Inspector of a Ribbon Renderer.
    private static void Views()
    {
        var graph = Ribbon();
        var root = Open(graph);
        var (particle, ribbon) = Find(graph, true);
        var sprite = Find(graph, false).Renderer;
        var workspace = new GpuWorkspaceView();
        workspace.Open(root, particle.Id);
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(root.Document.WorkspaceAtPath([particle.Id])));
        var inspector = new NodePropertiesView { DataContext = pane };
        var inside = root.Document.WorkspaceAtPath([particle.Id]);
        inside.SelectNode(inside.Nodes.Single(node => node.Id == ribbon.Id));
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,420") };
        layout.Children.Add(workspace);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        var window = new Window { Content = layout, Width = 1100, Height = 900 };
        RendererBoxNote Note(Visual view, Guid renderer) => view.GetVisualDescendants().OfType<RendererBoxNote>().Single(note => note.Place?.Renderer == renderer);
        static string Text(RendererBoxNote note) => note.Children.OfType<TextBlock>().Single().Text ?? "";
        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();
            Require(!Note(workspace, sprite.Id).IsVisible && !Note(workspace, ribbon.Id).IsVisible && !Note(inspector, ribbon.Id).IsVisible, "Nothing drawn: the cards stay as they were.");
            root.SetDrawnBoxes([Drawn(particle.Id, Key(sprite), [-1, -1, -1], [1, 1, 1]), Drawn(particle.Id, Key(ribbon), [-1, -1, -1], [1, 7, 1])]);
            Dispatcher.UIThread.RunJobs();
            Require(Note(workspace, sprite.Id).IsVisible && Text(Note(workspace, sprite.Id)).Length == 0, "Drawn inside: the button without a warning.");
            var above = LocalizationService.Shared.Get("Bounds.Side.Up", "2");
            Require(Text(Note(workspace, ribbon.Id)).Contains(above) && Text(Note(inspector, ribbon.Id)).Contains(above), "The card and the Inspector say how far, and where.");
            Note(inspector, ribbon.Id).Children.OfType<Button>().Single().RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(Text(Note(workspace, ribbon.Id)).Length == 0 && Text(Note(inspector, ribbon.Id)).Length == 0 && Resolve(root, true).Center![1] == 3, "The button makes the box fit.");
        }
        finally { window.Close(); }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
