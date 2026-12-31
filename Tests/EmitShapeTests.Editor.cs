using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

/// <summary>Emit from Shape in Spawn: a new shape in one click, its size, a copy, the picks and undo; the same at the GPU Spawn step.</summary>
internal static partial class EmitShapeTests
{
    private static GraphWorkspaceViewModel Open(GraphNodeSnapshot emitter, params GraphNodeSnapshot[] shapes)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var scene = Scene(shapes, emitter);
        workspace.InitializeFromSnapshot(scene);
        var particle = scene.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var spawn = particle.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        workspace.NavigateToNode([particle.Id, spawn.Id], emitter.Id, frameSelection: false);
        foreach (var shape in shapes) Measure(shape);
        return workspace;
    }

    // The points are counted in the background; until then the editor does not know which picks fit. The count always ends.
    private static void Measure(GraphNodeSnapshot shape)
    {
        while (!PointSetCardStats.TryGet(shape, out _)) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
    }

    // The two editors as the Inspector shows them; they are made anew after an undo, which makes the nodes anew.
    private static Window Inspector(GraphWorkspaceViewModel workspace, Guid node, double height = 420)
    {
        var parameters = new StackPanel { Spacing = 8, Margin = new Thickness(12), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Top };
        foreach (var definition in workspace.GetNode(node).Definition.Parameters)
            parameters.Children.Add(new ParameterEditorHost { DataContext = new NodeParameterEditorViewModel(workspace, workspace.GetNode(node), definition) });
        var window = new Window { Width = 460, Height = height, Content = parameters };
        window.Show();
        Pump(window);
        return window;
    }

    private static T Find<T>(Visual root, string id) where T : Control => root.GetVisualDescendants().OfType<T>().Single(item => AutomationProperties.GetAutomationId(item) == id);
    private static bool Has(Visual root, string id) => root.GetVisualDescendants().OfType<Control>().Any(item => AutomationProperties.GetAutomationId(item) == id);

    private static void Choose(Window window, string label)
    {
        var list = Find<ComboBox>(window, "EmitShape.Shape");
        list.SelectedIndex = list.Items.Cast<string>().ToList().FindIndex(item => item == label);
        Pump(window);
    }

    private static void Type(Window window, string id, string value)
    {
        var box = Find<TextBox>(window, id);
        box.Focus();
        box.Text = value;
        box.RaiseEvent(new Avalonia.Input.KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Avalonia.Input.Key.Enter, Source = box });
        Pump(window);
    }

    private static void VerifyEditor()
    {
        var emitter = FromShape("", "surface");
        var workspace = Open(emitter, Shape("Leaf", "Leaf", ShapeCards.Recipe("Leaf")));
        string Value(string id) => workspace.GetNode(emitter.Id).Parameters!.First(value => value.Id == id).Value.GetString()!;
        ProceduralRecipe Card(string name) => workspace.ShapeCardOf(name)!.Value.Recipe;
        var window = Inspector(workspace, emitter.Id);
        try
        {
            // One click: a shape in the Attribute Graph, with its name and its pick here. One undo takes both back.
            Choose(window, LocalizationService.Shared.Get("PointSet.EmitNew", LayerFlowView.ShapeText("Sphere")));
            Require(workspace.PointSetNames().SequenceEqual(["Leaf", "Sphere"]) && Value("pointSet") == "Sphere" && Value("pick") == "inside", "A new Sphere is made, named and used from its inside.");
            workspace.History.Undo();
            Require(workspace.PointSetNames().SequenceEqual(["Leaf"]) && Value("pointSet") == "", "One undo takes the shape and its use back.");
            workspace.History.Redo();
        }
        finally { window.Close(); }
        window = Inspector(workspace, emitter.Id);
        try
        {
            Type(window, "EmitShape.Radius", "2.5");
            Require(Card("Sphere").Size.SequenceEqual([5f, 5f, 5f]), "The size is changed in Spawn.");
            Require(!Has(window, "EmitShape.Copy"), "One reader needs no copy.");
        }
        finally { window.Close(); }

        // Two readers share the size; a copy is this one's own.
        var box = Shape("Box", "Room", ShapeCards.Recipe("Box"));

        emitter = FromShape("Room", "inside");
        workspace = Open(emitter, box);
        workspace.SetParameter(workspace.CreateNode(new("PointSetInfo")), "pointSet", System.Text.Json.JsonSerializer.SerializeToElement("Room"));
        window = Inspector(workspace, emitter.Id);
        try
        {
            Require(workspace.PointSetUses("Room") == 2, $"Room is used twice, not {workspace.PointSetUses("Room")} times.");
            Find<Button>(window, "EmitShape.Copy").RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(workspace.PointSetNames().SequenceEqual(["Room", "Room 2"]) && Value("pointSet") == "Room 2" && Value("pick") == "inside", "The copy has a free name, and only this emitter uses it.");
        }
        finally { window.Close(); }
        window = Inspector(workspace, emitter.Id);
        try
        {
            Type(window, "EmitShape.SizeY", "7");
            Require(Card("Room 2").Size[1] == 7 && Card("Room").Size[1] == 1, "The size of the copy is its own.");
        }
        finally { window.Close(); }

        // A pick that does not fit is grey and says why; the one in use stays marked.
        emitter = FromShape("Leaf", "surface");
        workspace = Open(emitter, Shape("Leaf", "Leaf", ShapeCards.Recipe("Leaf")));
        window = Inspector(workspace, emitter.Id);
        try
        {
            RadioButton Pick(string id) => Find<RadioButton>(window, "EmitShape.Pick." + id);
            var reason = LocalizationService.Shared.Get("PointSet.PickNo.Open", "Leaf");
            Require(!Pick("inside").IsEnabled && !Pick("edge").IsEnabled && Pick("surface").IsEnabled && Pick("points").IsEnabled && Pick("surface").IsChecked == true, "Inside and Edge of a leaf are grey.");
            Require(ToolTip.GetTip(Pick("inside")) as string == reason && window.GetVisualDescendants().OfType<TextBlock>().Any(line => line.Text?.EndsWith(reason, StringComparison.Ordinal) == true), "The reason stands beside the picks.");
            Pick("points").IsChecked = true;
            Pump(window);
            Require(Value("pick") == "points", "A pick is set with one press.");
        }
        finally { window.Close(); }
        // What an assistant compiles is the canvas, which does not show the Attribute Graph.
        workspace.NavigateToGraph(0);
        Require(SpawnableGroupPackage.Compile(workspace.CreateCompileSnapshot()).CpuPrograms.SequenceEqual(SpawnableGroupPackage.Compile(workspace.CreateSnapshot()).CpuPrograms),
            "The graph on the canvas compiles with the shapes of the document.");

        VerifyGpuEditor();
    }

    private static void VerifyGpuEditor()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var leaf = Shape("Leaf", "Leaf", ShapeCards.Recipe("Leaf"));
        workspace.InitializeFromSnapshot(Shapes(leaf));
        Measure(leaf);
        var particle = GpuParticleEditorService.Create(workspace).Id;
        GpuSpawnShapeSettings Current() => GpuParticleEditorService.ReadState(workspace.GetNode(particle)).Program.Flow.Single(step => step.Kind == FlowKind.Spawn).SpawnShape!;
        var (window, view) = GpuInspector(workspace, particle);
        try
        {
            var list = Find<ComboBox>(window, "EmitShape.Shape");
            Require(list.Items.Count == 5 && !Has(window, "EmitShape.Pick.surface"), "One point, the named shape and three new ones; one point has no pick.");
            Choose(window, LocalizationService.Shared.Get("PointSet.EmitNew", LayerFlowView.ShapeText("Disk")));
            Require(Current() is { PointSet: "Circle", Pick: "edge" } && workspace.PointSetNames().SequenceEqual(["Leaf", "Circle"]), "A new Circle at the Spawn step, from its edge.");
            Type(window, "EmitShape.Radius", "3");
            Require(workspace.ShapeCardOf("Circle")!.Value.Recipe.Size[0] == 6, "Its size is changed at the Spawn step.");
            workspace.History.Undo();
            workspace.History.Undo();
            Pump(window);
            Require(Current().PointSet is null && workspace.PointSetNames().SequenceEqual(["Leaf"]), "Undo takes it back.");
            Choose(window, "Leaf");
            Require(Current() is { PointSet: "Leaf", Pick: "surface" } && !Find<RadioButton>(window, "EmitShape.Pick.inside").IsEnabled, "A named shape at the Spawn step, with its grey picks.");
            Choose(window, LocalizationService.Shared.Get("Gpu.EmitterShape.Point"));
            Require(Current() is { PointSet: null, Kind: GpuSpawnShapeKind.Point }, "Back to one point.");
        }
        finally { view.CloseWorkspace(); window.Close(); }
    }

    private static (Window Window, GpuWorkspaceView View) GpuInspector(GraphWorkspaceViewModel workspace, Guid particle)
    {
        var view = new GpuWorkspaceView();
        view.Open(workspace, particle);
        view.InspectRenderFlow(view.Workspace!.State.Program.Flow.Single(step => step.Kind == FlowKind.Spawn).Id);
        var pane = new ContentControl { Content = view.FindControl<ScrollViewer>("GpuInspectorHost") };
        var layout = new Grid { ColumnDefinitions = new("*,420"), Children = { view, pane } };
        Grid.SetColumn(pane, 1);
        var window = new Window { Width = 1440, Height = 840, Content = layout };
        window.Show();
        Pump(window);
        return (window, view);
    }

    /// <summary>Emit from Shape in English and Japanese: a sphere from its inside, a leaf with its grey picks, and the GPU Spawn step.</summary>
    internal static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
        // Projects for the command line converter: a leaf from its inside (refused) and from its surface.
        foreach (var pick in new[] { "inside", "surface" })
        {
            using var file = File.Create(Path.Combine(directory, $"leaf-{pick}.lfxproj"));
            var saved = new LiberaFx.Services.Project.ProjectFileService().SaveAsync(file, Open(FromShape("Leaf", pick), Shape("Leaf", "Leaf", ShapeCards.Recipe("Leaf"))));
            while (!saved.IsCompleted) Dispatcher.UIThread.RunJobs();
            saved.GetAwaiter().GetResult();
        }
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                foreach (var (shape, name, pick) in new[] { ("Sphere", "Ball", "inside"), ("Leaf", "Leaf", "surface"), ("Leaf", "Leaf", "inside") })
                {
                    var emitter = FromShape(name, pick, follow: true);
                    var window = Inspector(Open(emitter, Shape(shape, name, ShapeCards.Recipe(shape))), emitter.Id, 380);
                    try { Save(window, Path.Combine(directory, $"emit-from-shape-{name.ToLowerInvariant()}-{pick}-{id}.png")); }
                    finally { window.Close(); }
                }
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var leaf = Shape("Leaf", "Leaf", ShapeCards.Recipe("Leaf"));
                graph.InitializeFromSnapshot(Shapes(leaf));
                Measure(leaf);
                var particle = GpuParticleEditorService.Create(graph).Id;
                var (gpu, view) = GpuInspector(graph, particle);
                try { Choose(gpu, "Leaf"); Save(gpu, Path.Combine(directory, $"emit-from-shape-gpu-{id}.png")); }
                finally { view.CloseWorkspace(); gpu.Close(); }
                // The wires of the Attribute Graph have the form of the mark: solid, surface, lines, points.
                var sources = new[] { ShapeCards.Create("Sphere", ""), ShapeCards.Create("Leaf", ""), Node(PointSetTable.ProceduralSplineKind), Node(PointSetTable.ParticlesKind) };
                var outputs = new[] { "Ball", "Leaf", "Rail", "Sparks" }.Select(name => Node(PointSetTable.OutputKind, ("name", "string", name))).ToArray();
                var marks = Shapes([.. sources.Select((node, index) => node with { X = index * 240 }), .. outputs.Select((node, index) => node with { X = index * 240, Y = 400 })]);
                marks = marks with { Nodes = [.. marks.Nodes.Select(layer => layer.ChildGraph is { Nodes.Count: > 0 } inside ? layer with
                {
                    ChildGraph = inside with { Connections = [.. sources.Zip(outputs).Select(pair => new GraphConnectionSnapshot(pair.First.Id, pair.Second.Id, "model",
                        GraphNodeDefinition.Find(pair.First.Kind)!.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null))] }
                } : layer)] };
                foreach (var source in sources.Take(3)) Measure(source);
                var attribute = new GraphWorkspaceViewModel(new UndoRedoManager());
                attribute.InitializeFromSnapshot(marks);
                attribute.EnterLayer(GraphLayer.Attribute);
                var flow = new Window { Width = 1100, Height = 620, Content = new LayerFlowView { DataContext = attribute } };
                flow.Show();
                try { Pump(flow); Save(flow, Path.Combine(directory, $"shape-wires-{id}.png")); }
                finally { flow.Close(); }
                // The node in the graph of Spawn.
                var spawn = FromShape("Ball", "inside", follow: true);
                var scene = Open(spawn, Shape("Sphere", "Ball", ShapeCards.Recipe("Sphere")));
                var canvas = new Window { Width = 420, Height = 420, Content = new GraphNodeView { DataContext = scene.GetNode(spawn.Id), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Top } };
                canvas.Show();
                try { Pump(canvas); Save(canvas, Path.Combine(directory, $"emit-from-shape-node-{id}.png")); }
                finally { canvas.Close(); }
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes); }
    }

    private static void Save(Window window, string path)
    {
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Width, (int)window.Height));
        bitmap.Render(window);
        bitmap.Save(path, PngBitmapEncoderOptions.Default);
    }

    private static void Pump(Window window)
    {
        for (var i = 0; i < 4; i++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
