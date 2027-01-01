using LiberaFx.Services.Assets;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Tests;

/// <summary>The costs of the open picture in Stack and Nodes, and "Make this a texture" (#357).</summary>
internal static class PictureTextureTests
{
    private const uint Uv = 0, Constant = 1, Radial = 5, Ring = 6, Noise = ProceduralResourceSchema.NoiseKind, Add = 17, Multiply = 18, TextureSample = 30, NormalMap = 32, ParticleColor = 37;

    public static void Run()
    {
        Pictures();
        Refused();
        Edit();
        Screen();
        TooLarge();
        Textures();
        Console.WriteLine("Picture costs passed: total and marks in Stack and Nodes, Make this a texture with the same picture, pins, undo.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static ProceduralPixelOperation Op(uint kind, uint a = 0, uint b = 0) => ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = a, InputB = b };

    // A normal map asks for its height, eight octaves of noise times a disc, at four places.
    private static ProceduralRecipe Heavy()
    {
        var fractal = Op(Noise) with { Mode = NoiseCard.Fbm };
        fractal.Values[4] = 8;
        return new() { OutputRegister = 5, Operations = [fractal, Op(Radial), Op(Multiply, 1, 2), Op(NormalMap, 3), Op(Add, 4, 2)] };
    }

    private static ProceduralOutputChannel From(uint register, int channel) => new() { Register = register, Channel = channel };

    private static GraphNodeSnapshot Material(ProceduralRecipe recipe)
    {
        var definition = GraphNodeDefinition.Find(new("ProceduralMaterial"))!;
        return ProceduralGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory), recipe);
    }

    private static void Same(GraphNodeSnapshot material, string name)
    {
        var split = PictureTexture.Of(material, Guid.NewGuid()) ?? throw new InvalidOperationException(name + " can be a texture.");
        var ids = split.Material.ChildGraph!.Nodes.Concat(split.Texture.ChildGraph!.Nodes).Select(node => node.Id).ToArray();
        Require(ids.Distinct().Count() == ids.Length, name + ": a node must be in one of the two graphs.");
        Require(ProceduralResourceSchema.ReadEffective(split.Material).Operations.Count(op => op.Kind == TextureSample) == 1, name + ": the material samples it.");
        var before = ProceduralTexturePreview.Render(material, 0, default);
        var textures = new ProceduralTexturePreviewFrame?[4];
        textures[split.Slot] = ProceduralTexturePreview.Render(split.Texture, 0, default, asInput: true);
        var after = ProceduralTexturePreview.Render(split.Material, 0, default, textures: textures);
        var worst = before.Pixels.Zip(after.Pixels, (a, b) => Math.Abs(a - b)).Max();
        Require(worst <= 1, $"{name}: the picture must stay the same, it differs by {worst}.");
        Require(before.Pixels.Distinct().Count() > 8, name + ": the test picture must show something.");
    }

    private static void Pictures()
    {
        Same(Material(Heavy()), "One colour");
        var several = Heavy() with { OutputChannels = [From(2, 0), From(3, 1), new() { Constant = .25f }, From(2, 3)] };
        Same(Material(several), "Channels of several nodes");
        Same(Material(Heavy() with { OutputChannels = [From(5, 2), From(5, 1), From(5, 0), new() { Constant = 1 }] }), "Channels of one node");
    }

    // #356: a material reads 12 different textures. One picture on two pins is one, and a pin that nothing reads is none.
    private static void Textures()
    {
        static JsonElement[] Read(GraphSnapshot snapshot)
        {
            using var render = JsonDocument.Parse(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(snapshot).RootRenderConfiguration);
            return [.. render.RootElement.GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("kind").GetString() == "ProceduralMaterial")
                .GetProperty("textures").EnumerateArray().Select(item => item.Clone())];
        }
        static PictureTextures? Counted(GraphSnapshot snapshot) =>
            CompiledPictureCosts.Of(snapshot.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial"), snapshot.Connections).Cost?.Textures;
        Require(ProceduralResourceSchema.MaximumTextures == 12, "The limit is one number for all engines (Limits.json).");
        foreach (var (name, count) in FresnelFixture.TextureNames.Zip([5, 12]))
        {
            var ball = FresnelFixture.CreateTextures(name);
            var read = Read(ball);
            Require(read.Length == count && read.Select(item => item.GetProperty("slot").GetInt32()).SequenceEqual(Enumerable.Range(0, count)) &&
                read.Select(item => item.GetProperty("producerNodeId").GetGuid()).Distinct().Count() == count, $"{name}: an engine gets {count} different textures, without gaps.");
            Require(Counted(ball) is { TooMany.Count: 0 } textures && textures.Count == count, name + ": the count on the card.");
            // The Core draws it as the engines do: green only while each step reads its own texture.
            var pictures = new ProceduralTexturePreviewFrame?[32];
            foreach (var edge in ball.Connections.Where(edge => edge.TargetPortId?.StartsWith("texture", StringComparison.Ordinal) == true))
                pictures[int.Parse(edge.TargetPortId!["texture".Length..])] = ProceduralTexturePreview.Render(ball.Nodes.Single(node => node.Id == edge.SourceNodeId), 0, default, 16, asInput: true);
            var pixels = ProceduralTexturePreview.Render(ball.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial"), 0, default, 16, pictures).Pixels;
            Require(Enumerable.Range(0, 256).All(pixel => pixels[pixel * 4 + 1] > 200 && pixels[pixel * 4 + 2] < 50), $"{name}: every step reads its own texture, not red {pixels[2]}, green {pixels[1]}.");
        }
        // The wires that the views give end at the texture, so one texture through a Reroute is still one.
        var five = FresnelFixture.CreateTextures(FresnelFixture.TextureNames[0]);
        var turn = GraphNodeDefinition.Find(new("Reroute"))!;
        var bend = new GraphNodeSnapshot(Guid.NewGuid(), turn.Kind, turn.Name, 0, 0, turn.PortType, turn.PortCategory);
        var again = five.Connections.Single(edge => edge.TargetPortId == "texture20");
        var bent = five with { Nodes = [.. five.Nodes, bend], Connections = [.. five.Connections.Where(edge => edge != again),
            new(again.SourceNodeId, bend.Id, "in", "value"), new(bend.Id, again.TargetNodeId, "texture20", "out")] };
        Require(Counted(LiberaFx.Services.CardPictures.ReferencedResources.WithoutReroutes(bent)) is { Count: 5 } && Read(bent).Length == 5, "A Reroute makes no second texture.");
        var many = FresnelFixture.CreateTextures([.. Enumerable.Range(0, 13)]);
        Require(Counted(many) is { Count: 13, Maximum: 12, TooMany: [{ Place: 13, Nodes.Length: > 0 }] }, "The card names the node that reads one too many.");
        var message = "";
        try { Read(many); }
        catch (InvalidDataException error) { message = error.Message; }
        var material = many.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Name;
        Require(message.Contains($"'{material}' reads 13 different textures") && message.Contains("can read 12") && message.Contains("'Picture 13' on its pin texture12") && message.Contains("material-textures"),
            "The export says which material, how many, the limit and the texture: " + message);
        // It can still be edited and saved.
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(many);
        using (var project = new MemoryStream()) new LiberaFx.Services.Project.ProjectFileService().SaveAsync(project, graph).GetAwaiter().GetResult();
        Require(graph.CreateSnapshot().Connections.Count(edge => edge.TargetPortId?.StartsWith("texture", StringComparison.Ordinal) == true) == 13, "Every pin keeps its wire.");
        // A pin whose reader the picture does not show costs nothing.
        var shown = many with { Nodes = [.. many.Nodes.Select(node => node.Name != material || ProceduralResourceSchema.Name(node.Kind) != "ProceduralMaterial" ? node :
            Rewired(node))] };
        Require(Counted(shown) is { Count: 12 } && Read(shown).Length == 12, "A texture that the picture does not show does not count.");
        static GraphNodeSnapshot Rewired(GraphNodeSnapshot node)
        {
            var recipe = ProceduralResourceSchema.ReadEffective(node);
            var last = Array.FindLastIndex(recipe.Operations, op => op.Kind == TextureSample);
            // The step after the reader takes the constant instead, so the reader stays without a wire.
            var multiply = Array.FindIndex(recipe.Operations, op => op.Kind == Multiply && (op.InputA == last + 1 || op.InputB == last + 1));
            var weight = recipe.Operations[multiply].InputA == last + 1 ? recipe.Operations[multiply].InputB : recipe.Operations[multiply].InputA;
            recipe.Operations[multiply] = recipe.Operations[multiply] with { InputA = weight, InputB = weight };
            return ProceduralGraph.WithRecipe(node with { ChildGraph = null }, recipe);
        }
    }

    /// <summary>#356: what the Inspector and an assistant say about the pictures of samples, and the jump to a node, also into a Graph Group of a picture.</summary>
    public static void Said()
    {
        foreach (var (sample, times, calculated) in new[] { ("SnowCrystals", 50, "forEachPixel"), ("DarkFlame", 20, "everyFrame"), ("WeatherClouds", 0, "once") })
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(BundledSamples.Open(sample));
            // The largest picture of this kind, wherever it is.
            var (path, picture, cost) = All(graph.CreateSnapshot(), []).Where(item => item.Cost is { } cost && System.Text.Json.JsonNamingPolicy.CamelCase.ConvertName(cost.Calculated.ToString()) == calculated).MaxBy(item => item.Cost!.Calculations);
            Require(picture is not null && cost!.TimesSimple >= times, $"{sample}: {cost?.TimesSimple} times.");
            graph.NavigateToNode([.. path, picture!.Id], Guid.Empty, frameSelection: false);
            Require(graph.IsCardGraph, $"{sample}: {graph.ConnectionStatus} ({path.Length})");
            // The Inspector beside the graph of the picture, as the editor opens it.
            var provider = new ActiveGraphProvider(graph);
            var outside = graph.WorkspaceAtPath(path);
            var page = new ProceduralWorkspaceView();
            page.OpenInspector(outside, picture.Id, provider);
            var view = new Border { Child = (Control)provider.ActiveGpuInspector!, Padding = new Avalonia.Thickness(10) };
            var window = new Window { Content = view, Width = 340, Height = 820 };
            window.Bind(Window.BackgroundProperty, window.GetResourceObservable("EffectWindowBackgroundBrush"));
            window.Show();
            try
            {
                PictureCostView? Total() => view.GetVisualDescendants().OfType<PictureCostView>().SingleOrDefault(total => total.IsVisible);
                foreach (var language in new[] { "ja", "en" })
                {
                    LiberaFx.Services.Settings.LocalizationService.Shared.SelectedLanguage = LiberaFx.Services.Settings.LocalizationService.Shared.Languages.Single(item => item.Id == language);
                    Pump(window, () => Total()?.Headline is not null);
                    Require(Total()?.Headline is not null, $"{sample}: the Inspector says nothing.");
                    // A texture that comes by a Reroute is in the picture too. Without it the snow crystal is a white square.
                    var status = view.GetVisualDescendants().OfType<TextBlock>().Single(line => line.Name == "TexturePreviewStatus");
                    Pump(window, () => !string.IsNullOrEmpty(status.Text));
                    Require(!string.IsNullOrEmpty(status.Text) && !status.Text.Contains('\n'), $"{sample}: the Inspector shows data and no picture: {status.Text}");
                    if (Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF") is not { Length: > 0 } folder) continue;
                    // The picture below is drawn in the background; the details are open in one of them.
                    Pump(window, () => view.GetVisualDescendants().OfType<Image>().Any(image => image.Source is not null));
                    if (sample == "DarkFlame") Total()!.Children.OfType<Expander>().Single().IsExpanded = true;
                    var later = DateTime.UtcNow.AddSeconds(2);
                    Pump(window, () => DateTime.UtcNow > later);
                    Directory.CreateDirectory(folder);
                    FormulaPictures.Save(window, Path.Combine(folder, $"cost-{sample}-{language}.png"));
                }
                var read = LiberaFx.Services.Mcp.PictureCostMcpTools.Read(provider, picture.Id.ToString());
                Pump(window, () => read.IsCompleted);
                var said = JsonDocument.Parse(read.GetAwaiter().GetResult()).RootElement;
                var facts = Total()!.Children.OfType<TextBlock>().Where(line => line.Name == "CostFact").Select(line => line.Text).ToArray();
                Require(said.GetProperty("says").GetString() == Total()!.Headline && said.GetProperty("calculated").GetString() == calculated && said.GetProperty("facts").EnumerateArray().Select(item => item.GetString()).SequenceEqual(facts),
                    $"{sample}: an assistant is told something else: {said}");
                var shares = Total()!.Children.OfType<Button>().Where(button => button.Name == "CostShare").ToArray();
                Require(shares.Length == said.GetProperty("largest").GetArrayLength() && (shares.Length > 0 || said.GetProperty("nodes").GetInt32() > 20), $"{sample}: {shares.Length} nodes are named.");
                Console.WriteLine($"{sample}, {picture.Name}: {Total()!.Headline}; {string.Join(", ", said.GetProperty("largest").EnumerateArray().Select(item => $"{item.GetProperty("name")} {item.GetProperty("percent")} %"))}");
                // The node stands selected on the canvas after a click.
                if (shares.Length == 0) continue;
                var first = said.GetProperty("largest")[0].GetProperty("nodeId").GetGuid();
                Require(JsonDocument.Parse(Waited(LiberaFx.Services.Mcp.PictureCostMcpTools.Read(provider))).RootElement.GetProperty("says").GetString() == said.GetProperty("says").GetString(), $"{sample}: in the open graph an assistant is told something else.");
                shares[0].RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Pump(window, () => graph.SelectedNode?.Id == first);
                Require(graph.SelectedNode?.Id == first, $"{sample}: a click does not select the node.");
                string Waited(Task<string> task) { Pump(window, () => task.IsCompleted); return task.GetAwaiter().GetResult(); }
            }
            finally { view.Child = null; page.CloseInspector(); window.Close(); }
        }

        // A node that stands in a Graph Group of the picture.
        var grouped = CodePictureTests.Picture("output y = image.noise() * 2").Picture;
        var outer = new GraphWorkspaceViewModel(new UndoRedoManager());
        outer.InitializeFromSnapshot(new([grouped], []));
        var noise = grouped.ChildGraph!.Nodes.Single(node => node.Kind == GraphNodeKind.GraphGroup).ChildGraph!.Nodes.Single(node => node.Kind.Value == "ImageNoise");
        outer.ShowPictureNode(outer.GetNode(grouped.Id), noise.Id);
        Require(outer.GraphPath.Count == 2 && outer.Nodes.Any(node => node.Id == noise.Id), "A node in a group of the picture is not shown.");
        Console.WriteLine("Cost of a picture passed: the Inspector and an assistant say the same, and a click selects the node.");

        static IEnumerable<(Guid[] Path, GraphNodeSnapshot Node, PictureCost? Cost)> All(GraphSnapshot graph, Guid[] path) => graph.Nodes.SelectMany(node =>
            ProceduralResourceSchema.Name(node.Kind) is "ProceduralTexture" or "ProceduralMaterial" ? [(path, node, CompiledPictureCosts.Of(node, graph.Connections).Cost)]
            : node.ChildGraph is { } child ? All(child, [.. path, node.Id]) : []);
    }

    private static void Refused()
    {
        Require(PictureTexture.Of(Material(new() { OutputRegister = 2, Operations = [Op(ParticleColor), Op(Multiply, 1, 1)] }), Guid.NewGuid()) is null, "Particle values cannot be in a texture.");
        Require(PictureTexture.Of(Material(new() { OutputRegister = 1, Operations = [Op(TextureSample)] }), Guid.NewGuid()) is null, "A sampled texture is one already.");
        // What the result does not show does not count; a texture it samples keeps its slot.
        var unused = Material(new() { OutputRegister = 1, Operations = [Op(Ring), Op(TextureSample), Op(ParticleColor), Op(Multiply, 1, 3)] });
        var split = PictureTexture.Of(unused, Guid.NewGuid());
        Require(split is { Slot: 1 } && ProceduralResourceSchema.ReadEffective(split.Texture).Operations is [{ Kind: Ring }] &&
            ProceduralResourceSchema.ReadEffective(split.Material).Operations.Length == 4, "Unused nodes that a texture cannot have must stay in the material.");
        // Any number of nodes: those that put the channels together are added to a big picture too.
        var full = Enumerable.Range(0, 500).Select(_ => Op(Ring)).ToArray();
        Require(PictureTexture.Of(Material(new() { OutputRegister = 1, Operations = full, OutputChannels = [From(1, 0), From(2, 1), From(3, 2), From(4, 3)] }), Guid.NewGuid()) is not null,
            "A picture of 500 nodes can become a texture.");
    }

    private static string Text(GraphWorkspaceViewModel graph) => JsonSerializer.Serialize(graph.CreateSnapshot());

    private static void Edit()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralMaterial"), 0, 0).Id;
        var value = graph.CreateNode(GraphNodeKind.Float, -900, 0);
        var recipe = Heavy();
        recipe.Operations[1] = recipe.Operations[1] with { Exposed = 0b100 };
        graph.ApplyProceduralRecipe(graph.GetNode(id), recipe);
        var pin = ProceduralResourceSchema.ScalarPort(recipe.Operations[1].Id, 2);
        Require(graph.TryConnectNodes(value, graph.GetNode(id), out var problem, targetPortId: pin), problem ?? "The pin must take a wire.");
        var before = Text(graph);
        var texture = graph.MakePictureTexture(graph.GetNode(id));
        var wires = graph.CreateSnapshot().Connections;
        Require(wires.Count == 2 && wires.Any(edge => edge.SourceNodeId == value.Id && edge.TargetNodeId == texture.Id && edge.TargetPortId == pin) &&
            wires.Any(edge => edge.SourceNodeId == texture.Id && edge.TargetNodeId == id && edge.TargetPortId == "texture0"), "The pin goes to the texture with its wire, and the texture to the material.");
        var after = Text(graph);
        Require(graph.History.Undo() && Text(graph) == before, "One undo must bring everything back.");
        Require(graph.History.Redo() && Text(graph) == after, "Redo must do it again.");
        try { graph.MakePictureTexture(graph.GetNode(id)); }
        catch (InvalidOperationException) { return; }
        throw new InvalidOperationException("A sampled texture must be refused.");
    }

    private static void Pump(Window window, Func<bool> done)
    {
        var until = DateTime.UtcNow.AddSeconds(60);
        do { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Thread.Sleep(5); } while (!done() && DateTime.UtcNow < until);
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
    }

    private static void Screen()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralMaterial"), 0, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), Heavy());
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1300, Height = 900 };
        window.Show();
        try
        {
            string[] Marks() => view.GetVisualDescendants().OfType<CardRunsMark>().Where(mark => mark.IsEffectivelyVisible).Select(mark => mark.Text).OfType<string>().ToArray();
            graph.OpenProceduralEditor(graph.GetNode(id));
            Pump(window, () => Marks().Length >= 2);
            Require(Marks().Length >= 2, "The noise and what follows it run four times, in Stack.");
            var total = view.GetVisualDescendants().OfType<PictureCostView>().Single();
            Require(total is { IsVisible: true, Headline: not null }, "The owner must show the total.");
            CardGraphTests.Proof(view, "costs-stack.png");
            var stack = Marks().Order().First();
            graph.SwitchCardDisplay(true);
            Pump(window, () => graph.IsCardGraph && Marks().Length >= 2);
            Require(graph.IsCardGraph && Marks().Contains(stack), "Nodes must show the same marks.");
            CardGraphTests.Proof(view, "costs-nodes.png");
            graph.SwitchCardDisplay(false);
            Pump(window, () => graph.IsCardStackOpen && Marks().Length >= 2);
            total = view.GetVisualDescendants().OfType<PictureCostView>().Single();
            Button? Offer() => total.Children.OfType<Button>().SingleOrDefault(button => button.Name == "MakeTexture");
            Pump(window, () => Offer() is not null);
            Require(Offer() is not null, "A heavy picture without particle values can be made a texture.");
            Offer()!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => graph.Nodes.Count == 2 && Marks().Length == 0);
            Require(graph.Nodes.Count == 2 && graph.Connections.Count == 1 && Marks().Length == 0 && Offer() is null, "The offer must make the texture, and the material only reads it then.");
            Require(graph.History.Undo() && graph.Nodes.Count == 1 && graph.Connections.Count == 0, "It is one step of the history.");
            Pump(window, () => Marks().Length >= 2);
            Require(Marks().Length >= 2, "Undo must bring the marks back.");
            // The level of the nodes was open before the change and was kept.
            Require(graph.History.Redo() && graph.Nodes.Count == 2, "The offer can be done again.");
            graph.OpenProceduralEditor(graph.GetNode(id));
            graph.SwitchCardDisplay(true);
            Pump(window, () => graph.IsCardGraph);
            Require(graph.IsCardGraph && Marks().Length == 0 && view.GetVisualDescendants().OfType<GraphNodeView>()
                .Where(card => card.IsEffectivelyVisible).Select(card => card.DataContext).ToHashSet().SetEquals(graph.Nodes), "Nodes must show the light material, not the cards from before.");
        }
        finally { window.Close(); }
    }

    // A picture that does not fit is told on the level above, in Stack and in Nodes, and a click selects the node to change.
    private static void TooLarge()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralMaterial"), 0, 0).Id;
        var recipe = PixelProgramCompilerTests.TooLarge();
        var node = recipe.Operations[6].Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), recipe);
        const string message = "needs more than 8 values at one time, at 'Copies 2'. Make 'Copies 1' a texture.";
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1300, Height = 900 };
        window.Show();
        try
        {
            bool Told() => graph.TypeProblems.Any(problem => problem.Message.Contains(message));
            string? Total() => view.GetVisualDescendants().OfType<PictureCostView>().SingleOrDefault(total => total.IsVisible)?.Headline;
            Pump(window, Told);
            Require(graph.TypeProblems.Count(problem => problem.Message.Contains(message)) == 1 && graph.TypeProblems[0].Node.Id == id, "The material has the problem.");
            graph.TypeProblems[0].SelectCommand.Execute(null);
            Pump(window, () => Total() is not null);
            Require(graph.IsCardStackOpen && Total() == "Does not fit", "A click opens the material, and its cost says that it does not fit: " + Total());
            Require(view.GetVisualDescendants().OfType<TextBlock>().Any(text => text.IsEffectivelyVisible && text.Text == "7. Copies 1"), "The node to change is selected in Stack.");
            CardGraphTests.Proof(view, "refused-stack.png");
            graph.SwitchCardDisplay(true);
            Pump(window, () => graph.IsCardGraph && Told() && graph.TypeProblems[0].Node.Id == node);
            var problem = graph.TypeProblems.Single(problem => problem.Message.Contains(message));
            Require(problem.Node.Id == node, "In Nodes the node to change has the problem.");
            graph.SelectNode(graph.Nodes.First(other => other.Id != node));
            problem.SelectCommand.Execute(null);
            Require(graph.SelectedNode?.Id == node, "A click selects the node to change.");
            Pump(window, () => graph.Nodes.All(shown => !shown.HasPicture || shown.Picture is not null));
            Require(graph.GetNode(node).Picture is not null && Total() is null or "Does not fit", "The nodes keep their pictures.");
            CardGraphTests.Proof(view, "refused-nodes.png");
            graph.NavigateToGraph(0);
            graph.ApplyProceduralRecipe(graph.GetNode(id), Heavy());
            Pump(window, () => !Told());
            Require(!Told(), "The problem goes when the picture fits.");
        }
        finally { window.Close(); }
    }
}
