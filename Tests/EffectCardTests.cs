using System.Text.Json;
using Avalonia;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>#138, #628: the Effect Graph card of the overview page: a drawing of the whole graph, a comment, three numbers.</summary>
internal static class EffectCardTests
{
    public static void Run()
    {
        var pictures = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_CARD_PICTURES");
        Drawing(pictures);
        Large(pictures);
        Comment();
        Console.WriteLine("The Effect Graph card: its drawing, a graph of 300 nodes, its comment and the package passed.");
    }

    private static void Drawing(string? pictures)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.ShowRootOverview();
        using var shown = new Shown(graph);
        Require(shown.Drawing.IsEmpty && shown.View.FindControl<TextBlock>("EffectEmpty")!.IsVisible, "A new effect says that nothing is there.");
        if (pictures is not null) shown.Save(pictures, "empty");

        graph.EnterLayer(GraphLayer.Effect);
        var glow = graph.CreateNode(GraphNodeKind.Float, 0, 0);
        var sparks = graph.CreateNode(new("CpuParticle"), 420, 0);
        graph.CreateNode(new("CpuParticle"), 420, 420);
        graph.CreateNode(new("GpuParticle"), 420, 840);
        var add = graph.CreateNode(GraphNodeKind.Add, 0, 420);
        graph.CreateNode(new("DirectDraw"), 1100, 420);
        Require(graph.TryConnectNodes(glow, add, out var error, "a"), "The wire: " + error);
        graph.ShowRootOverview();
        shown.Pump();
        Require(shown.Drawing is { IsEmpty: false, CardCount: 6, WireCount: 1 } && !shown.View.FindControl<TextBlock>("EffectEmpty")!.IsVisible, "The drawing has every card and wire.");
        shown.AllInside();
        // An edit while the page is open (an agent, Undo) draws again; without one it is not made again.
        var builds = shown.Drawing.Builds;
        shown.Pump();
        Require(shown.Drawing.Builds == builds, "Nothing changed, nothing is made again.");
        graph.MoveNode(graph.GetNode(sparks.Id), 420, -600);
        shown.Pump();
        Require(shown.Drawing.Builds > builds, "A change draws again.");
        shown.AllInside();
        Require(graph.History.Undo(), "Undo.");
        shown.Pump();

        graph.SetEffectComment("着弾の火花と、残る煙");
        shown.Pump();
        Require(shown.View.FindControl<TextBox>("EffectComment")!.Text == "着弾の火花と、残る煙" && shown.Drawing.CardCount == 6, "The comment is in its line, and no card of the drawing.");
        if (pictures is not null) shown.Save(pictures, "three-particles");
        var (box, line) = (shown.View.FindControl<TextBox>("EffectComment")!, shown.View.FindControl<TextBlock>("EffectCommentLine")!);
        Require(line.IsVisible && line.Text == box.Text && box.Opacity == 0, "The line is shown with an end that can be shortened.");
        box.Focus();
        shown.Pump();
        Require(!line.IsVisible && box.Opacity == 1, "The box is shown while one writes.");
        box.Text = "雨";
        box.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Enter });
        shown.Pump();
        Require(graph.EffectComment == "雨" && line.IsVisible && line.Text == "雨", "Enter keeps what was written.");
        box.Focus();
        box.Text = "雪";
        box.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Escape });
        shown.Pump();
        Require(graph.EffectComment == "雨" && box.Text == "雨", "Escape leaves it as it was.");
        new ButtonAutomationPeer(shown.View.FindControl<Button>("EffectPicture")!).GetProvider<IInvokeProvider>()!.Invoke();
        Dispatcher.UIThread.RunJobs();
        Require(!graph.IsRootOverview && graph.Nodes.Any(node => node.Id == sparks.Id), "A press on the drawing opens the graph.");
    }

    private static void Large(string? pictures)
    {
        var floats = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        var nodes = Enumerable.Range(0, 300).Select(index => new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.Float, "Float", index % 20 * 340, index / 20 * 260, floats.PortType, floats.PortCategory)).ToArray();
        var drawing = new GraphMiniature { Graph = new GraphSnapshot(nodes, []) };
        var places = drawing.Places(new Size(254, 118));
        Require(places.Length == 300 && places.All(place => new Rect(0, 0, 254, 118).Contains(place) && place.Width >= 2 && place.Height >= 2), "300 cards are all in sight.");

        // The largest graph of the samples, as it is opened.
        var snapshot = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal)
            .Select(file => Path.GetFileNameWithoutExtension(file) is "Fireworks" or "SolarSystem" or "ReferenceExplosion" ? Open(file) : null).OfType<GraphSnapshot>()
            .MaxBy(item => item.Nodes.Count)!;
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(snapshot);
        graph.ShowRootOverview();
        using var shown = new Shown(graph);
        Console.WriteLine($"  the large sample: {shown.Drawing.CardCount} cards, {shown.Drawing.WireCount} wires; \"{graph.EffectComment}\"");
        Require(shown.Drawing.CardCount > 5 && graph.EffectComment.StartsWith("SolarSystem", StringComparison.Ordinal), "The guide is the comment, not a frame around some cards.");
        shown.AllInside();
        if (pictures is not null) shown.Save(pictures, "large-sample");
    }

    private static void Comment()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(Open(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj")));
        graph.ShowRootOverview();
        var package = Bytes(graph);
        var guide = graph.EffectComment;
        Require(guide.StartsWith("CpuFountain", StringComparison.Ordinal), "The line is the first one of the sample's guide: " + guide);
        var card = graph.CreateSnapshot().Nodes.Single(node => node.Kind == GraphNodeKind.Comment);
        string Text() => graph.CreateSnapshot().Nodes.Single(node => node.Id == card.Id).Parameters!.Single(value => value.Id == "text").Value.GetString()!;
        var rest = Text().Split('\n').Skip(1).ToArray();
        graph.SetEffectComment("  A fountain\nof light ");
        Require(graph.EffectComment == "A fountain of light" && Text().Split('\n').Skip(1).SequenceEqual(rest), "Only the first line of the guide changes.");
        Require(Bytes(graph).AsSpan().SequenceEqual(package), "A comment does not change one byte of the package.");
        Require(graph.IsRootOverview && graph.History.Undo() && graph.EffectComment == guide, "It is one step of the history.");

        // Without a comment card one is made, above the graph; an empty line takes it away again.
        var made = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = made.CreateNode(new("CpuParticle"), 100, 100);
        made.ShowRootOverview();
        Require(made.EffectComment == "" && made.CanEditEffectComment, "No comment yet.");
        made.SetEffectComment("Rain");
        var comment = made.CreateSnapshot().Nodes.Single(item => item.Kind == GraphNodeKind.Comment);
        Require(made.IsRootOverview && made.EffectComment == "Rain" && comment.X == 100 && comment.Y < made.GetNode(node.Id).Y, "The comment card stands above the graph.");
        Require(made.History.Undo() && made.EffectComment == "" && made.History.Redo() && made.EffectComment == "Rain", "One step back, one step again.");
        // The mark of a heading stays.
        made.SetParameter(made.GetNode(comment.Id), "format", JsonSerializer.SerializeToElement((int)CommentFormat.Markdown));
        made.GetNode(comment.Id).CommentText = "\n## **Heavy** rain\nmore";
        Require(made.EffectComment == "Heavy rain", "The line has no marks: " + made.EffectComment);
        made.SetEffectComment("Light rain");
        Require(made.GetNode(comment.Id).CommentText == "\n## Light rain\nmore", "The heading stays one: " + made.GetNode(comment.Id).CommentText);
        made.GetNode(comment.Id).CommentText = "Rain";
        made.SetEffectComment("");
        Require(made.CreateSnapshot().Nodes.All(item => item.Kind != GraphNodeKind.Comment), "An empty comment is no card.");

        static byte[] Bytes(GraphWorkspaceViewModel graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph.CreateCompileSnapshot()));
    }

    private static GraphSnapshot Open(string file) => Task.Run(async () =>
    {
        using var stream = File.OpenRead(file);
        return (await ProjectDocumentReader.LoadAsync(stream)).Graph;
    }).GetAwaiter().GetResult();

    private sealed class Shown : IDisposable
    {
        public readonly EffectOverviewView View;
        private readonly Window _window;
        public GraphMiniature Drawing => View.FindControl<GraphMiniature>("EffectMiniature")!;

        public Shown(GraphWorkspaceViewModel graph)
        {
            View = new EffectOverviewView { DataContext = graph };
            _window = new Window { Width = 1120, Height = 900, Content = View };
            _window.Show();
            Pump();
        }

        public void Pump()
        {
            for (var pass = 0; pass < 3; pass++)
            {
                Dispatcher.UIThread.RunJobs();
                _window.UpdateLayout();
            }
        }

        public void AllInside() => Require(Math.Abs(Drawing.Bounds.Width - 254) < 1 && Math.Abs(Drawing.Bounds.Height - 118) < 1 && Drawing.Places(Drawing.Bounds.Size).All(new Rect(Drawing.Bounds.Size).Contains),
            $"The whole graph is in the drawing of {Drawing.Bounds.Size}.");

        public void Save(string folder, string name)
        {
            Directory.CreateDirectory(folder);
            var text = LocalizationService.Shared;
            var themes = new ThemeSettingsService();
            var (language, nodes, theme) = (text.SelectedLanguage, text.SelectedNodeLanguage, themes.Current);
            try
            {
                foreach (var (scheme, look) in new[] { (ThemeSettingsService.Moonstone, "moonstone"), (ThemeSettingsService.SmokyQuartz, "smokyquartz") })
                    foreach (var id in new[] { "en", "ja" })
                    {
                        themes.Apply(theme with { ColorScheme = scheme });
                        text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                        Pump();
                        using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(new PixelSize((int)_window.Width, (int)_window.Height));
                        bitmap.Render(_window);
                        bitmap.Save(Path.Combine(folder, $"{name}-{look}-{id}.png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
                    }
            }
            finally
            {
                themes.Apply(theme);
                (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes);
                Pump();
            }
        }

        public void Dispose() => _window.Close();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
