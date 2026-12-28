using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>#363: what a card refers to, and the one worker that draws the pictures of it.</summary>
internal static partial class ReferencePictureTests
{
    public static void Run(string? output)
    {
        Samples();
        Wires();
        Names();
        Outputs(output);
        Lines();
        Letters();
        Edges();
        Choice();
        Logos();
        Work();
        Setting();
        Cards(output);
        Kernels(output);
        Fields(output);
        WhilePlaying(output);
        if (output is not null) Sheet(output);
        Console.WriteLine("Reference pictures passed: wires, reroutes and names, one drawing for each source, only after an edit, folding.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.FirstOrDefault(item => item.Kind.Value == kind || item.TypeName == kind && item.Namespace == "LiberaFx") ?? throw new InvalidOperationException("No node " + kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
    }

    // Every bundled sample is complete, so nothing may be missing there, and every kind of answer that they can give must come.
    private static IEnumerable<(string Sample, GraphNodeSnapshot Card, ReferencedResource Resource)> AllOfSamples()
    {
        foreach (var name in ParticleSamples.Names)
        {
            var found = new List<(string, GraphNodeSnapshot, ReferencedResource)>();
            void Visit(GraphSnapshot document, GraphSnapshot level)
            {
                var resources = ReferencedResources.Of(document, level);
                foreach (var node in level.Nodes)
                {
                    foreach (var resource in resources.GetValueOrDefault(node.Id) ?? []) found.Add((name, node, resource));
                    // A placed effect has names of its own.
                    if (node.ChildGraph is { } child) Visit(EffectNodeSchema.IsEffect(node) ? child : document, child);
                }
            }
            var root = ParticleSamples.Create(name);
            Visit(root, root);
            foreach (var item in found) yield return item;
        }
    }

    private static void Samples()
    {
        var all = AllOfSamples().ToArray();
        var wrong = all.Where(item => item.Resource.Kind is ReferencedKind.NotFound or ReferencedKind.Unfinished)
            .Select(item => $"{item.Sample}/{item.Card.Name}: {item.Resource.Name} {item.Resource.Kind}").ToArray();
        Require(wrong.Length == 0, "The samples are complete: " + string.Join("; ", wrong));
        foreach (var kind in new[] { ReferencedKind.Points, ReferencedKind.Procedural, ReferencedKind.WhilePlaying })
            Require(all.Any(item => item.Resource.Kind == kind), $"No sample has a card with {kind}.");
        Console.WriteLine("Samples: " + string.Join(", ", all.GroupBy(item => item.Resource.Kind).Select(group => $"{group.Count()} {group.Key}")) + ".");
    }

    private static void Wires()
    {
        var (texture, reroute, material, draw, engine) = (Node("ProceduralTexture"), Node("Reroute"), Node("ProceduralMaterial"), Node("DirectDraw"), Node("EngineModel"));
        GraphSnapshot graph = new([texture, reroute, material, draw, engine],
            [new(texture.Id, reroute.Id, "in", "value"), new(reroute.Id, material.Id, "texture1", "out"), new(material.Id, draw.Id, "cpu:material", "value"), new(engine.Id, draw.Id, "cpu:model", "value")]);
        var found = ReferencedResources.Of(graph, graph);
        Require(found[texture.Id] is [{ Kind: ReferencedKind.Procedural } own] && ReferenceEquals(own.Source, texture), "The card that makes a result shows it.");
        Require(found[material.Id] is [{ Textures: { } slots }] && slots.Count(slot => slot is not null) == 1 && slots[1]?.Id == texture.Id, "A material is drawn with the texture that comes through a reroute.");
        Require(found[draw.Id] is [{ Kind: ReferencedKind.Procedural, Source: { } used }, { Kind: ReferencedKind.Engine }] && used.Id == material.Id,
            "A card shows every result that is wired to it, and the engine's assets by name.");
        Require(!found.ContainsKey(reroute.Id), "A reroute shows nothing.");
        var moved = graph with { Nodes = [.. graph.Nodes.Select(node => node with { X = node.X + 50 })] };
        Require(found[material.Id][0].IsDrawnFromSame(ReferencedResources.Of(moved, moved)[material.Id][0]), "Moving cards is no reason to draw.");
    }

    private static void Names()
    {
        var (sphere, output, live, liveOutput, open) = (Node("ProceduralModel", Text(ShapeCards.NameParameter, "Ball")), Node(PointSetTable.OutputKind, Text("name", "Sparks")),
            Node(PointSetTable.ParticlesKind), Node(PointSetTable.OutputKind, Text("name", "Live")), Node(PointSetTable.OutputKind, Text("name", "Open")));
        var spline = Node(PointSetTable.ProceduralSplineKind);
        var root = GraphLayers.Ensure(new([], []), GraphLayer.Attribute, out var layer);
        root = root with
        {
            Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([sphere, output, live, liveOutput, open, spline],
                [new(spline.Id, output.Id, "model", "points"), new(live.Id, liveOutput.Id, "model", "points")]) } : node)]
        };
        ReferencedKind Kind(string name) => ReferencedResources.PointSet(root, name).Kind;
        Require(Kind("Ball") == ReferencedKind.Points && Kind(" Sparks ") == ReferencedKind.Points, "A shape card and an output are found by name.");
        Require((Kind("Live"), Kind("Open"), Kind("Nobody")) == (ReferencedKind.WhilePlaying, ReferencedKind.Unfinished, ReferencedKind.NotFound),
            "Live points, an output without a source and a wrong name each say what they are.");
        // A field that another value switches off names nothing.
        var line = Node("GeometrySweep", Text("path", "line"), Text("pointSet", "Ball"));
        var along = line with { Parameters = [Text("path", "pointSet"), Text("pointSet", "Ball")] };
        Require(ReferencedResources.PointSetNames(line).Count == 0 && ReferencedResources.PointSetNames(along) is ["Ball"], "A Sweep along a line reads no Point Set.");
        Require(ReferencedResources.PointSetNames(Node("PointSetSample", Text("pointSet", ""))).Count == 0, "An empty name is no reference.");
        Require(ReferencedResources.PointSetNames(Node("PointSetSample", Text("pointSet", "Ball"), Text("fitTo", "Sparks"))) is ["Ball"], "Fit To counts only while the index is fitted.");
        var sample = Node("PointSetSample", Text("pointSet", "Ball"), Text("fitTo", "Sparks"), Text("indexMode", "fit"));
        Require(ReferencedResources.Of(root, new([sample], []))[sample.Id].Select(item => item.Name).SequenceEqual(["Ball", "Sparks"]), "Both Point Sets of a Sample are shown.");
    }

    // #473: a Point Set Output says why it has no picture, where an empty black box was.
    private static void Outputs(string? output)
    {
        foreach (var (kind, wanted) in new (string?, ReferencedKind)[] { (null, ReferencedKind.Unfinished), (PointSetTable.TopologyKind, ReferencedKind.WhilePlaying),
            (PointSetTable.EngineMeshKind, ReferencedKind.Engine), (PointSetTable.ProceduralSplineKind, ReferencedKind.Points) })
        {
            var card = Node(PointSetTable.OutputKind, Text("name", "Shown"));
            var source = kind is null ? null : Node(kind);
            var graph = new GraphSnapshot(source is null ? [card] : [card, source], source is null ? [] : [new(source.Id, card.Id, "model", "points")]);
            Require(ReferencedResources.Output(graph, card) is { Name: "Shown" } found && found.Kind == wanted && found.Source?.Id == source?.Id, "The output of " + (kind ?? "nothing"));
        }

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(ParticleSamples.Create("CpuPointSetTopology"));
        Require(workspace.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        var window = new Window { Width = 1600, Height = 1000, Content = new GraphEditorView { DataContext = workspace } };
        window.Show();
        try
        {
            var text = LocalizationService.Shared.Get("PictureNodes.Reference.WhilePlaying");
            var end = DateTime.UtcNow.AddSeconds(30);
            bool Says() => window.GetVisualDescendants().OfType<TextBlock>().Any(block => block.Text == text && block.IsEffectivelyVisible && block.Bounds.Height is > 0 and <= 52);
            while (!Says() && DateTime.UtcNow < end) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Thread.Sleep(5); }
            Require(Says(), "The output of lines that are made while playing says so on its card.");
            if (output is null) return;
            Directory.CreateDirectory(output);
            using var bitmap = new RenderTargetBitmap(new PixelSize(1600, 1000));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(output, "output-cards.png"), PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }

    private static void Lines()
    {
        // A flat line, a point and a cloud stay inside the picture.
        foreach (var sample in new float[][] { [0, 0, 0, 1000, 0, 0], [5, 5, 5], [0, 0, 0, 1, 2, 3, -4, 5, -6], [float.NaN, 0, 0, 1, 1, 1] })
            Require(PointPicture.Places(new(1, 1, false, sample), 96, 64) is { Length: > 0 } places && places.All(place => place is { X: >= 0 and <= 96, Y: >= 0 and <= 64 }),
                "Every point is inside the picture.");
        Require(PointPicture.Create(new(0, 0, true, []), 96, 64) is null, "Without points there is no picture.");
        float[] steps = [0, 0, 0, 1, 1, 0, 2, 0, 0, 3, 1, 0];
        var (line, dots) = (Coloured(new(4, 3, true, steps) { IsPath = true }), Coloured(new(4, 0, false, steps)));
        Require(Coloured(new(4, 2, true, steps)) == dots, "Lines that do not touch are not joined.");
        Require(line > 3 * dots && dots > 0, $"A spline is a line, points are dots: {line} and {dots} coloured pixels.");
        var two = Coloured(new(4, 2, true, steps) { IsPath = true, Starts = [2] });
        Require(two > dots && two < line, $"Two curves of a set are not joined: {two} of {line} coloured pixels.");
        Require(PointPicture.Create(new(4, 3, true, [0, 0, 0, 1, 0, 0]) { IsPath = true }, 96, 64)!.Size == new Size(96, 64), "A flat line keeps the size of the picture.");
    }

    // A text as curves: the inner square of an O is a line of its own.
    private static void Letters()
    {
        TextCurves.Knot[] Square(int half) => [new(-half, -half), new(half, -half), new(half, half), new(-half, half)];
        var letters = new TextCurves("O", "", "", 700) { CapHeight = 0, Letters = [new("O", TextLetterState.Drawn, 0, [Square(4096), Square(2048)])], Lines = [[0]] };
        var definition = GraphNodeDefinition.Find(new(TextPointSource.TextKind))!;
        var values = new (string Id, string Type, object Value)[] { ("text", "string", "O"), ("curves", NodeParameter.BakedDataType, Convert.ToBase64String(letters.Encode())),
            ("size", "float", 2), ("points", "string", "curves") };
        var text = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Letter", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
        PointSetStats? stats;
        for (var until = DateTime.UtcNow.AddSeconds(30); !PointSetCardStats.TryGet(text, out stats) && DateTime.UtcNow < until;) Thread.Sleep(5);
        Require(stats is { IsPath: true, Primitives: 8, Starts.Count: 1 } && stats.Starts[0] * 2 == stats.Sample.Length / 3,
            $"A letter with a hole is two lines: {stats?.Error} {stats?.Primitives} {stats?.Starts.Count}.");
    }

    // A box made of twelve triangles whose faces share no points: its twelve edges, without the diagonals.
    private static void Edges()
    {
        var box = LiberaFx.Services.Procedural.ProceduralMeshPreview.Render(Shape("Box"), 0, CancellationToken.None);
        var edges = PointSetCardStats.EdgesOf(box.Positions, box.Indices);
        Require(edges.Count == 12, $"A box has 12 edges, not {edges.Count}.");
        // Turned, so that no two corners fall on one line of sight or on one upright line.
        var corners = PointPicture.Places(new(8, 12, false, [.. new[] { -1f, 1f }.SelectMany(x => new[] { -1f, 1f }.SelectMany(y => new[] { -1f, 1f }.SelectMany(z => new[] { x, y, z })))]), 96, 64);
        Require(corners.Select(corner => Math.Round(corner.X)).Distinct().Count() == 4 && corners.Select(corner => Math.Round(corner.Y)).Distinct().Count() == 8, "A box is seen from its side and from above.");
        var square = PointPicture.Places(new(4, 2, false, [0, 0, 5, 1, 0, 5, 0, 1, 5, 1, 1, 5]), 96, 64);
        Require(square[0].Y == square[1].Y && square[0].X == square[2].X, "A shape that is flat towards the viewer is seen from the front.");
        Require(PointSetCardStats.EdgesOf([0, 0, 0, 1, 0, 0, 0, 1, 0], [0, 1, 2]).Count == 3 && PointSetCardStats.EdgesOf([0, 0, 0, 1, 0, 0, 2, 0, 0], [0, 1, 2]).Count == 0,
            "An open triangle has three edges, a flat one has none.");
    }

    // Every n-th point of a grid lies on a few diagonals; the choice has points in every row and column.
    private static void Choice()
    {
        var chosen = PointSetCardStats.Choose(65 * 65, 1024);
        Require(chosen.Length == 1024 && chosen.Distinct().Count() == 1024 && chosen.SequenceEqual(PointSetCardStats.Choose(65 * 65, 1024)), "The same points are chosen each time.");
        foreach (var lines in new Func<int, int>[] { point => point / 65, point => point % 65, point => (point / 65 + point % 65) % 65, point => (point / 65 - point % 65 + 65) % 65 })
            Require(chosen.GroupBy(lines).Count() == 65 && chosen.GroupBy(lines).Max(line => line.Count()) < 35, "The chosen points make no stripes.");
        Require(PointSetCardStats.Choose(10, 256).SequenceEqual(Enumerable.Range(0, 10)), "A few points are all shown.");
        Require(PointSetCardStats.Choose(1000, 100, point => point < 50 ? 0 : 1).Min() >= 50, "A point without weight is not shown.");
        Require(PointSetCardStats.Choose(1000, 100, point => point < 500 ? .1f : 1).Count(point => point < 500) is > 0 and < 25, "Heavy points are shown more often.");
    }

    // The two logos of the sample are a plane each; what is seen is the ring and the disc that the weight leaves.
    private static void Logos()
    {
        var root = ParticleSamples.Create("CpuLogoMorph");
        double[] Radii(string name)
        {
            var logo = ReferencedResources.PointSet(root, name);
            Require(logo.Chain is { } chain && WeightedPoints.Make(chain) is not null, name + " can be made."); // says what is wrong
            PointSetStats? stats;
            var until = DateTime.UtcNow.AddSeconds(30);
            while (!PointSetCardStats.TryGet(logo.Source!, logo.Chain, out stats) && DateTime.UtcNow < until) Thread.Sleep(5);
            Require(logo.Chain is not null && stats is { Points: 65 * 65 }, name + " has a weight and keeps the count of its source.");
            return [.. stats!.Sample.Chunk(3).Select(at => new System.Numerics.Vector3(at[0], at[1], at[2]).Length() / 3d)];
        }
        var (ring, disc) = (Radii(ParticleSamples.LogoFromPointSet), Radii(ParticleSamples.LogoToPointSet));
        Require(ring.Length > 500 && ring.Min() is > .2 and < .26 && ring.Max() is > .34 and < .4, $"Logo A is a ring from {ring.Min():0.00} to {ring.Max():0.00} with {ring.Length} points.");
        Require(disc.Length > 500 && disc.Min() < .03 && disc.Max() is > .32 and < .38, $"Logo B is a disc from {disc.Min():0.00} to {disc.Max():0.00} with {disc.Length} points.");
    }

    private static GraphNodeSnapshot Shape(string shape) => ShapeCards.Create(shape, shape, 0, 0);

    private static int Coloured(PointSetStats stats)
    {
        using var bitmap = Draw(PointPicture.Create(stats, 96, 64)!, 96, 64);
        var pixels = new byte[96 * 64 * 4];
        unsafe { fixed (byte* at = pixels) bitmap.CopyPixels(new PixelRect(0, 0, 96, 64), (nint)at, pixels.Length, 96 * 4); }
        return pixels.Chunk(4).Count(pixel => pixel[3] > 100);
    }

    private static RenderTargetBitmap Draw(IImage picture, int width, int height)
    {
        var image = new Image { Source = picture, Width = width, Height = height, Stretch = Stretch.Uniform };
        image.Measure(new(width, height));
        image.Arrange(new(0, 0, width, height));
        var bitmap = new RenderTargetBitmap(new PixelSize(width, height));
        bitmap.Render(image);
        return bitmap;
    }

    private static void Finish(ReferencePictures pictures)
    {
        var until = DateTime.UtcNow.AddSeconds(60);
        while (!pictures.Work.IsCompleted && DateTime.UtcNow < until) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(2); }
        Require(pictures.Work.IsCompletedSuccessfully, "The pictures did not come: " + pictures.Work.Exception);
    }

    private static void Work()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var texture = graph.CreateNode(new("ProceduralTexture"), 0, 0);
        var model = graph.CreateNode(new("ProceduralModel"), 0, 300);
        var draw = graph.CreateNode(new("ProceduralMaterial"), 400, 0);
        Require(graph.TryConnectNodes(texture, draw, out var problem, sourcePortId: "value", targetPortId: "texture0"), problem ?? "The texture must connect.");
        using var pictures = new ReferencePictures();
        var changes = 0;
        pictures.Changed += () => changes++;
        ReferencedResource[] Seen() { var snapshot = graph.CreateSnapshot(); return [.. ReferencedResources.Of(snapshot, snapshot).Values.SelectMany(item => item)]; }
        IImage? Of(GraphNodeViewModel node) => pictures.Get(Seen().First(item => item.Source!.Id == node.Id))?.Picture;
        Require(pictures.Get(Seen()[0]) is null, "Nothing is drawn before it is asked for.");
        pictures.Ask(Seen().Concat(Seen()));
        Finish(pictures);
        Require(pictures.Evaluated == 3 && changes == 3, $"Each source is drawn once for all cards: {pictures.Evaluated}, {changes}.");
        var before = (Of(texture), Of(model), Of(draw));
        Require(before is ({ }, { }, { }), "Texture, model and material have a picture.");
        graph.MoveNode(graph.GetNode(model.Id), 50, 350);
        pictures.Ask(Seen());
        Finish(pictures);
        Require(pictures.Evaluated == 3 && changes == 3, "Moving a card draws nothing.");
        graph.ApplyProceduralRecipe(graph.GetNode(model.Id), new ProceduralRecipe { Shape = 8, Size = [1, 3, 1] });
        Require(ReferenceEquals(Of(model), before.Item2), "The old picture stays until the new one is there.");
        pictures.Ask(Seen());
        Finish(pictures);
        Require(pictures.Evaluated == 4 && !ReferenceEquals(Of(model), before.Item2) && ReferenceEquals(Of(texture), before.Item1), "An edit draws its own picture again, and only that.");
        // An edited texture changes the material that reads it.
        graph.ApplyProceduralRecipe(graph.GetNode(texture.Id), new() { Operations = [ProceduralResourceSchema.CreatePixel(6, 0)], OutputRegister = 1 });
        pictures.Ask(Seen());
        Finish(pictures);
        Require(!ReferenceEquals(Of(texture), before.Item1) && !ReferenceEquals(Of(draw), before.Item3), "The material follows the texture that is wired to it.");
        // Points: made by the part that the Attribute Graph uses too.
        var shape = Node("ProceduralModel", Text(ShapeCards.NameParameter, "Ball"));
        var points = new ReferencedResource(ReferencedKind.Points, "Ball", shape);
        var until = DateTime.UtcNow.AddSeconds(30);
        while (pictures.Get(points) is null && DateTime.UtcNow < until) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        Require(pictures.Get(points) is { Picture: { } dots } && ReferenceEquals(pictures.Get(points)!.Picture, dots), "Points are one picture until they change.");
        foreach (var kind in new[] { ReferencedKind.NotFound, ReferencedKind.Unfinished, ReferencedKind.WhilePlaying })
            Require(pictures.Get(new(kind, "Nobody")) is { Picture: null, Problem: { Length: > 0 } text } && !text.Contains("Reference.", StringComparison.Ordinal), $"{kind} is said in words.");
        // More sources than are kept: the oldest go, those in view stay.
        var many = Enumerable.Range(0, ReferencePictures.MaximumKept + 10).Select(_ => new ReferencedResource(ReferencedKind.Procedural, "Box", Node("ProceduralModel"))).ToArray();
        pictures.Ask(many);
        Finish(pictures);
        pictures.Ask(many.TakeLast(5).Append(new(ReferencedKind.Procedural, "Box", Node("ProceduralModel"))));
        Finish(pictures);
        Require(many.TakeLast(5).All(item => pictures.Get(item) is { Picture: not null }) && many.Count(item => pictures.Get(item) is not null) <= ReferencePictures.MaximumKept,
            "The pictures kept for later have a limit.");
        pictures.Dispose();
        pictures.Ask(many);
        Require(pictures.Work.IsCompleted, "A closed graph draws nothing.");
    }

    private static void Setting()
    {
        var path = Path.Combine(AppDataDirectory.Root, "reference-pictures", Guid.NewGuid().ToString("N") + ".json");
        var settings = new NodePictureSettingsService(path);
        Require(settings.IsOpen("PointSetSample", true) && !settings.IsOpen("CpuParticle", false), "A kind starts as its card wants it.");
        settings.SetOpen("PointSetSample", false);
        settings.OpaqueSingleValues = false;
        var again = new NodePictureSettingsService(path);
        Require(!again.IsOpen("PointSetSample", true) && !again.OpaqueSingleValues && again.IsOpen("PointSetInfo", true), "Folding is kept for each kind, beside the other setting.");
    }

    // The real cards: which rows are open, folding by kind, pictures only in view, and grey and half transparent cards.
    private static void Cards(string? output)
    {
        var theme = new ThemeSettingsService();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(ParticleSamples.Create("CpuLogoMorph"));
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1600, Height = 1000, Content = view };
        window.Show();
        void Pump(Func<bool> until)
        {
            var end = DateTime.UtcNow.AddSeconds(60);
            do { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); if (until()) return; Thread.Sleep(5); } while (DateTime.UtcNow < end);
        }
        GraphNodeViewModel[] Kind(string name) => [.. graph.Nodes.Where(node => node.Definition.TypeName == name || node.Definition.Kind.Value == name)];
        ReferencePictureView[] Shown(GraphNodeViewModel node) => [.. view.GetVisualDescendants().OfType<GraphNodeView>().Where(card => card.DataContext == node)
            .SelectMany(card => card.GetVisualDescendants().OfType<ReferencePictureView>()).Where(item => item.IsEffectivelyVisible)];
        void Save(string name)
        {
            if (output is null) return;
            Directory.CreateDirectory(output);
            var (before, language, nodeLanguage) = (theme.Current, LocalizationService.Shared.SelectedLanguage, LocalizationService.Shared.SelectedNodeLanguage);
            foreach (var scheme in new[] { ThemeSettingsService.SmokyQuartz, ThemeSettingsService.Moonstone })
                foreach (var id in new[] { "en", "ja" })
                {
                    theme.Apply(before with { ColorScheme = scheme });
                    LocalizationService.Shared.SelectedNodeLanguage = LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == id);
                    var shown = DateTime.UtcNow.AddMilliseconds(300);
                    Pump(() => DateTime.UtcNow > shown);
                    using var bitmap = new RenderTargetBitmap(new PixelSize(1600, 1000));
                    bitmap.Render(view);
                    bitmap.Save(Path.Combine(output, $"{name}-{scheme}-{id}.png"), PngBitmapEncoderOptions.Default);
                }
            theme.Apply(before);
            (LocalizationService.Shared.SelectedLanguage, LocalizationService.Shared.SelectedNodeLanguage) = (language, nodeLanguage);
        }
        var settings = NodePictureSettingsService.Shared;
        try
        {
            graph.EnterLayer(GraphLayer.Effect);
            Pump(() => graph.Nodes.Count > 0 && Kind("ProceduralTexture").All(node => node.References is [{ Picture: not null }]));
            view.FrameAll();
            var (texture, material, particle) = (Kind("ProceduralTexture").Single(), Kind("ProceduralMaterial").Single(), Kind("CpuParticle").Single());
            Pump(() => material.References is [{ Picture: not null }]);
            Require(new[] { texture, material }.All(card => card is { ShowsReferences: true, References: [{ Picture: not null, ShowsName: false }] } && Shown(card).Length == 1),
                "Cards that make a result show it at first.");
            foreach (var kind in new[] { "ProceduralTexture", "ProceduralMaterial", "ProceduralModel" })
                Require(Node(kind) is var card && PictureRow.IsOpenAtFirst(card, ReferencedResources.OfLevel(new([card], []), _ => throw new InvalidOperationException())[card.Id]), kind + " is open at first.");
            Require(particle is { HasReferences: true, ShowsReferences: false, References: [{ Picture: null }] } && Shown(particle).Length == 0, "A card with only a wire is folded, and nothing is drawn for it.");
            particle.ReferencesOpen = true;
            Pump(() => particle.References[0].Picture is not null);
            Require(Shown(particle).Length == 1 && particle.References[0].Name == material.Name, "Opened, it shows the material that is wired to it, with its name.");
            Save("cards-effect");
            texture.ReferencesOpen = false;
            Pump(() => Shown(texture).Length + Shown(material).Length == 0);
            Require(material is { ShowsReferences: false } && Shown(texture).Length + Shown(material).Length == 0 && particle.ShowsReferences,
                "One click folds all cards that make a result, and no others.");
            particle.ReferencesOpen = texture.ReferencesOpen = true;
            material.IsFaded = true;
            particle.NotDrawn = new(new RendererJudge([]), null, new(1, default, default));
            Pump(() => Shown(material).Length == 1);
            Require(Shown(material)[0].GetVisualAncestors().OfType<Control>().Any(item => item.Opacity < 1), "The picture on a half transparent card is half transparent.");
            Require(Shown(particle)[0].GetVisualDescendants().OfType<Border>().First().Opacity < 1, "The picture on a grey card is weak.");
            Save("cards-states");
            material.IsFaded = false;
            particle.NotDrawn = null;
            graph.EnterGraph(particle);
            graph.EnterGraph(graph.Nodes.Single(node => node.Definition.TypeName == "CpuParticleSpawn"));
            Pump(() => Kind("PointSetSample") is { Length: 2 } both && both.All(node => node.References.Count == 1));
            view.FrameAll();
            Pump(() => Kind("PointSetSample").All(node => node.References[0].Picture is not null));
            Require(Kind("PointSetSample").Select(node => node.References[0].Name).Order().SequenceEqual(["LogoA", "LogoB"]) && Kind("PointSetSample").All(node => Shown(node).Length == 1),
                "A card that names a Point Set shows its points at once.");
            Save("cards-points");
            var sample = Kind("PointSetSample")[0];
            graph.SetParameter(sample, "pointSet", JsonSerializer.SerializeToElement("Nobody"));
            Pump(() => sample.References is [{ Text.Length: > 0 }]);
            Require(sample.References is [{ Picture: null, Name: "Nobody" } missing] && missing.Text == LocalizationService.Shared.Get("PictureNodes.Reference.NotFound"), "A wrong name says so in the place of the picture.");
            Save("cards-missing");
        }
        finally
        {
            foreach (var card in new[] { "ProceduralTexture", "CpuParticle" }) settings.SetOpen(PictureRow.FoldsWith(Node(card).Kind), card == "ProceduralTexture");
            window.Close();
        }
        Require(view.ReferencePictures.Pictures is null, "A closed view draws nothing.");
    }

    // The pictures of the samples side by side, to look at.
    private static void Sheet(string output)
    {
        using var pictures = new ReferencePictures();
        var resources = AllOfSamples().Select(item => item.Resource).Where(item => item.Source is not null && item.Kind is ReferencedKind.Points or ReferencedKind.Procedural)
            .DistinctBy(item => item.Source!.Id).ToArray();
        var panel = new WrapPanel { Width = 1400, Background = new SolidColorBrush(Color.FromRgb(34, 38, 50)) };
        foreach (var kind in resources.GroupBy(item => item.Kind).SelectMany(group => group.Take(ReferencePictures.MaximumKept / 2)).Chunk(32))
        {
            pictures.Ask(kind);
            Finish(pictures);
            var until = DateTime.UtcNow.AddSeconds(30);
            while (kind.Any(item => pictures.Get(item) is null) && DateTime.UtcNow < until) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            foreach (var item in kind)
            {
                var shown = pictures.Get(item);
                panel.Children.Add(new StackPanel
                {
                    Width = 108, Height = 128, Margin = new(4), Children =
                    {
                        new Border { Height = 96, Background = PointPicture.Background, Child = shown?.Picture is { } picture
                            ? new Image { Source = picture, Stretch = Stretch.None } : new TextBlock { Text = shown?.Problem ?? "?", FontSize = 9, TextWrapping = TextWrapping.Wrap, Foreground = Brushes.White } },
                        new TextBlock { Text = item.Name, FontSize = 10, Foreground = Brushes.White, TextTrimming = TextTrimming.CharacterEllipsis }
                    }
                });
            }
        }
        panel.Measure(new(1400, double.PositiveInfinity));
        panel.Arrange(new(panel.DesiredSize));
        using var bitmap = new RenderTargetBitmap(new PixelSize(1400, (int)Math.Ceiling(panel.DesiredSize.Height)));
        bitmap.Render(panel);
        Directory.CreateDirectory(output);
        bitmap.Save(Path.Combine(output, "reference-pictures.png"), PngBitmapEncoderOptions.Default);
    }
}
