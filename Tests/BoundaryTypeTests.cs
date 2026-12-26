using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using ModelContextProtocol;
using static ValueLogicTests;

/// <summary>
/// #361: the inputs and outputs of groups, Spawnable Groups and particles are one card each. Its first wire or its author gives it a type;
/// what fits the type stays, the rest is named, and one undo brings everything back.
/// </summary>
internal static class BoundaryTypeTests
{
    public static void Run()
    {
        VerifyFamilies();
        VerifyLists();
        VerifyFirstWire();
        VerifyMathAndOuterWires();
        VerifyChosenType();
        VerifyValues();
        VerifyExposed();
        VerifySignals();
        VerifyParticlesAndEmission();
        VerifyCopies();
        VerifyWireSearch();
        VerifyInspector();
        VerifyMcp();
        Console.WriteLine("Input and output cards: one entry for each, the type of the first wire, a chosen type, undo, copies and MCP passed.");
    }

    private static GraphWorkspaceViewModel Inside(string owner, out GraphNodeViewModel group)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        group = graph.CreateNode(Kind(owner));
        Require(graph.EnterGraph(group), $"{owner} opens.");
        return graph;
    }

    private static GraphNodeViewModel At(GraphWorkspaceViewModel graph, GraphNodeViewModel node) => graph.GetNode(node.Id);
    private static string TypeOf(GraphWorkspaceViewModel graph, GraphNodeViewModel node) => At(graph, node).PortType;
    private static bool Wire(GraphWorkspaceViewModel graph, GraphNodeViewModel source, GraphNodeViewModel target, out string? error, string? port = null, string? from = null) =>
        graph.TryConnectNodes(At(graph, source), At(graph, target), out error, port, from, replaceExisting: true, allowAutoConversion: true);
    private static JsonElement Json(object value) => JsonSerializer.SerializeToElement(value);
    private static string Saved(GraphWorkspaceViewModel graph, GraphNodeViewModel node) => At(graph, node).Parameters?.FirstOrDefault(item => item.Id == "value")?.Value.GetRawText() ?? "";

    private static void VerifyFamilies()
    {
        var families = BoundaryTypes.All.ToDictionary(family => family.Name, family => family.Variants.Where(item => !GraphEnumBranchSchema.IsEnumPort(item.PortType)).Select(item => item.PortType).ToArray());
        string[] all = ["Float", "Int32", "Bool", "FloatX2", "FloatX3", "FloatX4", "Color", "Matrix", "Signal"], spawn = [.. all.Where(type => type != "Int32")];
        string[] particle = ["Float", "Bool", "FloatX3", "FloatX4", "Signal"];
        Require(families.Count == 6 && families["Group Input"].SequenceEqual(all) && families["Group Output"].SequenceEqual(all) && families["Spawn Input"].SequenceEqual(spawn) &&
            families["Group Output (Spawnable)"].SequenceEqual(spawn) && families["Particle Input"].SequenceEqual(particle) && families["Particle Output"].SequenceEqual(particle),
            "Every type of an input or output card is in one family: " + string.Join("; ", families.Select(item => item.Key + ": " + string.Join(", ", item.Value))));
        var boundaries = GraphNodeDefinition.Core.Where(definition => (GroupBoundarySchema.IsInput(definition.Kind) || GroupBoundarySchema.IsOutput(definition.Kind) ||
            SpawnableGroupSchema.IsInput(definition.Kind) || SpawnableGroupSchema.IsOutput(definition.Kind) || SpawnableGroupSchema.IsSignalInput(definition.Kind) ||
            SpawnableGroupSchema.IsSignalOutput(definition.Kind) || CpuParticleSchema.IsBoundary(definition.Kind)) && !CpuParticleSchema.IsRendererInput(definition.Kind)).ToArray();
        Require(boundaries.Length > 40 && boundaries.All(definition => BoundaryTypes.TryFamily(definition.Kind, out _)), "No input or output card is outside the families: " +
            string.Join(", ", boundaries.Where(definition => !BoundaryTypes.TryFamily(definition.Kind, out _)).Select(definition => definition.TypeName)));
    }

    private static void VerifyLists()
    {
        var entries = NodeCatalogViewModel.BuildEntries(new GraphWorkspaceViewModel(new UndoRedoManager()), null, null);
        var shown = entries.Where(entry => BoundaryTypes.TryFamily(new(entry.KindName), out _)).ToArray();
        Require(shown.Length == 6 && shown.Select(entry => entry.Name).ToHashSet().Count == 6, "The lists have one entry for each input or output: " + string.Join(", ", shown.Select(entry => entry.Name)));
        Require(!entries.Any(entry => GraphNodeDefinition.Find(new(entry.KindName))?.TypeName is { } name && (name.StartsWith("CpuParticleReadById", StringComparison.Ordinal) && name != "CpuParticleReadById" ||
            name.StartsWith("CpuParticleWorldField", StringComparison.Ordinal) && name != "CpuParticleWorldField" || name.StartsWith("CpuParticleSetMaterial", StringComparison.Ordinal) && name != "CpuParticleSetMaterial")),
            "Read Particle By ID, World Field and Set Material Param are one entry each.");
        // The name of each old card finds the one entry, in both languages.
        foreach (var family in BoundaryTypes.All)
            foreach (var type in family.Variants)
                foreach (var name in new[] { type.Name, type.TypeName, LocalizationService.Shared.GetEnglishOrDefault(type.DisplayNameKey, type.Name) }.Append(
                    GraphEnumBranchSchema.TryGetEnumDefinition(type.Kind, out var enumeration) ? enumeration.Name : type.Name))
                    Require(NodeCatalogViewModel.GroupEntries(shown, name).SelectMany(group => group.Nodes).Any(entry => entry.KindName == family.Base.Value), $"'{name}' finds {family.Name}.");
        foreach (var name in new[] { "Group 入力 (Vector3)", "Group 出力 (Signal)", "スポーン入力（Color）", "パーティクル Vector3 入力" })
            Require(NodeCatalogViewModel.GroupEntries(shown, name).Count > 0, $"'{name}' finds its card.");
    }

    private static void VerifyFirstWire()
    {
        var graph = Inside("GraphGroup", out var group);
        var (vector, output, input, number) = (graph.CreateNode(GraphNodeKind.FloatX3), graph.CreateNode(Kind("GroupOutputFloat")), graph.CreateNode(Kind("GroupInputFloat")), graph.CreateNode(GraphNodeKind.Float));
        Require(!graph.TryConnectNodes(vector, output, out _), "Without the choice of an author no card changes its type.");
        var before = graph.CreateSnapshot();
        graph.BeginConnection(vector);
        graph.CompleteConnection(output);
        Require(TypeOf(graph, output) == "FloatX3" && graph.Connections.Count == 1 && graph.Nodes.Count == 4 && graph.TypeProblems.Count == 0, "Group Output takes the type of its first wire.");
        Require(graph.ConnectionStatus.Contains("Vector 3"), "The status line says the type: " + graph.ConnectionStatus);
        var after = graph.CreateSnapshot();
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo takes the wire and the type back.");
        Require(graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Redo brings both.");
        // With a wire the card has its type: another one converts, as for every node.
        Require(Wire(graph, number, output, out var error) && TypeOf(graph, output) == "FloatX3" && graph.Nodes.Any(node => node.BaseDefinition.Kind.Value == "ScalarToVector3") || error is null && TypeOf(graph, output) == "Float",
            "Replacing the only wire gives a type again or converts: " + error);
        // A Group Input from its output side and from its default.
        var cross = graph.CreateNode(Kind("CrossVector3"));
        Require(Wire(graph, input, cross, out error, "a") && TypeOf(graph, input) == "FloatX3", "Group Input takes the type of the pin that reads it: " + error);
        var second = graph.CreateNode(Kind("LengthVector3"));
        Require(Wire(graph, input, second, out error, second.Definition.InputPorts?.FirstOrDefault()?.Id) && TypeOf(graph, input) == "FloatX3", "A second wire of the type: " + error);
        var preset = graph.CreateNode(Kind("GroupInputFloat"));
        Require(Wire(graph, vector, preset, out error, "value") && TypeOf(graph, preset) == "FloatX3", "The default wire gives a type too: " + error);
        // Of two cards the target changes.
        var (from, to) = (graph.CreateNode(Kind("GroupInputColor")), graph.CreateNode(Kind("GroupOutputFloat")));
        Require(Wire(graph, from, to, out error) && TypeOf(graph, from) == "Color" && TypeOf(graph, to) == "Color", "Of two cards the target takes the type: " + error);
        // An enumeration.
        var enumeration = GraphEnumDefinition.All.Values.First();
        var (choice, chosen) = (graph.CreateNode(new(GraphEnumBranchSchema.ValueKind(enumeration.TypeId))), graph.CreateNode(Kind("GroupOutputFloat")));
        Require(Wire(graph, choice, chosen, out error, from: "value") || Wire(graph, choice, chosen, out error), "An enumeration: " + error);
        Require(TypeOf(graph, chosen) == GraphEnumBranchSchema.EnumPortType(enumeration.TypeId), "Group Output takes an enumeration.");
        Require(graph.TypeProblems.Count == 0, "No wire has a type problem.");
    }

    private static void VerifyMathAndOuterWires()
    {
        var graph = Inside("GraphGroup", out var group);
        var (add, input, output) = (graph.CreateNode(GraphNodeKind.Add, isPolymorphic: true), graph.CreateNode(Kind("GroupInputFloat")), graph.CreateNode(Kind("GroupOutputVector3")));
        Require(Wire(graph, add, output, out var error) && TypeOf(graph, output) == "FloatX3", "An Add without a wire has no type to give: " + error);
        graph.History.Undo();
        var vector = graph.CreateNode(GraphNodeKind.FloatX2);
        Require(Wire(graph, vector, add, out error, "a") && Wire(graph, input, add, out error, "b") && TypeOf(graph, input) == "Float", "A number still works with every component: " + error);
        Require(Wire(graph, add, output, out error) && TypeOf(graph, output) == "FloatX2" && graph.TypeProblems.Count == 0, "The result of an Add that has a type gives it: " + error);
        // A pin with a wire outside has its type.
        var free = graph.CreateNode(Kind("GroupInputFloat"));
        graph.NavigateToGraph(0);
        var number = graph.CreateNode(GraphNodeKind.Float);
        Require(graph.TryConnectNodes(number, At(graph, group), out error, GroupBoundarySchema.InputPortId(free.Id)), "The outer wire: " + error);
        graph.EnterGraph(At(graph, group));
        var cross = graph.CreateNode(Kind("CrossVector3"));
        Require(Wire(graph, free, cross, out error, "a") && TypeOf(graph, free) == "Float" && graph.Nodes.Any(node => node.BaseDefinition.Kind.Value == "ScalarToVector3"),
            "A pin with a wire outside keeps its type; a conversion comes between: " + error);
    }

    private static void VerifyChosenType()
    {
        var graph = Inside("GraphGroup", out var group);
        var (input, output, half) = (graph.CreateNode(Kind("GroupInputFloat")), graph.CreateNode(Kind("GroupOutputFloat")), graph.CreateNode(GraphNodeKind.Multiply, isPolymorphic: true));
        Require(graph.TryConnectNodes(input, output, out _) && graph.TryConnectNodes(input, half, out _, "a"), "The inner wires.");
        graph.RenameNode(input, "Power");
        graph.NavigateToGraph(0);
        var (source, target) = (graph.CreateNode(GraphNodeKind.Float), graph.CreateNode(GraphNodeKind.Add, isPolymorphic: true));
        Require(graph.TryConnectNodes(source, At(graph, group), out _, GroupBoundarySchema.InputPortId(input.Id)) &&
            graph.TryConnectNodes(At(graph, group), target, out _, "a", GroupBoundarySchema.OutputPortId(output.Id)), "The outer wires.");
        graph.EnterGraph(At(graph, group));
        var before = graph.CreateSnapshot();
        graph.SelectNode(At(graph, input));
        var result = graph.SetBoundaryType(At(graph, input), Kind("GroupInputVector3"))!;
        Require(TypeOf(graph, input) == "FloatX3" && At(graph, input).Name == "Power" && graph.SelectedNode?.Id == input.Id, "The card stays, with its name and the selection.");
        Require(graph.Connections.Single().Target.Id == half.Id && graph.TypeProblems.Count == 0, "The wire that fits stays, the other one goes.");
        Require(result.LostWires.Count == 2 && result.LostWires.Any(wire => wire.Contains("Power → ")) && !result.ValueChanged && graph.ConnectionStatus.Contains("Power"),
            "Both lost wires are named: " + string.Join("; ", result.LostWires) + " / " + graph.ConnectionStatus);
        var changed = graph.CreateSnapshot();
        Require(changed.Connections.Count == 1, "Outside only the wire of the other pin is left.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo brings the type and the wires back.");
        Require(graph.History.Redo() && GraphSnapshot.ContentEquals(changed, graph.CreateSnapshot()), "Redo.");
        // An output that a math node reads outside: the wire follows.
        result = graph.SetBoundaryType(At(graph, output), Kind("GroupOutputVector2"))!;
        Require(result.LostWires.Count == 0 && graph.CreateSnapshot().Connections.Count == 1 && At(graph, output).Name == GraphNodeDefinition.Find(Kind("GroupOutputVector2"))!.Name, "A wire into a math node stays.");
        Require(graph.SetBoundaryType(At(graph, output), Kind("GroupOutputVector2")) is null, "The same type is no edit.");
        Refused(() => graph.SetBoundaryType(At(graph, output), Kind("SpawnOutputFloat")));

        // Behind a reroute.
        var (first, bend, cross) = (graph.CreateNode(Kind("GroupInputVector3")), graph.CreateNode(Kind("Reroute")), graph.CreateNode(Kind("CrossVector3")));
        Require(graph.TryConnectNodes(first, bend, out var error, bend.Definition.InputPorts?.FirstOrDefault()?.Id) && graph.TryConnectNodes(bend, cross, out error, "a"), "The reroute: " + error);
        result = graph.SetBoundaryType(At(graph, first), Kind("GroupInputFloat"))!;
        Require(result.LostWires.Count == 1 && graph.TypeProblems.Count == 0 && graph.Connections.Any(edge => edge.Source.Id == first.Id && edge.Target.Id == bend.Id), "Only the wire behind the reroute goes: " + string.Join("; ", result.LostWires));
    }

    private static void VerifyValues()
    {
        var graph = Inside("GraphGroup", out _);
        void Check(string from, object value, string to, string expected, bool changed)
        {
            var node = graph.CreateNode(Kind("GroupInput" + from));
            graph.SetParameter(node, "value", Json(value));
            var result = graph.SetBoundaryType(At(graph, node), Kind("GroupInput" + to))!;
            Require(Saved(graph, node) == expected && result.ValueChanged == changed, $"{from} {Json(value)} as {to}: '{Saved(graph, node)}', changed {result.ValueChanged}");
        }
        Check("Float", 2.5, "Vector3", "[2.5,2.5,2.5]", false);
        Check("Float", 2.5, "Color", "[2.5,2.5,2.5,1]", false);
        Check("Float", 2.5, "Int32", "2", true);
        Check("Float", 3.0, "Int32", "3", false);
        Check("Float", 1.0, "Bool", "true", false);
        Check("Float", 4.0, "Bool", "true", true);
        Check("Bool", true, "Float", "1", false);
        Check("Vector2", new[] { 1.0, 2 }, "Vector4", "[1,2,0,0]", false);
        Check("Vector3", new[] { 1.0, 2, 3 }, "Color", "[1,2,3,1]", false);
        Check("Vector3", new[] { 1.0, 2, 3 }, "Vector2", "[1,2]", true);
        Check("Vector3", new[] { 1.0, 2, 0 }, "Vector2", "[1,2]", false);
        Check("Color", new[] { 0.5, 0.25, 0, 1 }, "Vector3", "[0.5,0.25,0]", false);
        Check("Vector3", new[] { 4.0, 4, 4 }, "Float", "4", false);
        Check("Vector3", new[] { 1.0, 2, 3 }, "Float", "1", true);
        Check("Float", 2.0, "Matrix", "", true);
        var untouched = graph.CreateNode(Kind("GroupInputFloat"));
        Require(!graph.SetBoundaryType(untouched, Kind("GroupInputMatrix"))!.ValueChanged, "A value that nobody set is nothing to lose.");
    }

    private static void VerifyExposed()
    {
        var graph = Inside("GraphGroup", out var group);
        var input = graph.CreateNode(Kind("GroupInputFloat"));
        graph.PublishGroupParameter(input, "value");
        graph.NavigateToGraph(0);
        var item = At(graph, group).ChildGraph!.ExposedItems!.Single().Id;
        graph.SetGroupInstanceValue(At(graph, group), new(item, [new(Json(7d))]));
        graph.EnterGraph(At(graph, group));
        graph.SetBoundaryType(At(graph, input), Kind("GroupInputVector2"));
        graph.NavigateToGraph(0);
        Require(At(graph, group).GroupOverrides!.Single() is { Components: [{ Value: { } value }] } && value.GetRawText() == "[7,7]" && At(graph, group).ChildGraph!.ExposedItems!.Single().Id == item,
            "The value set on the use follows the type.");
        _ = GroupExposedItems.Materialize(graph.CreateSnapshot());
        graph.EnterGraph(At(graph, group));
        Require(graph.SetBoundaryType(At(graph, input), Kind("GroupInputSignal"))!.ValueChanged, "A Signal has no value.");
        graph.NavigateToGraph(0);
        Require(At(graph, group).GroupOverrides is null && At(graph, group).ChildGraph!.ExposedItems is null or { Count: 0 }, "The item of a value that is gone goes with it.");
        _ = GroupExposedItems.Materialize(graph.CreateSnapshot());
        Require(graph.History.Undo() && At(graph, group).GroupOverrides!.Count == 1, "Undo brings the item back.");
    }

    private static void VerifySignals()
    {
        // The Signal cards of a Spawnable Group have other pins.
        var graph = Inside("SpawnableGroup", out _);
        var start = graph.CreateNode(Kind("OnStart"));
        var output = graph.CreateNode(Kind("SpawnOutputFloat"));
        Require(Wire(graph, start, output, out var error, "a", start.Definition.OutputPorts?.FirstOrDefault()?.Id) && TypeOf(graph, output) == "Signal" && graph.Connections.Single().TargetPortId == "signal",
            "A Signal reaches the output on its Signal pin: " + error);
        var input = graph.CreateNode(Kind("SpawnInputFloat"));
        graph.SetParameter(input, "bindingMode", Json(1));
        graph.SetBoundaryType(At(graph, input), Kind("SpawnInputVector3"));
        Require(At(graph, input).Parameters!.Single(item => item.Id == "bindingMode").Value.GetInt32() == 1, "Live stays with another type.");
        Require(graph.SetBoundaryType(At(graph, input), Kind("SpawnInputSignal"))!.ValueChanged, "A Signal is neither live nor captured, and the result says that something changed.");
        var node = At(graph, input);
        graph.SetSignalKeys(node, [new(Guid.NewGuid(), 1, SignalTimelineMode.Runtime)], "keys");
        Require(graph.SetBoundaryType(At(graph, input), Kind("SpawnInputFloat"))!.ValueChanged && At(graph, input).SignalKeys is null or { Count: 0 }, "The keys of a Signal go with it.");
        // 256 numbers: a Matrix needs 16.
        for (var index = 0; index < 63; ++index) graph.CreateNode(Kind("SpawnInputVector4"));
        Refused(() => graph.SetBoundaryType(At(graph, input), Kind("SpawnInputMatrix")));
    }

    private static void VerifyParticlesAndEmission()
    {
        var graph = Inside("CpuParticle", out var particle);
        var update = graph.Nodes.Single(node => node.BaseDefinition.TypeName == "CpuParticleUpdate");
        Require(graph.EnterGraph(update), "Update opens.");
        var (input, vector, output) = (graph.CreateNode(Kind("CpuParticleInputFloat")), graph.CreateNode(GraphNodeKind.FloatX3), graph.CreateNode(Kind("CpuParticleOutputFloat")));
        Require(Wire(graph, vector, output, out var error) && TypeOf(graph, output) == "FloatX3", "Particle Output takes the type of its wire: " + error);
        var two = graph.CreateNode(GraphNodeKind.FloatX2);
        var other = graph.CreateNode(Kind("CpuParticleOutputFloat"));
        Require(!Wire(graph, two, other, out _) || TypeOf(graph, other) == "Float", "A particle has no output of two numbers.");
        graph.NavigateToGraph(0);
        var number = graph.CreateNode(GraphNodeKind.Float);
        Require(graph.TryConnectNodes(number, At(graph, particle), out error, CpuParticleSchema.PortId(input.Id)), "The pin of the particle: " + error);
        Require(graph.EnterGraph(At(graph, particle)) && graph.EnterGraph(At(graph, update)), "Back to Update.");
        var result = graph.SetBoundaryType(At(graph, input), Kind("CpuParticleInputVector3"))!;
        Require(result.LostWires.Count == 1 && graph.CreateSnapshot().Connections.Count == 0, "The wire two graphs further out goes when it does not fit.");
        Require(graph.History.Undo() && graph.CreateSnapshot().Connections.Count == 1, "Undo.");
        graph.NavigateToGraph(1);
        var emission = graph.Nodes.Single(node => ParticleEmission.IsStage(node.BaseDefinition.Kind));
        Require(graph.EnterGraph(emission), "Emission opens.");
        var requests = graph.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.BaseDefinition.Kind));
        Require(graph.BoundaryChoices(requests).Count == 1, "The number of particles has no other type.");
    }

    private static void VerifyCopies()
    {
        var graph = Inside("GraphGroup", out var group);
        var (vector, output) = (graph.CreateNode(GraphNodeKind.FloatX3), graph.CreateNode(Kind("GroupOutputFloat")));
        Require(Wire(graph, vector, output, out var error), error ?? "");
        graph.PasteSnapshot(graph.CreateCurrentSnapshot(), 400, 400);
        Require(graph.Nodes.Count(node => node.PortType == "FloatX3") == 4 && graph.Connections.Count == 2 && graph.TypeProblems.Count == 0, "A copy has the type and the wire.");
        graph.NavigateToGraph(0);
        graph.PasteSnapshot(new([graph.CreateSnapshot().Nodes.Single()], []), 500, 0);
        Require(graph.Nodes.Count == 2 && graph.Nodes.All(node => node.OutputPorts.All(port => port.PortType == "FloatX3")), "A copied group has the pins.");
    }

    private static void VerifyWireSearch()
    {
        var graph = Inside("GraphGroup", out _);
        var vector = graph.CreateNode(GraphNodeKind.FloatX3, x: 100, y: 100);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 900, Height = 650 };
        window.Show();
        try
        {
            const BindingFlags Inner = BindingFlags.Instance | BindingFlags.NonPublic;
            var pending = typeof(GraphEditorView).GetField("_pendingSearchConnection", Inner)!;
            pending.SetValue(view, Activator.CreateInstance(Nullable.GetUnderlyingType(pending.FieldType) ?? pending.FieldType, vector, null));
            var entries = ((NodeCatalogEntryViewModel[])typeof(GraphEditorView).GetMethod("BuildNodeSearchEntries", Inner)!.Invoke(view, null)!)
                .Where(entry => BoundaryTypes.TryFamily(new(entry.KindName), out _)).ToArray();
            Require(entries.Select(entry => entry.KindName).ToHashSet().SetEquals([Kind("GroupInputFloat").Value, Kind("GroupOutputFloat").Value]), "The loose end of a Vector offers one Group Input and one Group Output.");
            var results = view.GetVisualDescendants().OfType<ListBox>().FirstOrDefault(list => list.Name == "NodeSearchResults") ??
                (ListBox)typeof(GraphEditorView).GetField("NodeSearchResults", Inner | BindingFlags.Public)!.GetValue(view)!;
            var entry = entries.Single(item => item.KindName == Kind("GroupOutputFloat").Value);
            results.ItemsSource = new[] { entry };
            results.SelectedItem = entry;
            typeof(GraphEditorView).GetMethod("AddSearchSelection", Inner)!.Invoke(view, null);
            Require(graph.Nodes.Count == 2 && graph.Connections.Single().Target.PortType == "FloatX3", "The chosen card gets the type of the waiting wire.");
        }
        finally { window.Close(); }
    }

    private static void VerifyInspector()
    {
        var graph = Inside("GraphGroup", out _);
        var input = graph.CreateNode(Kind("GroupInputFloat"));
        var view = new BoundaryTypeView(graph, input.Id);
        var window = new Window { Content = view, Width = 400, Height = 300 };
        window.Show();
        try
        {
            Dispatcher.UIThread.RunJobs();
            ComboBox Box() => view.GetVisualDescendants().OfType<ComboBox>().Single();
            Require(Box().ItemCount == graph.BoundaryChoices(input).Count && Box().SelectedIndex == 0, "The Inspector offers every type.");
            Box().SelectedIndex = 4;
            Dispatcher.UIThread.RunJobs();
            Require(TypeOf(graph, input) == "FloatX3" && Box().SelectedIndex == 4, "The choice is the type of the card.");
            graph.History.Undo();
            Dispatcher.UIThread.RunJobs();
            Require(TypeOf(graph, input) == "Float" && Box().SelectedIndex == 0, "Undo shows the old type.");
        }
        finally { window.Close(); }
    }

    private static void VerifyMcp()
    {
        var graph = Inside("GraphGroup", out _);
        var active = new ActiveGraphProvider(graph);
        var rows = JsonNode.Parse(Pump(LiberaFxMcpTools.ListNodeTypes(active, "GroupInputVector3")))!.AsArray();
        Require(rows.Count == 1 && rows[0]!["kind"]!.ToString() == Kind("GroupInputFloat").Value && rows[0]!["types"]!.AsArray().Any(type => type!["kind"]!.ToString() == Kind("GroupInputVector3").Value),
            "The list has one row, with the kind of each type: " + rows.ToJsonString());
        var created = JsonNode.Parse(Pump(LiberaFxMcpTools.CreateNode(active, "GroupInputVector3")))!["id"]!.ToString();
        Require(graph.GetNode(Guid.Parse(created)).PortType == "FloatX3", "The kind of a type is accepted as before.");
        var output = graph.CreateNode(Kind("GroupOutputFloat"));
        Pump(LiberaFxMcpTools.ConnectNodes(active, created, output.Id.ToString()));
        Require(TypeOf(graph, output) == "FloatX3" && graph.Connections.Count == 1, "connect_nodes gives a card without a wire its type.");
        var result = JsonNode.Parse(Pump(LiberaFxMcpTools.SetNodeType(active, created, "Bool")))!;
        Require(result["lostWires"]!.AsArray().Count == 1 && graph.GetNode(Guid.Parse(created)).PortType == "Bool", "set_node_type names the lost wire: " + result.ToJsonString());
        var enumeration = GraphEnumDefinition.All.Values.First();
        Pump(LiberaFxMcpTools.SetNodeType(active, created, $"enum:{enumeration.TypeId:D}"));
        Require(graph.GetNode(Guid.Parse(created)).PortType == GraphEnumBranchSchema.EnumPortType(enumeration.TypeId), "An enumeration.");
        try { Pump(LiberaFxMcpTools.SetNodeType(active, created, "Texture")); throw new InvalidOperationException("Texture is no type of a card."); }
        catch (McpException error) { Require(error.Message.Contains("FloatX3"), "The refusal names the types: " + error.Message); }
    }

    private static string Pump(Task<string> task)
    {
        while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
        return task.GetAwaiter().GetResult();
    }

    private static void Refused(Action action)
    {
        try { action(); }
        catch (InvalidOperationException) { return; }
        throw new InvalidDataException("The type must be refused.");
    }
}
