using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;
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
        var until = DateTime.UtcNow.AddSeconds(15);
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
            Require(total is { IsVisible: true, Content: string }, "The owner must show the total.");
            CardGraphTests.Proof(view, "costs-stack.png");
            var stack = Marks().Order().First();
            graph.SwitchCardDisplay(true);
            Pump(window, () => graph.IsCardGraph && Marks().Length >= 2);
            Require(graph.IsCardGraph && Marks().Contains(stack), "Nodes must show the same marks.");
            CardGraphTests.Proof(view, "costs-nodes.png");
            graph.SwitchCardDisplay(false);
            Pump(window, () => graph.IsCardStackOpen && Marks().Length >= 2);
            total = view.GetVisualDescendants().OfType<PictureCostView>().Single();
            var offer = total.Explanation.Children.OfType<Button>().Single();
            Require(offer.IsVisible, "A heavy picture without particle values can be made a texture.");
            offer.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump(window, () => graph.Nodes.Count == 2 && Marks().Length == 0);
            Require(graph.Nodes.Count == 2 && graph.Connections.Count == 1 && Marks().Length == 0 && !offer.IsVisible, "The offer must make the texture, and the material is light then.");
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
            string? Total() => view.GetVisualDescendants().OfType<PictureCostView>().SingleOrDefault(total => total.IsVisible)?.Content as string;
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
