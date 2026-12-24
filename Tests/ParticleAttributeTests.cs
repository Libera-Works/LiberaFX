using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using static ValueLogicTests;

/// <summary>
/// #359 custom attributes of CPU particles by name (docs/design/particle-attributes.md): every type goes from Spawn to Update through
/// every way to write and read it, is 0 until something writes it, and reaches the Render Graph; a wrong name, a wrong type and a
/// number of an older preview say what to do; and the list on the particle keeps every card right in one undo step.
/// </summary>
internal static class ParticleAttributeTests
{
    private const string Name = "Heat of it";

    public static void Run()
    {
        VerifyValues();
        VerifyRender();
        VerifyRibbon();
        VerifyErrors();
        VerifyAuthoring();
        VerifyList();
        VerifyConversion();
        Console.WriteLine("Custom attributes of CPU particles: every type through every card, errors, the Render Graph, and the list with undo passed.");
    }

    private static GraphNodeSnapshot Card(string kind, string type, string name = Name, object? value = null) => Node(kind,
        [("attribute", "string", name), ("type", "string", type), .. value is null ? Array.Empty<(string, string, object)>() : [("value", VariableSchema.ParameterType(type), value)]]);

    private static GraphNodeSnapshot Of(GraphSnapshot stage, string kind) => stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == kind);

    private static string? Port(string kind) => GraphNodeDefinition.Find(Kind(kind))!.OutputPorts?.FirstOrDefault()?.Id;

    // Spawn writes the first value, a Compare in Update writes the second one at 0.5 s, and Update sends what it reads as the color.
    private static GraphSnapshot Particle(string type, object first, object then, string write, string read) => ParticleAttributeFixtures.With(
        ParticleGoalTests.Edit(ParticleGoalTests.Container(), spawn: stage =>
        {
            if (write == "nothing") return stage;
            var output = Of(stage, "CpuParticleAttributesOutput");
            if (write == "card")
            {
                var set = Card("CpuParticleSetAttribute", type, value: first);
                return stage with { Nodes = [.. stage.Nodes, set], Connections = [.. stage.Connections, new(output.Id, set.Id, "signal", "then")] };
            }
            var value = Node(type, ("value", VariableSchema.ParameterType(type), first));
            return stage with { Nodes = [.. stage.Nodes, value], Connections = [.. stage.Connections, new(value.Id, output.Id, ParticleAttributeFixtures.Pin(Name))] };
        }, update: stage =>
        {
            var (entry, output) = (Of(stage, "CpuParticleStageEvent"), Of(stage, "CpuParticleAttributesOutput"));
            var compare = Node("Compare", ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 5));
            var (age, limit) = (Node("CpuParticleAge"), Node("Float", ("value", "float", VariableTests.SetAt)));
            var nodes = new List<GraphNodeSnapshot> { entry, output, compare, age, limit };
            var edges = new List<GraphConnectionSnapshot> { new(entry.Id, output.Id, "signal", "then"), new(age.Id, compare.Id, "a", "value"), new(limit.Id, compare.Id, "b") };
            if (write != "nothing")
            {
                var (set, value) = (Card("CpuParticleSetAttribute", type), Node(type, ("value", VariableSchema.ParameterType(type), then)));
                nodes.AddRange([set, value]);
                edges.AddRange([new(compare.Id, set.Id, "signal", "event"), new(value.Id, set.Id, "value")]);
            }
            var source = Node(read switch { "card" => "CpuParticleReadAttribute", "by ID" => "CpuParticleReadById", _ => "CpuParticleAttributesInput" });
            var port = read == "card" ? "value" : ParticleAttributeFixtures.Pin(Name);
            if (read == "card") source = Card("CpuParticleReadAttribute", type) with { Id = source.Id };
            nodes.Add(source);
            if (read == "by ID") { var id = Node("CpuParticleId"); nodes.Add(id); edges.Add(new(id.Id, source.Id, "id", "value")); }
            void Pass(string kind, string? output) { var next = Node(kind); nodes.Add(next); edges.Add(new(source.Id, next.Id, "a", port)); (source, port) = (next, output!); }
            if (type != "Color")
            {
                if (type == "Bool") Pass("BoolToFloat", Port("BoolToFloat"));
                var width = VariableSchema.Width(type);
                if (width > 1) Pass("BreakVector" + width, "x");
                var vector = Node("ComposeVector4");
                for (var lane = 0; lane < width; lane++) edges.Add(new(source.Id, vector.Id, "rgba"[lane].ToString(), width == 1 ? port : "xyzw"[lane].ToString()));
                nodes.Add(vector);
                (source, port) = (vector, Port("ComposeVector4")!);
                Pass("Vector4ToColor", Port("Vector4ToColor"));
            }
            edges.Add(new(source.Id, output.Id, "color", port));
            return new([.. nodes], [.. edges]);
        }), ("Before", "FloatX3"), (Name, type), ("After", "Bool"));

    private static void VerifyValues()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var (type, initial, set, first, then) in VariableTests.Cases)
            {
                foreach (var write in new[] { "card", "pin" })
                    foreach (var read in new[] { "card", "pin", "by ID" })
                        VariableTests.Check(library, Particle(type, initial, set, write, read), first, then, $"{type}, written by {write}, read by {read}");
                var zero = new double[first.Length];
                VariableTests.Check(library, Particle(type, initial, set, "nothing", "card"), zero, zero, $"{type} that nothing writes");
                Require(ParticleGoalTests.CustomCount(Particle(type, initial, set, "card", "card")) == 3 + first.Length + 1, $"A {type} has {first.Length} channels between the others.");
            }
        }
        finally { NativeLibrary.Free(library); }
    }

    // The sprite's color comes from the attribute.
    private static GraphSnapshot Rendered(string name, string type, params (string, string)[] attributes)
    {
        var graph = ParticleGoalTests.Container();
        return ParticleAttributeFixtures.With(graph with { Nodes = [.. graph.Nodes.Select(node => !CpuParticleSchema.IsContainer(node.Kind) ? node : node with { ChildGraph = node.ChildGraph! with
        {
            Nodes = [.. node.ChildGraph.Nodes.Select(card =>
            {
                if (!CpuParticleSchema.IsRenderer(card.Kind)) return card;
                card = RenderGraphSchema.WithDefault(card);
                var (read, inside) = (Card(RenderGraphSchema.ParticleCustomKind, type, name), card.ChildGraph!);
                var output = inside.Nodes.Single(item => item.Kind.Value == RenderGraphSchema.OutputKind);
                return card with { ChildGraph = inside with { Nodes = [.. inside.Nodes, read],
                    Connections = [.. inside.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"), new(read.Id, output.Id, "color", "value")] } };
            })]
        } })] }, attributes);
    }

    private static void VerifyRender()
    {
        var graph = Rendered("Glow", "Color", ("Before", "FloatX3"), ("Glow", "Color"));
        SpawnableGroupPackage.Compile(graph);
        var card = ParticleAttributeLowering.Lower(graph).Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));
        var read = RenderGraphCompilation.Compile(card).Inputs.Where(input => input.Source == RenderGraphInputSource.ParticleCustom).Select(input => (int)input.Index).Order();
        Require(read.SequenceEqual([3, 4, 5, 6]), "A Render Graph reads the four channels of the Color: " + string.Join(", ", read));
        Fails("A Render Graph that names nothing known", "which 'CPU Particle' does not have", Rendered("Gone", "Color", ("Glow", "Color")));
    }

    // #494: three still particles in a row, joined by a Chain; each writes its number into Side's Z when it is born, and the Ribbon card's
    // Render Graph makes that the width. `owner`: the particle that has the card (1) or another one (2).
    private static GraphSnapshot Ribbon(int owner)
    {
        GraphNodeSnapshot Row(string name, bool draws)
        {
            var system = ScopeDrawsFixture.Cpu(name, "CpuParticleSpriteDraw", 0, 3, .5, 0);
            var sprite = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));
            var feeds = system.ChildGraph.Connections.Where(edge => edge.TargetNodeId == sprite.Id).Select(edge => edge.SourceNodeId).ToHashSet();
            var child = ParticleGoalTests.Edit(new([system], []), spawn: stage =>
            {
                var (id, side) = (stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleId"), Node("ComposeVector3"));
                return stage with { Nodes = [.. stage.Nodes, side], Connections = [.. stage.Connections, new(id.Id, side.Id, "z", "value"),
                    new(side.Id, Of(stage, "CpuParticleAttributesOutput").Id, ParticleAttributeFixtures.Pin("Side"), "value")] };
            }).Nodes[0].ChildGraph!;
            var (nodes, edges) = (child.Nodes.Where(node => node.Id != sprite.Id && !feeds.Contains(node.Id)).ToList(),
                child.Connections.Where(edge => edge.TargetNodeId != sprite.Id && !feeds.Contains(edge.TargetNodeId)).ToList());
            if (draws)
            {
                var card = RenderGraphSchema.WithDefault(Node(RibbonRendererSchema.CpuKindName, (TopologyLayer.DrawParameter, "string", "Line")));
                var (read, parts, size) = (Card(RenderGraphSchema.ParticleCustomKind, "FloatX3", "Side"), Node("BreakVector3"), Node("ScalarToVector2"));
                var inside = card.ChildGraph!;
                var output = inside.Nodes.Single(item => item.Kind.Value == RenderGraphSchema.OutputKind);
                card = card with { ChildGraph = new([.. inside.Nodes, read, parts, size],
                    [.. inside.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                        new(read.Id, parts.Id, "a", "value"), new(parts.Id, size.Id, "a", "z"), new(size.Id, output.Id, "size")]) };
                var (inputs, wires) = RendererInputs.Create(card);
                nodes.AddRange([card, .. inputs]);
                edges.AddRange(wires);
            }
            return ParticleAttributeFixtures.With(system with
            {
                ChildGraph = new(nodes, edges),
                Parameters = [.. system.Parameters!, new(TopologyLayer.ProducerParameter, "string", JsonSerializer.SerializeToElement(name))]
            }, ("Before", "FloatX2"), ("Side", "FloatX3"));
        }
        var source = Node("TopologySource", (TopologyLayer.SourceParameter, "string", "Row 1"));
        var (chain, line) = (Node("TopologyChain"), Node("TopologyOutput", (TopologyLayer.OutputParameter, "string", "Line")));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        return new([Row("Row 1", owner == 1), .. owner == 1 ? Array.Empty<GraphNodeSnapshot>() : [Row("Row 2", true)],
            new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory, ChildGraph: new([source, chain, line],
                [new(source.Id, chain.Id, TopologyLayer.DrawPort), new(chain.Id, line.Id, TopologyLayer.DrawPort)]))], []);
    }

    private static void VerifyRibbon()
    {
        var seen = 0;
        ConstrainPointsTests.Frames(SpawnableGroupPackage.Compile(Ribbon(1)), 3, (frame, vertices, counts) =>
        {
            for (var vertex = 0; vertex < counts.Vertices; vertex++, seen++)
            {
                var (x, y) = (Marshal.PtrToStructure<float>(vertices + vertex * 36), Marshal.PtrToStructure<float>(vertices + vertex * 36 + 4));
                Require(Math.Abs(Math.Abs(y) - (x + 2)) < 1e-3, $"Frame {frame}: the ribbon at {x:0.###} is as wide as its particle's number ({2 * Math.Abs(y):0.###}).");
            }
        });
        Require(seen >= 6, "The ribbon of three particles is drawn.");
        Fails("A Ribbon card that draws another particle's line", "does not join the particles of the CPU Particle that the card is in", Ribbon(2));
    }

    private static void Fails(string label, string part, GraphSnapshot graph, Guid? at = null)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error)
        {
            Require(error.Message.Contains(part, StringComparison.Ordinal), $"{label} must say '{part}': {error.Message}");
            Require(at is null || NodeAvailability.TryGetNode(error, out var id, out var path) && id == at && path.Count >= 2, label + ": the error points at the card.");
            return;
        }
        throw new InvalidOperationException(label + " must be an error that says: " + part);
    }

    private static void VerifyErrors()
    {
        const string old = "choose the attribute by its name";
        GraphSnapshot Update(GraphNodeSnapshot card, string? port, string to = "life", params (string, string)[] attributes) => ParticleAttributeFixtures.With(
            ParticleGoalTests.Edit(ParticleGoalTests.Container(), update: stage => stage with { Nodes = [.. stage.Nodes, card],
                Connections = [.. stage.Connections.Where(edge => edge.TargetPortId != to), new(card.Id, Of(stage, "CpuParticleAttributesOutput").Id, to, port)] }), attributes);
        var gone = Card("CpuParticleReadAttribute", "Float", "Gone");
        Fails("An unknown name", "it has: Heat", Update(gone, "value", attributes: ("Heat", "Float")), gone.Id);
        Fails("Another type", "is Color", WithList(Update(gone, "value", attributes: ("Gone", "Float")), new ParticleAttribute("Gone", "Color")), gone.Id);
        var none = Card("CpuParticleReadAttribute", "Float", "");
        Fails("No name", "names no custom attribute", Update(none, "value"), none.Id);
        var number = Node("CpuParticleCustomRead", ("slot", "int", 3));
        Fails("The numbered card of an older preview", old, Update(number, "value"), number.Id);
        var stageInput = Node("CpuParticleAttributesInput", ("customCount", "int", 2));
        Fails("A numbered pin of an older preview", old, Update(stageInput, "custom1"), stageInput.Id);
        Fails("Two of one name", "Two custom attributes are named", WithList(ParticleGoalTests.Container(), new("A", "Float"), new("A", "Color")));

        // Another list on the particle, and the cards as they were.
        static GraphSnapshot WithList(GraphSnapshot graph, params ParticleAttribute[] attributes) => graph with { Nodes = [.. graph.Nodes.Select(node =>
            !CpuParticleSchema.IsContainer(node.Kind) ? node : node with { Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != ParticleAttributeSchema.List), ParticleAttributeSchema.Write(attributes)] })] };
    }

    private static (GraphWorkspaceViewModel Graph, UndoRedoManager History, Guid Particle) Workspace()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        return (graph, history, graph.CreateNode(Kind("CpuParticle")).Id);
    }

    private static void Open(GraphWorkspaceViewModel graph, Guid particle, string stage) => Require(graph.EnterGraph(graph.GetNode(particle)) &&
        graph.EnterGraph(graph.Nodes.Single(node => node.Definition.TypeName == stage)), "The stage opens.");

    private static void VerifyAuthoring()
    {
        var (graph, history, particle) = Workspace();
        graph.EditParticleAttributes(graph.GetNode(particle), [new("Heat", "Float"), new("Glow", "Color")]);
        Open(graph, particle, "CpuParticleUpdate");
        var (input, read, write) = (graph.CreateNode(Kind("CpuParticleAttributesInput")), graph.CreateNode(Kind("CpuParticleReadAttribute")), graph.CreateNode(Kind("CpuParticleSetAttribute")));
        Require(input.Definition.GetOutputPortType("attribute:Heat") == "Float" && input.Definition.GetOutputPortType("attribute:Glow") == "Color", "A new Stage Input has a pin for each attribute.");
        var choices = read.InlineParameters.Single(item => item.Id == "attribute").StringChoices.Select(choice => choice.Value).ToArray();
        Require(choices.SequenceEqual(["", "Heat", "Glow"]), "The card offers the particle's attributes: " + string.Join(", ", choices));
        void Choose(GraphNodeViewModel node, string name) => graph.SetParameter(node, "attribute", JsonSerializer.SerializeToElement(name));
        Choose(read, "Glow"); Choose(write, "Glow");
        Require(read.Definition.GetOutputPortType("value") == "Color" && write.Definition.GetInputPortType("value") == "Color" &&
            write.InlineParameters.Single(item => item.Id == "value").Type == "color" && read.InlineParameters.All(item => item.Id != "type"), "The cards take the attribute's type.");
        Require(read.DisplayName.EndsWith(": Glow", StringComparison.Ordinal), "The closed card says the name: " + read.DisplayName);
        Require(graph.TryConnectNodes(read, write, out var error, "value", "value"), error ?? "");
        Guid[] ids = [input.Id, read.Id, write.Id];
        GraphNodeViewModel At(int index) => graph.GetNode(ids[index]);
        var before = graph.CreateSnapshot();

        graph.EditParticleAttributes(At(0), [new("Heat", "Float"), new("Light", "Color")], ("Glow", "Light"));
        Require(ParticleAttributeSchema.NameOf(At(1).Parameters) == "Light" && ParticleAttributeSchema.NameOf(At(2).Parameters) == "Light" && At(0).Definition.GetOutputPortType("attribute:Light") == "Color" &&
            graph.Connections.Any(edge => edge.Source == At(1)), "A new name goes to every card, and the wires stay.");
        graph.EditParticleAttributes(At(0), [new("Heat", "Float"), new("Light", "FloatX3")]);
        Require(At(1).Definition.GetOutputPortType("value") == "FloatX3" && graph.Connections.All(edge => edge.Source != At(1)), "A new type goes to every card, without the wires that do not fit.");
        history.Undo(); history.Undo();
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Each change is one undo step.");
        Choose(At(1), "Heat");
        Require(At(1).Definition.GetOutputPortType("value") == "Float" && graph.Connections.All(edge => edge.Source != At(1)), "Another attribute of another type drops the wire.");
        history.Undo();
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo brings the choice and the wire back.");

        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        Require(GraphSnapshot.ContentEquals(graph.CreateSnapshot(), ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph), "Attributes survive save and load.");
        graph.SetParameter(At(0), "attributes", JsonSerializer.SerializeToElement("[{\"name\":\"Heat\",\"type\":\"Bool\"}]"));
        Require(graph.AttributeParticle(At(0)) is { } set && ParticleAttributeSchema.Read(set.Parameters).SequenceEqual([new("Heat", "Bool")]) && At(0).Definition.GetOutputPortType("attribute:Heat") == "Bool",
            "Setting the list as a parameter goes to the particle and its cards too.");
        history.Undo();
        Require(graph.HasParticleAttributes(At(0)) && !graph.HasParticleAttributes(At(1)), "The list is on the stage cards, not on the cards that name one attribute.");
        Require(graph.AttributeParticle(At(0)) is { } around && !ParticleAttributeSchema.IsWritten(around, "Glow"), "A Set without a Signal writes nothing.");
    }

    // Right click: a variable becomes an attribute and back, with its cards, wires and initial value.
    private static void VerifyConversion()
    {
        var (graph, history, particle) = Workspace();
        Open(graph, particle, "CpuParticleUpdate");
        GraphNodeViewModel Add(string kind) => graph.CreateNode(Kind(kind));
        void Edit(GraphNodeViewModel node, string id, object value) => graph.SetParameter(node, id, JsonSerializer.SerializeToElement(value));
        var (variable, read, write, compare, setVelocity) = (Add("Variable"), Add("ReadVariable"), Add("SetVariable"), Add("Compare"), Add("CpuParticleSetVelocity"));
        Edit(variable, "type", "FloatX3"); Edit(variable, "name", "wind"); Edit(variable, "initial", new[] { 1d, 2, 3 });
        Edit(read, "name", "wind"); Edit(write, "name", "wind"); Edit(write, "value", new[] { 4d, 5, 6 });
        Require(graph.TryConnectNodes(compare, write, out var error, "signal", "event") && graph.TryConnectNodes(read, setVelocity, out error, "value", "value"), error ?? "");
        Require(graph.VariableConversion(variable) is not null && graph.VariableConversion(read) is null && graph.VariableConversion(compare) is null, "The Variable card offers it.");
        var before = graph.CreateSnapshot();
        var (wires, readId, writeId) = (graph.Connections.Count, read.Id, write.Id);
        graph.ConvertVariable(variable);
        GraphNodeSnapshot Now() => graph.AttributeParticle(graph.GetNode(graph.Nodes.First(node => node.Definition.TypeName == "CpuParticleAttributesInput").Id))!;
        graph.CreateNode(Kind("CpuParticleAttributesInput"));
        Require(ParticleAttributeSchema.Read(Now().Parameters).SequenceEqual([new("wind", "FloatX3")]) && graph.Connections.Count == wires &&
            graph.GetNode(readId).Definition.TypeName == "CpuParticleReadAttribute" && graph.GetNode(writeId).Definition.TypeName == "CpuParticleSetAttribute" &&
            graph.Nodes.All(node => !node.IsVariable), "The variable is an attribute, the cards name it, and the wires stay.");
        Require(graph.GetNode(writeId).Parameters!.Single(item => item.Id == "value").Value.EnumerateArray().Select(item => item.GetDouble()).SequenceEqual([4, 5, 6]), "The value on the Set card stays.");
        var spawn = Now().ChildGraph!.Nodes.Single(node => node.Kind == Kind("CpuParticleSpawn")).ChildGraph!;
        var start = spawn.Nodes.Single(node => ParticleAttributeSchema.IsSet(node.Kind));
        Require(VariableSchema.Numbers(start, "value").SequenceEqual([1, 2, 3]) && spawn.Connections.Any(edge => edge.TargetNodeId == start.Id), "Spawn writes the initial value.");
        graph.ConvertVariable(graph.GetNode(readId));
        var back = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == "Variable");
        Require(VariableSchema.NameOf(back.Parameters, back.BaseDefinition.Kind) == "wind" && back.Parameters!.Single(item => item.Id == "initial").Value.EnumerateArray().Select(item => item.GetDouble()).SequenceEqual([1, 2, 3]) &&
            graph.GetNode(readId).Definition.TypeName == "ReadVariable" && graph.Connections.Count == wires && ParticleAttributeSchema.Read(Now().Parameters).Count == 0,
            "The attribute is a variable again, with its initial value.");
        history.Undo();
        var input = graph.Nodes.First(node => node.Definition.TypeName == "CpuParticleAttributesInput");
        Require(graph.TryConnectNodes(input, graph.CreateNode(Kind("CpuParticleSetPosition")), out error, "value", ParticleAttributeFixtures.Pin("wind")), error ?? "");
        try { graph.ConvertVariable(graph.GetNode(readId)); throw new InvalidOperationException("A pin still reads the attribute."); }
        catch (InvalidOperationException refused) when (refused.InnerException is ParticleAttributeConversion.RefusedException { Key: "ParticleAttribute.Convert.Used" }) { }
        while (history.CanUndo && !GraphSnapshot.ContentEquals(before, graph.CreateSnapshot())) history.Undo();
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Undo brings the variable back.");
        // The renderer reads the attribute by its name.
        var rendered = ParticleAttributeFixtures.With(Rendered("Glow", "Color", ("Glow", "Color")).Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)), ("Glow", "Color"));
        Require(LiberaFx.Services.Assets.ParticleAttributeReaders.First(new([rendered], []), rendered, "Glow", "attribute:Glow") is not null &&
            LiberaFx.Services.Assets.ParticleAttributeReaders.First(new([rendered], []), rendered, "Heat", "attribute:Heat") is null, "A Render Graph that reads the attribute is found.");
    }

    private static void Settle(Window window)
    {
        for (var turn = 0; turn < 3; turn++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
    }

    private static void VerifyList()
    {
        var (graph, history, particle) = Workspace();
        var view = new ParticleAttributesView(graph, particle);
        var window = new Window { Content = view, Width = 480, Height = 500, ShowActivated = false };
        window.Show();
        try
        {
            T[] All<T>(string name) where T : Control => [.. view.GetVisualDescendants().OfType<T>().Where(item => item.Name == name)];
            IReadOnlyList<ParticleAttribute> List() => ParticleAttributeSchema.Read(graph.GetNode(particle).Parameters);
            void Click(string name, int row = 0) { All<Button>(name)[row].RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Settle(window); }
            Settle(window);
            Click("ParticleAttributeAdd"); Click("ParticleAttributeAdd");
            Require(List().SequenceEqual([new("Attribute 1", "Float"), new("Attribute 2", "Float")]) && All<TextBox>("ParticleAttributeName").Length == 2, "+ Add adds an attribute with a name of its own.");
            All<ComboBox>("ParticleAttributeType")[1].SelectedIndex = 4; Settle(window);
            Require(List()[1].Type == "Color", "The type is chosen in the list.");
            var name = All<TextBox>("ParticleAttributeName")[0];
            name.Text = "Attribute 2"; name.RaiseEvent(new Avalonia.Input.KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Avalonia.Input.Key.Enter }); Settle(window);
            Require(List()[0].Name == "Attribute 1" && All<TextBlock>("ParticleAttributeError")[0].IsVisible, "A name that is taken is refused, with the reason.");
            name.Text = "Heat"; name.RaiseEvent(new Avalonia.Input.KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Avalonia.Input.Key.Enter }); Settle(window);
            Require(List()[0].Name == "Heat", "Enter takes the new name.");
            Click("ParticleAttributeRemove");
            Require(List().SequenceEqual([new("Attribute 2", "Color")]), "× removes the attribute.");
            history.Undo(); Settle(window);
            Require(List().Count == 2 && All<TextBox>("ParticleAttributeName")[0].Text == "Heat", "Undo brings it back, and the list shows it.");
        }
        finally { window.Close(); }
    }

    /// <summary>--particle-attributes &lt;directory&gt;: a picture of the list in English and Japanese.</summary>
    public static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = "Dark" });
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                var (graph, _, particle) = Workspace();
                graph.EditParticleAttributes(graph.GetNode(particle), [new("Broken for", "Float"), new("Glow", "Color"), new("Target", "FloatX3")]);
                Open(graph, particle, "CpuParticleUpdate");
                foreach (var node in graph.Nodes.ToArray()) graph.DeleteNode(node);
                GraphNodeViewModel Add(string kind, double x, double y) { var node = graph.CreateNode(Kind(kind), x, y); node.IsDetailsExpanded = true; return node; }
                var (input, read, write) = (Add("CpuParticleAttributesInput", 30, 40), Add("CpuParticleReadAttribute", 420, 40), Add("CpuParticleSetAttribute", 420, 300));
                foreach (var node in new[] { read, write }) graph.SetParameter(node, "attribute", JsonSerializer.SerializeToElement("Glow"));
                var panel = new Grid { ColumnDefinitions = new ColumnDefinitions("*,360") };
                var list = new Border { Padding = new Thickness(12), Child = new ParticleAttributesView(graph, input.Id) };
                Grid.SetColumn(list, 1);
                panel.Children.AddRange([new GraphEditorView { DataContext = graph }, list]);
                var window = new Window { Content = panel, Width = 1200, Height = 700, ShowActivated = false };
                window.Show();
                try
                {
                    for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(20); }
                    using var bitmap = new RenderTargetBitmap(new PixelSize(1200, 700));
                    bitmap.Render(panel);
                    bitmap.Save(Path.Combine(directory, $"particle-attributes-{id}.png"), PngBitmapEncoderOptions.Default);
                }
                finally { window.Close(); }
            }
        }
        finally { (text.SelectedNodeLanguage, text.SelectedLanguage) = (nodes, language); }
    }
}
