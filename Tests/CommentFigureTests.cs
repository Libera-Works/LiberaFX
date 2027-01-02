using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Figures;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using ModelContextProtocol;

/// <summary>#362: figures in comments, as data that LIBERA FX draws.</summary>
internal static class CommentFigureTests
{
    private const string Two = """[{"title":"Fade","x":[-1,1],"items":[{"plot":"x * x","label":"alpha"},{"line":[[-1,0],[1,1]],"color":"red"},{"arrow":[[0,0],[0.5,0.5]],"color":"green"},{"text":"half","at":[0.5,0.5],"color":"grey"}]},{"axes":false,"equal":true,"items":[{"points":[[0,0],[2,1]]}]}]""";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Until(Func<bool> done, string what)
    {
        var end = DateTime.UtcNow.AddSeconds(30);
        while (!done() && DateTime.UtcNow < end) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        Require(done(), what);
    }

    private static T Wait<T>(Task<T> task)
    {
        Until(() => task.IsCompleted, "A task did not end.");
        return task.GetAwaiter().GetResult();
    }

    public static void Run(string? output)
    {
        Data();
        Plots();
        Cards(output);
        Frame(output);
        Tool(output);
        Console.WriteLine("Comment figures passed: the data and its mistakes, plots by Core, the button, undo, saving, and the tool.");
    }

    private static void Data()
    {
        var figures = CommentFigure.Parse(Two);
        Require(figures is [{ Title: "Fade", X: (-1, 1), Y: null, Axes: true, Equal: false, Items.Count: 4 }, { Axes: false, Equal: true, X: null }], "The figures were not read.");
        Require(figures[0].Items[0] is { Shape: FigureShape.Plot, Text: "x * x", Label: "alpha", Color: "accent" } && figures[0].Items[3] is { Shape: FigureShape.Text, Text: "half" } text && text.Places[0] == (.5, .5), "The items were not read.");
        Require(CommentFigure.Write(figures) == Two, "Writing and reading change a figure: " + CommentFigure.Write(figures));
        Require(CommentFigure.Parse("").Count == 0 && CommentFigure.Write([]) == "", "An empty text has no figure.");
        foreach (var (wrong, says) in new[]
        {
            ("{", "JSON"), ("3", "object"), ("{}", "items"), ("""{"items":[]}""", "items"), ("""{"items":[{"plot":"x"}]}""", "\"x\""), ("""{"x":[1,0],"items":[{"plot":"x"}]}""", "range"),
            ("""{"items":[{"line":[[0,0]]}]}""", "2 to 512"), ("""{"items":[{"arrow":[[0,0],[1,1],[2,2]]}]}""", "two places"), ("""{"items":[{"points":[[0]]}]}""", "two numbers"), ("""{"items":[{"text":"a"}]}""", "two numbers"),
            ("""{"items":[{"line":[[0,0],[1,1]],"points":[[0,0]]}]}""", "one of"), ("""{"items":[{"points":[[0,0]],"color":"pink"}]}""", "pink"), ("""{"items":[{"points":[[0,0]],"size":3}]}""", "size"),
            ("""{"item":[]}""", "item"), ("[" + string.Join(",", Enumerable.Repeat("""{"items":[{"points":[[0,0]]}]}""", 5)) + "]", "at most 4")
        })
        {
            var said = "";
            try { CommentFigure.Parse(wrong); }
            catch (InvalidDataException error) { said = error.Message; }
            Require(said.Contains(says, StringComparison.Ordinal), $"{wrong} says '{said}', and not '{says}'.");
        }
    }

    private static void Plots()
    {
        foreach (var (formula, value) in new (string, Func<double, double>)[] { ("x * x", x => x * x), ("sin(x) + 1", x => Math.Sin(x) + 1), ("x", x => x), ("2", _ => 2), ("clamp(x, 0, 1)", x => Math.Clamp(x, 0, 1)) })
        {
            var places = Wait(FigurePlot.SampleAsync(formula, -2, 3)) ?? throw new InvalidOperationException($"{formula} has no plot.");
            Require(places.Count == FigurePlot.Count && places[0].X == -2 && Math.Abs(places[^1].X - 3) < 1e-9, $"{formula} does not go from -2 to 3.");
            Require(places.All(place => Math.Abs(place.Y - value(place.X)) < 1e-4), $"{formula} gives other values: {string.Join(", ", places.Take(3))}");
        }
        foreach (var wrong in new[] { "x *", "y * 2", "vector2(x, 1)", "nothing(x)" })
        {
            var refused = false;
            try { FigurePlot.Check(wrong); }
            catch (InvalidDataException error) { refused = error.Message.Contains(wrong, StringComparison.Ordinal); }
            Require(refused && Wait(FigurePlot.SampleAsync(wrong, 0, 1)) is null, $"'{wrong}' is taken as a plot.");
        }
    }

    private static string FigureOf(GraphNodeViewModel node) => node.Parameters?.FirstOrDefault(item => item.Id == CommentFigure.ParameterId)?.Value.GetString() ?? "";

    private static GraphNodeSnapshot Node(string kind, double x, double y, string name, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), definition.Kind, name, x, y, definition.PortType, definition.PortCategory, Parameters: values);
    }

    private static void Cards(string? output)
    {
        NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        var comment = Node("Comment", 0, 0, "Comment", Number("width", 900), Number("height", 700));
        var keys = JsonSerializer.SerializeToElement(new object[] { new { time = 0, value = 0, interpolation = "linear" }, new { time = 1, value = 2, interpolation = "linear" } });
        var curve = Node("ImageCurve", 40, 80, "Rise", new NodeParameterSnapshot("curve", CurveParameter.Type, keys));
        var outside = Node("ImageCurve", 2000, 80, "Outside", new NodeParameterSnapshot("curve", CurveParameter.Type, keys));
        var spline = Node("PointSetProceduralSpline", 40, 300, "Path");
        Require(FrameFigures.Inside(new([comment, outside, spline, curve], []), comment.Id, 900, 700).Select(node => node.Name).SequenceEqual(["Rise", "Path"]), "The cards in the frame are others.");
        var course = Node("FloatFCurve", 40, 500, "Glow") with { Curve = new([new(Guid.NewGuid(), 1, 3, 0, 0, CurveInterpolation.Linear), new(Guid.NewGuid(), 3, 5, 0, 0, CurveInterpolation.Linear)]) };
        Require(Wait(FrameFigures.OfAsync([course])) is [{ Axes: true, Items: [{ Label: "Glow" } glow] }] && glow.Places[0] == (1, 3) && glow.Places[^1] == (3, 5) && Math.Abs(glow.Places[32].Y - 4) < 1e-3, "An F-Curve is not drawn over its seconds.");
        var made = Wait(FrameFigures.OfAsync([curve, spline]));
        Require(made is [{ X: null, Items: [{ Shape: FigureShape.Line, Label: "Rise" } rise] }, { Title: "Path", Axes: false, Equal: true }] && rise.Places.Count == 65 && Math.Abs(rise.Places[32].Y - 1) < 1e-3, "The figures of a curve and a path: " + CommentFigure.Write(made));
        Require(made[1].Items.All(item => item.Shape == FigureShape.Line) && CommentFigure.Parse(CommentFigure.Write(made)).Count == 2, "A path is a line, and what the button makes can be read.");

        var sweep = Node("GeometrySweep", 0, 0, "Horn", new NodeParameterSnapshot("radiusCurve", CurveParameter.Type, keys));
        Require(Wait(FrameFigures.OfAsync([sweep])) is [{ Items: [{ Label: "Horn: Radius along the path" }] }], "A card with two curves draws the one that the author set, by its name.");

        GraphNodeSnapshot Long(int index) => Node("ImageCurve", index, 0, new string('W', 150) + index, new NodeParameterSnapshot("curve", CurveParameter.Type, JsonSerializer.SerializeToElement(new object[] { new { time = 0, value = -123.4567 }, new { time = 1, value = 987.6543 } })));
        var ring = ProceduralGraph.WithRecipe(Node("ProceduralModel", 0, 0, "Ring"), new() { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Torus") });
        var many = Wait(FrameFigures.OfAsync([.. Enumerable.Range(0, 12).Select(Long), ring, ring, ring, ring]));
        Require(many.Count == 4 && NodeParameter.IsValidValue(CommentFigure.Type, CommentFigure.ToValue(many)) && many[0].Items.All(item => item.Places.Count > 8 && Math.Abs(item.Places[0].Y + 123.4567) < 1e-3 && Math.Abs(item.Places[^1].Y - 987.6543) < 1e-3), "Figures of many cards fit into the comment, and each line keeps its ends: " + string.Join(", ", many[0].Items.Select(item => item.Places.Count)));

        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(GraphNodeKind.Comment);
        graph.SetParameter(node, "width", JsonSerializer.SerializeToElement(1100));
        graph.SetParameter(node, "height", JsonSerializer.SerializeToElement(460));
        node.CommentText = "How the size and the alpha go on, and where the sparks fly.";
        var view = new GraphNodeView { DataContext = node };
        var window = new Window { Width = 1140, Height = 500, Content = view };
        window.Show();
        try
        {
            Dispatcher.UIThread.RunJobs();
            var status = view.Part<TextBlock>("ImageStatus")!;
            Require(view.Part<CommentFigureView>("Figures") is null, "A comment without a figure has a control for one.");
            view.Part<IconButton>("MakeFigureButton")!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Until(() => status.Text == LocalizationService.Shared.Get("Comments.NothingToDraw"), "A frame without curves does not say so.");
            Require(FigureOf(node) == "", "A frame without curves gets a figure.");
            graph.SetParameter(node, CommentFigure.ParameterId, JsonSerializer.SerializeToElement(Two));
            var figures = view.Part<CommentFigureView>("Figures")!;
            Until(() => figures.Plots.Count == 1, "The plot does not come.");
            window.UpdateLayout();
            Require(figures.IsVisible && figures.Bounds.Width > 200 && figures.Bounds.Height > figures.Bounds.Width, $"Two figures stand one below the other: {figures.Bounds}.");
            var body = view.Part<Grid>("CommentBody")!;
            Require(figures.TranslatePoint(new(0, figures.Bounds.Height), body)!.Value.Y <= body.Bounds.Height, "The figures leave the comment at its bottom.");
            Require(figures.TranslatePoint(default, body)!.Value.Y < 8, "An empty line stands above the figures.");
            foreach (var scheme in output is null ? [] : new[] { ThemeSettingsService.SmokyQuartz, ThemeSettingsService.Moonstone })
            {
                var theme = new ThemeSettingsService();
                var before = theme.Current;
                theme.Apply(before with { ColorScheme = scheme });
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                Directory.CreateDirectory(output!);
                using (var bitmap = new RenderTargetBitmap(new PixelSize(1140, 500)))
                {
                    bitmap.Render(window);
                    bitmap.Save(Path.Combine(output!, $"comment-figure-{scheme}.png"), PngBitmapEncoderOptions.Default);
                }
                theme.Apply(before);
            }
            void Again() => view.DataContext = node = graph.GetNode(node.Id); // Undo makes the nodes again
            Require(graph.History.Undo(), "Nothing to undo.");
            Again();
            Require(FigureOf(node) == "" && !figures.IsVisible, $"One Undo does not take the figure away: '{FigureOf(node)}', shown: {figures.IsVisible}.");
            Require(graph.History.Redo(), "Nothing to redo.");
            Again();
            Require(FigureOf(node) == Two && figures.IsVisible, $"Redo does not bring the figure: '{FigureOf(node)}', shown: {figures.IsVisible}.");
            graph.SetParameter(node, CommentFigure.ParameterId, JsonSerializer.SerializeToElement("""{"items":3}"""));
            Require(!figures.IsVisible && status.Text!.Contains("items", StringComparison.Ordinal), "Data that is no figure does not say why.");
            graph.SetParameter(node, CommentFigure.ParameterId, JsonSerializer.SerializeToElement(Two));
            Require(figures.IsVisible && string.IsNullOrEmpty(status.Text), "The sentence stays when the data is right again.");
            using var project = new MemoryStream();
            new ProjectFileService().SaveAsync(project, graph).GetAwaiter().GetResult();
            project.Position = 0;
            Require(ProjectDocumentReader.LoadAsync(project).GetAwaiter().GetResult().Graph.Nodes.Single(item => item.Kind == GraphNodeKind.Comment).Parameters!
                .Single(item => item.Id == CommentFigure.ParameterId).Value.GetString() == Two, "The figure is not saved.");
        }
        finally { window.Close(); }
    }

    // The whole way of the button: a comment around a curve and a shape in an open graph.
    private static void Frame(string? output)
    {
        NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var comment = Node("Comment", 0, 0, "Comment", Value("width", "float", 1240), Value("height", "float", 640), Value("text", "string", "The size grows along the curve, and the sparks start on the ring."));
        var curve = Node("FloatFCurve", 30, 150, "Size") with { Curve = new([new(Guid.NewGuid(), 0, 0, 0, 3, CurveInterpolation.Cubic), new(Guid.NewGuid(), .6, 1, 0, 0, CurveInterpolation.Cubic), new(Guid.NewGuid(), 2, .2, 0, 0, CurveInterpolation.Cubic)]) };
        var model = ProceduralGraph.WithRecipe(Node("ProceduralModel", 420, 150, "Ring"), new() { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Torus") });
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new([comment, curve, model], []));
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1300, Height = 760, Content = view };
        window.Show();
        try
        {
            GraphNodeView? Card() => view.GetVisualDescendants().OfType<GraphNodeView>().FirstOrDefault(card => card.DataContext is GraphNodeViewModel { IsComment: true });
            Until(() => Card()?.Part<IconButton>("MakeFigureButton") is not null, "The comment is not in the graph.");
            view.FrameAll();
            Card()!.Part<IconButton>("MakeFigureButton")!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Until(() => FigureOf(graph.GetNode(comment.Id)).Length > 0, "The button makes no figure.");
            Require(CommentFigure.Parse(FigureOf(graph.GetNode(comment.Id))) is [{ Axes: true }, { Title: "Ring" }], "The button makes other figures: " + FigureOf(graph.GetNode(comment.Id)));
            Until(() => Card()!.Part<CommentFigureView>("Figures") is { IsVisible: true, Bounds.Height: > 100 }, "The figures are not shown.");
            Save(window, output, "figure-from-cards");
            Require(graph.History.Undo() && FigureOf(graph.GetNode(comment.Id)) == "", "One Undo does not take the figures away.");
        }
        finally { window.Close(); }
    }

    private static void Save(Window window, string? output, string name)
    {
        if (output is null) return;
        Directory.CreateDirectory(output);
        var end = DateTime.UtcNow.AddMilliseconds(300);
        while (DateTime.UtcNow < end) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        window.UpdateLayout();
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Width, (int)window.Height));
        bitmap.Render(window);
        bitmap.Save(Path.Combine(output, name + ".png"), PngBitmapEncoderOptions.Default);
    }

    private static void Tool(string? output)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var (comment, other) = (graph.CreateNode(GraphNodeKind.Comment), graph.CreateNode(new("FloatFCurve")));
        var graphs = new ActiveGraphProvider(graph);
        string Refused(string id, string figure)
        {
            try { Wait(CommentFigureMcpTools.Set(graphs, id, figure)); return ""; }
            catch (McpException error) { return error.Message; }
        }
        Require(Wait(CommentFigureMcpTools.Set(graphs, comment.Id.ToString(), Two)).Contains("\"items\":5", StringComparison.Ordinal) && FigureOf(comment) == Two, "The tool does not set the figure.");
        Require(Refused(comment.Id.ToString(), """{"x":[0,1],"items":[{"plot":"x *"}]}""").Contains("x *", StringComparison.Ordinal) && FigureOf(comment) == Two, "A wrong formula changes the figure, or nothing is said.");
        var long512 = "{\"items\":[" + string.Join(",", Enumerable.Repeat("{\"points\":[" + string.Join(",", Enumerable.Repeat("[0.1234,0.5678]", 512)) + "]}", 3)) + "]}";
        Require(Refused(comment.Id.ToString(), long512).Contains("too long", StringComparison.Ordinal) && FigureOf(comment) == Two, "Figures that do not fit are not refused with a reason.");
        Require(Refused(other.Id.ToString(), Two).Contains("no comment", StringComparison.Ordinal) && Refused("x", Two).Length > 0, "Another node takes a figure.");
        if (output is not null)
        {
            Wait(CommentFigureMcpTools.Set(graphs, comment.Id.ToString(), """{"title":"Bounce","x":[0,3],"y":[-0.2,1.2],"items":[{"plot":"abs(cos(x * 3.1416)) * exp(0 - x)","label":"height"},{"plot":"exp(0 - x)","color":"grey","label":"energy"},{"arrow":[[1.9,0.8],[1.05,0.42]],"color":"red"},{"text":"second hit","at":[2.2,0.88],"color":"red"}]}"""));
            graph.SetParameter(comment, "width", JsonSerializer.SerializeToElement(1100));
            graph.SetParameter(comment, "height", JsonSerializer.SerializeToElement(320));
            comment.CommentText = "Each hit takes away some of the energy.";
            var view = new GraphNodeView { DataContext = comment };
            var window = new Window { Width = 1120, Height = 340, Content = view };
            window.Show();
            Until(() => view.Part<CommentFigureView>("Figures") is { Plots.Count: 2 }, "The plots of the tool do not come.");
            Save(window, output, "figure-from-tool");
            window.Close();
        }
        Wait(CommentFigureMcpTools.Set(graphs, comment.Id.ToString(), ""));
        Require(FigureOf(comment) == "", "An empty text does not remove the figure.");
    }
}
