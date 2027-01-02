using System.Text.Json;
using LiberaFx.Converter;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>
/// #648: a node whose definition holds what it does, as lines of Carina. Every form that a content can have is in Tests/Fixtures/ContentNodes. Each is laid out by hand too, with the ids
/// that the lines get: the two packages are the same bytes, in the Effect Graph, CPU particles, GPU particles and Render Graphs of both.
/// </summary>
internal static class NodeContentTests
{
    private static readonly string Folder = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures");
    internal static string Nodes => Path.Combine(Folder, "ContentNodes");
    private static IReadOnlyList<GraphNodeDefinition>? _nodes;

    internal static GraphNodeDefinition Node(string name)
    {
        if (_nodes is null)
        {
            _nodes = GraphNodeDefinition.LoadDirectory(Path.Combine(Folder, "ContentNodes"), out var warnings);
            Require(warnings.Count == 0, string.Join("\n", warnings));
        }
        return _nodes.Single(item => item.TypeName == name);
    }

    public static void Run()
    {
        HintsOfferWhatIsOffered();
        EveryContentIsRight();
        SameAsByHand();
        ContentFoldTests.Run();
        EveryChoice();
        IdsAndOrder();
        MistakesNameTheirLine();
        MistakesInTheKernels();
        FilesAreChecked();
        LivePreview();
        WatchedOutputs();
        EditorWires();
        TheGrammarPage();
        Console.WriteLine("PASS content of nodes");
    }

    /// <summary>What the first content of a program costs, part by part: each part is there for every text and is made once.</summary>
    public static void Time()
    {
        void Took(string what, Action run)
        {
            var (clock, methods, compiling) = (System.Diagnostics.Stopwatch.StartNew(), System.Runtime.JitInfo.GetCompiledMethodCount(), System.Runtime.JitInfo.GetCompilationTime());
            run();
            Console.WriteLine($"{clock.Elapsed.TotalMilliseconds,8:F1} ms, {(System.Runtime.JitInfo.GetCompilationTime() - compiling).TotalMilliseconds,6:F1} of them for the JIT of {System.Runtime.JitInfo.GetCompiledMethodCount() - methods,5} methods  {what}");
        }
        Took("the definitions of the standard nodes", () => _ = GraphNodeDefinition.All.Count);
        Took("the definitions of this test", () => _ = Node("Steer"));
        Took("the table of the calls", () => _ = EffectCalls.Find("sin"));
        Took("the words of the types of inputs", () => _ = EffectReader.InputDefinition("GroupInput", "Scalar"));
        Took("the families of the widths", () => _ = GraphPolymorphism.Families.Count());
        Took("the first text of one line", () => _ = CodeText.Read("output a = 1", Guid.NewGuid()));
        Took("the second", () => _ = CodeText.Read("output a = 2", Guid.NewGuid()));
        foreach (var name in new[] { "Steer", "Choose", "Mix", "Inside" }) Took("the content " + name, () => _ = ContentReading.Of(Node(name), new Dictionary<string, JsonElement>(), "Float"));
        Took("the content Inside again", () => _ = ContentReading.Of(Node("Inside"), new Dictionary<string, JsonElement>(), "Float"));
    }

    private static void EveryContentIsRight()
    {
        _ = Node("Steer");
        foreach (var node in GraphNodeDefinition.All.Where(item => item.Content is not null && item.Group != "Broken"))
            Require(ContentReading.Check(node) is { Count: 0 } problems, $"{node.Name}: {string.Join("\n", ContentReading.Check(node))}");
    }

    // ---- The same bytes as by hand

    /// <summary>The cards, one for each form, and the same calculations as lines of the graph. A line has the name of its card and its own, with two _ between.</summary>
    private static readonly string[] Cards =
    [
        "src = vector3(NUMBER, 1, 0)",
        "steer = ContentTests.Steer(start: src, axis: .Z, pivot: .Start)",
        "plain = ContentTests.Steer(start: (1, 2, 3), width: 0.25, axis: .X, pivot: .Center)",
        "line = ContentTests.Choose(number: NUMBER, shape: 'line', steps: 1)",
        "spot = ContentTests.Choose(number: NUMBER, shape: 'dot')",
        "reads = ContentTests.Reads()",
        "wired = ContentTests.Reads(turn: NUMBER)",
        "number = ContentTests.Mix(a: line, b: spot)",
        "wide = ContentTests.Mix(a: steer, b: number, part: reads)",
        "boxed = ContentTests.Mix(b: wide, part: wired)",
        "echo = ContentTests.Echo(value: steer.length)",
        "inside = ContentTests.Inside(number: echo, shape: 'circle')",
        "bothSums = addVector3(boxed, inside)",
        "final = addVector3(bothSums, plain)"
    ];

    private static readonly string[] ByHand =
    [
        "src = vector3(NUMBER, 1, 0)",
        "steer__frame = twoPointTransform(start: src, end: (0, 2, 1), width: 0.5, lengthAxis: .Z, pivot: .Start)",
        "steer = transformPoint(matrix: steer__frame, point: (0.1, 0.2, 0.3))",
        "steer__length = 3", // a line that is a plain number is a node, as in every text
        "`steer__output Length#2` = steer__length * 0.5",
        "plain__frame = twoPointTransform(start: (1, 2, 3), end: (0, 2, 1), width: 0.25, lengthAxis: .X, pivot: .Center)",
        "plain = transformPoint(matrix: plain__frame, point: (0.1, 0.2, 0.3))",
        "line__turned = NUMBER * 2",
        "spot__turned = NUMBER + 3",
        "spot__strong = spot__turned * 0.5",
        "`reads__Turn#default#2` = time()",
        "`reads__Turn#default` = `reads__Turn#default#2` * 2",
        "`reads__Where#default` = vector3(`reads__Turn#default`, 1, 2)",
        "reads__long = lengthVector3(`reads__Where#default`)",
        "reads__sum = reads__long + `reads__Turn#default`",
        "`wired__Where#default` = vector3(NUMBER, 1, 2)",
        "wired__long = lengthVector3(`wired__Where#default`)",
        "wired__sum = wired__long + NUMBER",
        "number__way = spot__strong - line__turned",
        "number__part = number__way * 0.5",
        "number__sum = line__turned + number__part",
        "`wide__b#wide` = scalarToVector3(number__sum)",
        "wide__way = `wide__b#wide` - steer",
        "wide__part = wide__way * reads__sum",
        "wide__sum = steer + wide__part",
        "boxed__a = constantVector3((0, 0, 0))",
        "boxed__way = wide__sum - boxed__a",
        "boxed__part = boxed__way * wired__sum",
        "boxed__sum = boxed__a + boxed__part",
        "inside__side = constantVector3((0, 1, 0))",
        "inside__sin = sin(`steer__output Length#2`)",
        "inside__strong = inside__sin * 0.5",
        "`inside__b#wide` = scalarToVector3(inside__strong)",
        "inside__way = `inside__b#wide` - inside__side",
        "inside__part = inside__way * 0.25",
        "inside__sum = inside__side + inside__part",
        "bothSums = addVector3(boxed__sum, inside__sum)",
        "final = addVector3(bothSums, plain)"
    ];

    internal static readonly (string File, string Graph)[] Places =
    [
        ("ContentInTheEffectGraph", "main"), ("ContentInCpuParticles", "Fountain/update"), ("ContentInCpuParticles", "Fountain/spawn"), ("ContentInGpuParticles", "GpuCurl100k/update"),
        ("ContentInGpuParticles", "GpuCurl100k/spawn"), ("ContentInACpuRenderGraph", "Fountain/proceduralGlow"), ("ContentInAGpuRenderGraph", "GpuCurl100k/gpuSpriteRenderer")
    ];

    /// <summary>One of the effects with these lines in one of its graphs, and with what they calculate in the place of what was there.</summary>
    internal static GraphSnapshot Host((string File, string Graph) place, IReadOnlyList<string> lines, IReadOnlyDictionary<string, Guid>? ids = null, string last = "final")
    {
        _ = Node("Steer"); // the definitions are known from here on
        var file = EffectFile.Read(File.ReadAllText(Path.Combine(Folder, "Nodes", place.File + ".lfxproj")));
        var graph = file.Graphs[place.Graph];
        var number = place.Graph == "main" ? "age1" : "numberA";
        for (var index = 0; index < graph.Code.Count; index++)
            graph.Code[index] = place.Graph == "main" ? graph.Code[index].Replace("vector3(age1, 1, 0)", $"addVector3({last}, (0, 1, 0))") : graph.Code[index].Replace("moved20,", last + ",").Replace("moved20)", last + ")");
        Require(graph.Code.Any(line => line.Contains(last, StringComparison.Ordinal)), place + ": nothing reads the lines.");
        graph.Code.AddRange(lines.Select(line => line.Replace("NUMBER", number, StringComparison.Ordinal)));
        foreach (var (name, id) in ids ?? new Dictionary<string, Guid>()) graph.Ids[name] = id;
        var read = EffectReader.Read(file);
        Require(read.Problems.Count == 0, $"{place}: {string.Join("; ", read.Problems)}");
        return new GroupCompilationResolver([]).Resolve(read.Graph, "content.lfxproj") with { AssetId = read.Graph.AssetId };
    }

    internal static Guid Given(string name) => new(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(name)).AsSpan(0, 16));

    private static Dictionary<string, Guid> CardIds() => Cards.Select(line => line[..line.IndexOf(' ')]).ToDictionary(name => name, Given);

    private static Dictionary<string, Guid> LineIds()
    {
        var ids = CardIds();
        Guid Line(string card, string node, string line) => NodeContent.Id(Node(node), ids.GetValueOrDefault(card, Given(card)), line);
        void Add(string name, string card, string node, string line) => ids[name] = Line(card, node, line);
        foreach (var card in new[] { "steer", "plain" }) Add(card + "__frame", card, "Steer", "frame");
        Add("steer__length", "steer", "Steer", "length");
        Add("steer__output Length#2", "steer", "Steer", "Length#2");
        foreach (var card in new[] { "line", "spot" }) Add(card + "__turned", card, "Choose", "turned");
        Add("spot__strong", "spot", "Choose", "strong");
        Add("reads__Turn#default#2", "reads", "Reads", "Turn#2");
        Add("reads__Turn#default", "reads", "Reads", "Turn#3");
        foreach (var card in new[] { "reads", "wired" })
        {
            Add(card + "__Where#default", card, "Reads", "Where#2");
            Add(card + "__long", card, "Reads", "Value#2");
            Add(card + "__sum", card, "Reads", "Value#3");
        }
        foreach (var card in new[] { "number", "wide", "boxed" })
        {
            Add(card + "__way", card, "Mix", "way");
            Add(card + "__part", card, "Mix", "Value#2");
            Add(card + "__sum", card, "Mix", "Value#3");
        }
        Add("wide__b#wide", "wide", "Mix", "b#wide");
        Add("boxed__a", "boxed", "Mix", "a");
        Add("inside__side", "inside", "Inside", "side");
        var (bent, spread) = (Line("inside", "Inside", "bent"), Line("inside", "Inside", "spread"));
        ids["inside__sin"] = NodeContent.Id(Node("Choose"), bent, "turned");
        ids["inside__strong"] = NodeContent.Id(Node("Choose"), bent, "strong");
        foreach (var (name, line) in new[] { ("b#wide", "b#wide"), ("way", "way"), ("part", "Value#2"), ("sum", "Value#3") }) ids["inside__" + name] = NodeContent.Id(Node("Mix"), spread, line);
        return ids;
    }

    internal static byte[] Package(GraphSnapshot graph) => [.. EnginePackageExport.Compile(graph, "content").SelectMany(package => package.Bytes)]; // one for each engine

    /// <summary>The lines, each with its card, as a conversion has them.</summary>
    internal static GraphSnapshot Marked(GraphSnapshot graph)
    {
        var owners = new Dictionary<Guid, NodeContent.Owner>();
        graph = NodeContent.Expand(graph, owners);
        return ContentCards.Mark(graph, owners);
    }

    internal static GraphSnapshot InOrder(GraphSnapshot graph, GraphSnapshot like)
    {
        var (places, wires) = (like.Nodes.Select((node, index) => (node, index)).ToDictionary(item => item.node.Id, item => item.index), like.Connections.Select((wire, index) => (wire, index)).ToDictionary(item => item.wire, item => item.index));
        return graph with
        {
            Nodes = [.. graph.Nodes.OrderBy(node => places[node.Id]).Select(node => node with
            {
                ContentCard = like.Nodes[places[node.Id]].ContentCard, ChildGraph = node.ChildGraph is { } child ? InOrder(child, like.Nodes[places[node.Id]].ChildGraph!) : null
            })],
            Connections = [.. graph.Connections.OrderBy(wire => wires[wire])]
        };
    }

    private static void SameAsByHand()
    {
        foreach (var place in Places)
        {
            var (cards, hand) = (Host(place, Cards, CardIds()), Host(place, ByHand, LineIds()));
            string Nodes(GraphSnapshot graph)
            {
                var found = Everything(NodeContent.Expand(graph)).ToArray();
                return string.Join("\n", found.SelectMany(item => item.Nodes).Select(node => $"{node.Id} {node.Kind} {string.Join(", ", (node.Parameters ?? []).OrderBy(own => own.Id, StringComparer.Ordinal).Select(own => own.Id + "=" + JsonSerializer.Serialize(own.Value)))}").Order(StringComparer.Ordinal)) + "\n" +
                    string.Join("\n", found.SelectMany(item => item.Connections).Select(wire => wire.ToString()).Order(StringComparer.Ordinal));
            }
            var (made, wanted) = (Nodes(cards).Split('\n'), Nodes(hand).Split('\n'));
            Require(made.SequenceEqual(wanted), $"{place}: other nodes.\n  only from the cards:\n    {string.Join("\n    ", made.Except(wanted))}\n  only by hand:\n    {string.Join("\n    ", wanted.Except(made))}");
            // The order of the cards is that of the instructions in a kernel, so it has to be the same too.
            // The lines by hand are marked as those of a card, or what is fixed in them would stay an instruction (#648, step 5c).
            Require(Package(cards).AsSpan().SequenceEqual(Package(InOrder(hand, Marked(cards)))), $"{place}: the package is another one than by hand.");
            foreach (var engine in EnginePackageExport.Compile(cards, "content"))
                if (SpawnableGroupPackageBinary.Deserialize(engine.Bytes).RootGpuPrograms is { Length: > 0 } programs)
                    Require(!System.Text.Encoding.UTF8.GetString(programs).Contains("\"cards\"", StringComparison.OrdinalIgnoreCase), $"{place}: the mark of the cards is in a package.");
            // Without the mark they are cards of their own, and keep each instruction.
            Require(ContentFoldTests.Folds(place) != Package(cards).AsSpan().SequenceEqual(Package(InOrder(hand, NodeContent.Expand(cards)))), $"{place}: cards without a content have to keep their instructions.");
        }
        Console.WriteLine($"PASS a content is the same bytes as its lines by hand in {Places.Length} graphs");
    }

    /// <summary>The cards in each place, and the same by hand, for <see cref="IrOwnerTests"/>.</summary>
    internal static IEnumerable<(string Name, GraphSnapshot Graph, GraphSnapshot Hand)> ForOwners() => Places.Select(place => ($"{place.File}, {place.Graph}", Host(place, Cards, CardIds()), Host(place, ByHand, LineIds())));

    internal static IEnumerable<GraphSnapshot> Everything(GraphSnapshot graph) => graph.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => Everything(node.ChildGraph!)).Prepend(graph);

    /// <summary>Each choice of the settings against what it says.</summary>
    private static void EveryChoice()
    {
        foreach (var shape in new[] { "circle", "line", "dot" })
            foreach (var flip in new[] { false, true })
                foreach (var steps in new[] { 0, 2, 3, 8 })
                {
                    var made = NodeContent.Expand(Alone(Card("Choose", ("shape", shape), ("flip", flip), ("steps", steps)), "value")).Nodes.Where(node => node.Name != "end").ToArray();
                    string[] wanted = [shape == "circle" ? "Sin" : shape == "line" && !flip ? "Multiply" : "Add", .. steps > 2 || flip ? new[] { "Multiply" } : []];
                    Require(made.Select(node => node.Kind.Value).SequenceEqual(wanted), $"{shape}, {flip}, {steps}: {string.Join(", ", made.Select(node => node.Kind.Value))}.");
                    if (wanted[0] == "Add") Require(made[0].Parameters!.Single(item => item.Id == "b").Value.GetDouble() == steps, "A whole number of a setting is the number in the box.");
                }
    }

    private static GraphNodeSnapshot Card(string node, params (string Id, object Value)[] values) => Card(Node(node), values);
    private static GraphNodeSnapshot Card(GraphNodeDefinition definition, params (string Id, object Value)[] values) => new(Given(definition.Name), definition.Kind, "Beam", 3, 4, definition.PortType, definition.PortCategory,
        Parameters: [.. values.Select(item => new NodeParameterSnapshot(item.Id, definition.Parameters.Single(own => own.Id == item.Id).Type, JsonSerializer.SerializeToElement(item.Value)))]);

    // The card, and a reroute that reads one of its outputs.
    private static GraphSnapshot Alone(GraphNodeSnapshot card, string? port)
    {
        var end = GraphNodeDefinition.Find(new GraphNodeKind("Reroute"))!;
        var definition = GraphNodeDefinition.Find(card.Kind)!;
        var node = new GraphNodeSnapshot(Given("end"), end.Kind, "end", 0, 0, end.PortType, end.PortCategory);
        return new([card, node], [new(card.Id, node.Id, end.InputPorts![0].Id, definition.OutputPorts is null ? null : port)]);
    }

    private static void IdsAndOrder()
    {
        var graph = Host(Places[1], Cards, CardIds());
        string Said(GraphSnapshot snapshot) => string.Join("\n", Everything(NodeContent.Expand(snapshot)).SelectMany(item => item.Nodes).Select(node => node.Id.ToString()));
        Require(Said(graph) == Said(graph) && Package(graph).AsSpan().SequenceEqual(Package(graph)), "Two conversions of one graph are different.");
        Require(Everything(NodeContent.Expand(graph)).SelectMany(item => item.Nodes).GroupBy(node => node.Id).All(group => group.Count() == 1), "Two nodes have one id.");
        // Without such a card nothing is touched.
        var none = Host(Places[1], ByHand, LineIds());
        Require(ReferenceEquals(NodeContent.Expand(none), none), "A graph without a content is made again.");
        // A line that nothing reads is not there, also over two cards.
        var unread = NodeContent.Expand(Alone(Card("Steer"), "length"));
        Require(unread.Nodes.Select(node => node.Kind.Value).SequenceEqual(["Float", "Multiply", "Reroute"]), "The matrix is calculated for nobody: " + string.Join(", ", unread.Nodes.Select(node => node.Kind)));
    }

    // ---- Mistakes

    private static int _made;
    private static GraphNodeDefinition Made(string content, string inputs = "{ \"id\": \"start\", \"name\": \"Start\" }", string parameters = "{ \"id\": \"start\", \"name\": \"Start\", \"type\": \"float\", \"defaultValue\": 0 }",
        string more = "", string portType = "Float", string? name = null)
    {
        var directory = Directory.CreateDirectory(Path.Combine(AppDataDirectory(), $"content-{++_made}")).FullName;
        var kind = name ?? "Made" + _made;
        File.WriteAllText(Path.Combine(directory, kind + ".json"), $$"""
            { "schemaVersion": 1, "typeId": "{{Guid.NewGuid()}}", "namespace": "ContentTests", "kind": "{{kind}}", "name": "{{kind}}", "group": "Broken", "portType": "{{portType}}", "portCategory": "Parameter",
              {{more}} "inputPorts": [{{inputs}}], "parameters": [{{parameters}}], "content": {{JsonSerializer.Serialize(content.Split('\n'))}} }
            """);
        var loaded = GraphNodeDefinition.LoadDirectory(directory, out var warnings);
        return warnings.Count == 0 ? loaded.Single() : throw new InvalidDataException(warnings[0]);
    }

    private static string AppDataDirectory() => LiberaFx.Services.Settings.AppDataDirectory.Root;

    private static string Refusal(Action action)
    {
        try { action(); }
        catch (InvalidDataException error) { return error.Message; }
        throw new InvalidOperationException("Content of nodes: a mistake is not refused.");
    }

    /// <summary>
    /// "Did you mean …?" names a call that the one who writes the text is offered: in a Code node and in a user's node never an internal node, which can go with the next version. The content
    /// of a standard node may use those, so there the hint may name them.
    /// </summary>
    private static void HintsOfferWhatIsOffered()
    {
        // The nodes that a word could stand for: a hint leaves out the long names and what no text can have.
        var calls = EffectCalls.All.Where(call => !call.StartsWith("LiberaFx.", StringComparison.Ordinal) && CodeText.Refusal(EffectCalls.Find(call)!) is null).ToArray();
        var hidden = calls.Where(call => EffectCalls.Find(call)!.IsInternalRuntime).ToArray();
        Require(hidden.Length > 20 && hidden.Contains("mathRuntimeFastSin"), $"The test finds {hidden.Length} internal calls.");
        static string? Meant(string message) => System.Text.RegularExpressions.Regex.Match(message, @"Did you mean `?([\w.]+)`?\?") is { Success: true } hint ? hint.Groups[1].Value : null;
        static GraphNodeDefinition User(string content) => Made(content, "", "");
        var wrong = new List<string>();
        foreach (var call in hidden)
        {
            var text = $"output Value = {call}x()";
            var said = new[]
            {
                ("a Code node", string.Join("\n", CodeText.Read(text, Guid.NewGuid()).Problems.Select(problem => problem.Message))),
                ("a user's node", string.Join("\n", ContentReading.Check(User(text))))
            };
            foreach (var (place, message) in said)
                if (!message.Contains($"There is no call '{call}x'", StringComparison.Ordinal) || Meant(message) is { } meant && EffectCalls.Find(meant) is not { IsInternalRuntime: false }) wrong.Add($"{place}: {message}");
            var standard = string.Join("\n", ContentReading.Check(User(text) with { Namespace = "LiberaFx" }));
            if (Meant(standard) is null) wrong.Add($"a standard node, {call}: {standard}");
        }
        Require(wrong.Count == 0, $"{wrong.Count} hints are wrong:\n{string.Join("\n", wrong.Take(12))}");
        // The others are offered as before, in a picture too.
        foreach (var (message, call) in new[]
        {
            (string.Join("", CodeText.Read("output y = clmp(1)", Guid.NewGuid()).Problems), "clamp"), (string.Join("", ContentReading.Check(User("output Value = clmp(1)"))), "clamp"),
            (string.Join("", CodeText.Read("output y = image.sine()", Guid.NewGuid(), place: NodePlace.ProceduralTexture).Problems), "image.sin")
        })
            Require(Meant(message) == call, $"{call} is not offered: {message}");
    }

    private static void MistakesNameTheirLine()
    {
        var others = new List<string>();
        void Wrong(string content, string message, string inputs = "{ \"id\": \"start\", \"name\": \"Start\" }", string parameters = "{ \"id\": \"start\", \"name\": \"Start\", \"type\": \"float\", \"defaultValue\": 0 }", string portType = "Float")
        {
            var node = Made(content, inputs, parameters, portType: portType);
            var card = Card(node);
            try
            {
                SpawnableGroupPackage.Compile(new([card], []));
                others.Add($"Not refused: {content}");
            }
            catch (InvalidDataException error)
            {
                Same(error.Message.StartsWith($"'Beam' ({node.Name}, line ", StringComparison.Ordinal) && error.Message.Contains(message, StringComparison.Ordinal), $"{content}\n  says: {error.Message}\n  not: {message}");
                Same(NodeAvailability.TryGetNode(error, out var id, out _) && id == card.Id, $"The mistake is not at the card: {content}");
            }
            // The check has the line in front, without the card.
            var words = message[(message.IndexOf("): ", StringComparison.Ordinal) is >= 0 and var at ? at + 3 : 0)..];
            Same(ContentReading.Check(node).Any(problem => problem.Contains(words, StringComparison.Ordinal)), $"The check does not find it: {content}\n  but: {string.Join("; ", ContentReading.Check(node))}");

            void Same(bool condition, string said) { if (!condition) others.Add(said); }
        }
        const string shape = "{ \"id\": \"shape\", \"name\": \"Shape\", \"type\": \"string\", \"defaultValue\": \"a\", \"editor\": { \"kind\": \"choices\", \"choices\": [{ \"name\": \"A\", \"value\": \"a\" }, { \"name\": \"Bee\", \"value\": \"bee\" }] } }";
        Wrong("Start : input Scalar\nlength = Start * 2\noutput Value = lenght", "line 3 of its content): There is no line 'lenght'. Did you mean length?");
        Wrong("Strat : input Scalar\noutput Value = 1", "Did you mean Start?");
        Wrong("start : input Scalar\noutput Value = 1", "written with a capital letter here: Start.");
        Wrong("Start : input Vector3\noutput Value = 1", "the type Scalar, not Vector3");
        Wrong("output Value = 1", "No line has the input 'Start'. Write 'Start : input Scalar'.");
        Wrong("Start : input Scalar", "Nothing gives the output 'Value'.");
        Wrong("Start : input Scalar\noutput Value = (1, 2, 3)", "line 2 of its content): The output 'Value' is Scalar, and this line gives Vector3.");
        Wrong("Start : input Scalar = 3\noutput Value = Start", "has a number on its card");
        Wrong("Start : input Scalar\noutput Value = Start", "has no number on its card", parameters: "");
        Wrong("Start : input Scalar = (1, 2)\noutput Value = Start", "it would read Vector2", parameters: "");
        Wrong("Start : input Scalar = Other\nOther : input Scalar = Start + 1\noutput Value = Start", "need each other's values: Start, Other", "{ \"id\": \"start\", \"name\": \"Start\" }, { \"id\": \"other\", \"name\": \"Other\" }", "");
        Wrong("Shape : setting\noutput Value = Shape == .be ? 1 : 2", "has no choice 'be'. There are: a, bee.", "", shape);
        Wrong("Shape : setting\noutput Value = Shape == 1 ? 1 : 2", "is compared with a choice", "", shape);
        Wrong("Shape : setting\noutput Value = Shape * 2", "is no value to calculate with", "", shape);
        Wrong("output Value = 1", "No line has the setting 'Shape'", "", shape);
        Wrong("Shape : input Scalar\noutput Value = 1", "Write 'Shape : setting'", "", shape);
        Wrong("Shape : setting\nShape : setting\noutput Value = 1", "stands here twice", "", shape);
        Wrong("Start : input Scalar\nStart = 2\noutput Value = 1", "'Start' is an input of the node");
        Wrong("Start : input Scalar\noutput Value = scalar -1", "line 2 of its content): There is no line 'scalar'. For a number write scalar (-1).");
        // A line may be called as a type.
        foreach (var word in Words.Types)
        {
            var problems = ContentReading.Check(Made($"Start : input Scalar\n{word} = Start * 2\nless = {word} - 1\nmore = {word} -1 + sin({word})\noutput Value = clamp(less + more, min: scalar (-1), max: {word} * 2)"));
            Require(problems.Count == 0, $"A line called {word}: {string.Join("; ", problems)}");
        }
        Require(others.Count == 0, string.Join("\n", others));
        // Only the other choice is wrong: the check reads every one.
        var other = Made("Shape : setting\noutput Value = Shape == .bee ? (1, 2) : 2", "", shape);
        Require(ContentReading.Check(other) is [var found] && found == "Line 2: The output 'Value' is Scalar, and this line gives Vector2.", string.Join("; ", ContentReading.Check(other)));
        // So does it each width.
        var wide = Made("Start : input Any\noutput Value = lengthVector3(Start)", "{ \"id\": \"start\", \"name\": \"Start\", \"portType\": \"Any\" }");
        Require(ContentReading.Check(wide).Count > 0, "A content that only takes Vector3 is not one for Any.");

        // Two definitions that use each other, and one that uses itself.
        var one = Made("output Value = ContentTests.RoundB()", "", "", name: "RoundA");
        var two = Made("output Value = ContentTests.RoundA()", "", "", name: "RoundB");
        var self = Made("output Value = ContentTests.RoundC()", "", "", name: "RoundC");
        foreach (var (node, text) in new[] { (one, "'RoundA', 'RoundB'"), (two, "'RoundB', 'RoundA'"), (self, "uses 'RoundC' itself") })
        {
            var said = Refusal(() => NodeContent.Expand(Alone(Card(node), null)));
            Require(said.StartsWith($"'Beam' ({node.Name}, line 1 of its content", StringComparison.Ordinal) && said.Contains(text, StringComparison.Ordinal), said);
            Require(ContentReading.Check(node).Any(problem => problem.Contains(text, StringComparison.Ordinal)), $"The check does not find the circle of {node.Name}.");
        }
        // Each level has eight of the one below.
        var below = "";
        for (var level = 0; level < 5; level++)
        {
            var use = below;
            var node = Made("Start : input Scalar\n" + string.Join("\n", Enumerable.Range(0, 8).Select(index => $"a{index} = " + (use.Length == 0 ? $"{(index == 0 ? "Start" : $"a{index - 1}")} + {index + 1}" : $"ContentTests.{use}(start: {(index == 0 ? "Start" : $"a{index - 1}")})"))) + "\noutput Value = a7");
            below = node.TypeName;
            if (level == 4) Require(Refusal(() => NodeContent.Expand(Alone(Card(node), null))).Contains("more than 256 calculations", StringComparison.Ordinal), "The number of nodes has no limit.");
        }
        // A node that cannot stand where the card does is said at the card.
        var clock = Made("output Value = particle.read().age", "", "");
        var place = Refusal(() => SpawnableGroupPackage.Compile(Alone(Card(clock), null)));
        Require(place.StartsWith($"'Beam' ({clock.Name}, line 1 of its content): ", StringComparison.Ordinal), place);
    }

    /// <summary>What only the step that makes the kernels finds is said at the card of the author too, with its line: in a Spawn or Update, in a group there, and in a group that a kernel calls.</summary>
    private static void MistakesInTheKernels()
    {
        const string wrong = "takes a number on 'octaves' in a GPU kernel, not a computed value.";
        var node = Made("Start : input Scalar\nhalf = Start * 0.5\noutput Value = fbm(position: (0, 1, 2), octaves: Start, gain: half)",
            more: "\"places\": { \"default\": \"usable\", \"gpuRender\": \"usable\" },"); // without it the file of the node itself says that it is not for the GPU
        var line = $"'first' ({node.Name}, line 3 of its content): ";
        static (string Text, Guid Node, IReadOnlyList<Guid> Path) Said(GraphSnapshot graph)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException error) { return NodeAvailability.TryGetNode(error, out var id, out var path) ? (error.Message, id, path) : (error.Message, Guid.Empty, []); }
            throw new InvalidOperationException("A mistake in a kernel is not refused.");
        }
        static int Times(string text, string part) => text.Split(part).Length - 1;
        static Guid[]? To(GraphSnapshot graph, Guid id) => graph.Nodes.Any(item => item.Id == id) ? []
            : graph.Nodes.Select(item => item.ChildGraph is { } child && To(child, id) is { } path ? [item.Id, .. path] : (Guid[]?)null).FirstOrDefault(path => path is not null);
        static GraphSnapshot Changed(GraphSnapshot graph, Guid id, Func<GraphSnapshot, GraphSnapshot> change) => graph.Nodes.Any(item => item.Id == id) ? change(graph)
            : graph with { Nodes = [.. graph.Nodes.Select(item => item.ChildGraph is { } child ? item with { ChildGraph = Changed(child, id, change) } : item)] };
        // The card in a group of its own, with the wires that it had.
        static GraphSnapshot Grouped(GraphSnapshot graph, Guid id)
        {
            var (card, input, output) = (graph.Nodes.Single(item => item.Id == id), ValueLogicTests.Node("GroupInputFloat"), ValueLogicTests.Node("GroupOutputFloat"));
            var port = graph.Connections.First(wire => wire.SourceNodeId == id).SourcePortId;
            var group = ValueLogicTests.Node("GraphGroup") with { ChildGraph = new([input, card, output], [new(input.Id, id, "start"), new(id, output.Id, null, port)]) };
            return graph with
            {
                Nodes = [.. graph.Nodes.Where(item => item.Id != id), group],
                Connections = [.. graph.Connections.Select(wire => wire.TargetNodeId == id ? wire with { TargetNodeId = group.Id, TargetPortId = GroupBoundarySchema.InputPortId(input.Id) }
                    : wire.SourceNodeId == id ? wire with { SourceNodeId = group.Id, SourcePortId = GroupBoundarySchema.OutputPortId(output.Id) } : wire)]
            };
        }
        var id = Given("first");
        var ids = new Dictionary<string, Guid> { ["first"] = id };
        foreach (var place in Places.Where(place => place.File == "ContentInGpuParticles"))
        {
            var content = Host(place, [$"first = ContentTests.{node.TypeName}(start: NUMBER)", "final = vector3(first, 1, 2)"], ids);
            foreach (var (name, graph) in new[] { (place.Graph, content), (place.Graph + ", in a group", Changed(content, id, graph => Grouped(graph, id))) })
            {
                var (text, at, path) = Said(graph);
                var particle = graph.Nodes.Single(RunsOnSetting.OnGpu);
                Require(text.StartsWith($"{line}'{particle.Name}' cannot run on the GPU: ", StringComparison.Ordinal) && text.EndsWith(wrong, StringComparison.Ordinal), $"{name}: {text}");
                Require(Times(text, "cannot run on the GPU") == 1 && Times(text, wrong) == 1 && Times(text, line) == 1, $"{name} says it twice: {text}");
                Require(at == id && path.SequenceEqual(To(graph, id)!), $"{name}: the mistake is at {at}, in {string.Join("/", path)}.");
                // The editor finds it without a conversion, and marks the card.
                var seen = RunsOnProblems.All(graph);
                Require(seen is [var problem] && problem.Problem.Node.Id == id && problem.Problem.Path.SequenceEqual(path), $"{name}: the editor marks {string.Join(", ", seen.Select(item => item.Problem.Node.Name))}.");
                var said = seen[0].Reason.English;
                Require(said.StartsWith($"{node.Name}, line 3 of its content: ", StringComparison.Ordinal) && said.EndsWith(wrong, StringComparison.Ordinal) && !said.Contains("cannot run on the GPU", StringComparison.Ordinal), $"{name}, in the editor: {said}");
            }
            // A node of the author keeps its text and its place.
            var plain = Host(place, ["first = fbm(position: (0, 1, 2), octaves: NUMBER)", "final = vector3(first, 1, 2)"], ids);
            var (own, where, above) = Said(plain);
            var card = plain.Nodes.Single(RunsOnSetting.OnGpu);
            Require(own == $"'{card.Name}' cannot run on the GPU: 'first' {wrong}" && where == card.Id && above.Count == 0, $"{place}, a plain node: {own}");
            Require(RunsOnProblems.All(plain) is [var only] && only.Problem.Node.Id == card.Id && only.Reason.English == $"'first' {wrong}", $"{place}: the editor says something else of a plain node.");
        }

        // A kernel of a GPU particle calls a group.
        foreach (var right in new[] { false, true })
        {
            var used = right ? Node("Mix") : node;
            var pin = right ? "a" : "start";
            var (input, output) = (ValueLogicTests.Node("GroupInputFloat"), ValueLogicTests.Node("GroupOutputFloat"));
            var card = new GraphNodeSnapshot(id, used.Kind, "first", 0, 0, used.PortType, used.PortCategory);
            var group = ValueLogicTests.Node("GraphGroup") with { ChildGraph = new([input, card, output], [new(input.Id, id, pin), new(id, output.Id, null, used.OutputPorts?[0].Id)]) };
            var particle = GpuKernelGroupTests.Particle((group, input, output), true);
            var seen = LiberaFx.Services.Gpu.GpuParticleEditorService.Diagnostics(LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(particle), particle.ChildGraph);
            if (right)
            {
                Require(seen.Count == 0, "A right content in a group of a kernel: " + string.Join("; ", seen.Select(item => item.Message)));
                continue;
            }
            var (text, at, path) = Said(new([particle], []));
            Require(text.StartsWith(line, StringComparison.Ordinal) && text.EndsWith(wrong, StringComparison.Ordinal) && Times(text, wrong) == 1 && Times(text, line) == 1, "A group of a kernel: " + text);
            Require(at == id && path.SequenceEqual([particle.Id, group.Id]), $"A group of a kernel: the mistake is at {at}, in {string.Join("/", path)}.");
            Require(seen is [var problem] && problem.Message.StartsWith(line, StringComparison.Ordinal) && problem.Message.EndsWith(wrong, StringComparison.Ordinal), "A group of a kernel, in the editor: " + string.Join("; ", seen.Select(item => item.Message)));
            // And with a node of the author instead.
            var fbm = ValueLogicTests.Node("Fbm") with { Name = "plain" };
            var other = group with { ChildGraph = new([input, fbm, output], [new(input.Id, fbm.Id, "octaves"), new(fbm.Id, output.Id, null, "value")]) };
            var whole = GpuKernelGroupTests.Particle((other, input, output), true);
            var message = $"Graph Group '{other.Name}' in the kernel 'update': 'plain' {wrong}";
            Require(Said(new([whole], [])) is var (said, no, _) && said == $"'{whole.Name}': {message}" && no == Guid.Empty, "A plain node in a group of a kernel: " + Said(new([whole], [])).Text);
            Require(LiberaFx.Services.Gpu.GpuParticleEditorService.Diagnostics(LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(whole), whole.ChildGraph) is [var own] && own.Message == message, "The editor says something else of a plain node in a group of a kernel.");
        }
    }

    private static void FilesAreChecked()
    {
        void Wrong(string message, Action make) => Require(Refusal(make).Contains(message, StringComparison.Ordinal), $"{Refusal(make)}\n  not: {message}");
        Wrong("calls both 'a' and 'A' A", () => Made("A : input Scalar\noutput Value = A", "{ \"id\": \"a\", \"name\": \"a\" }, { \"id\": \"A\", \"name\": \"A\" }", ""));
        Wrong("none is called 'sum'", () => Made("output Value = 1", "", "", "\"resultLine\": \"sum\","));
        Wrong("not both", () => Made("output Value = 1", "", "", "\"runtime\": { \"kind\": \"custom\", \"abiVersion\": 1, \"execution\": \"parameter\" },"));
        Wrong("1 to 256 lines", () => Made(string.Join('\n', Enumerable.Repeat("", 257)), "", ""));
        Wrong("needs an input of that type", () => Made("output Value = 1", "", "", portType: "Any"));
        Wrong("Did you mean content?", () => Made("output Value = 1", "", "", "\"contnet\": [],"));
        Require(GraphNodeDefinition.LoadWarnings.Count == 0, string.Join("; ", GraphNodeDefinition.LoadWarnings));

        // The file of a standard node: the list of warnings says which one is not used, and why.
        var (own, changed) = (Path.Combine(AppContext.BaseDirectory, "Assets", "Nodes", "Clamp.json"), Path.Combine(AppDataDirectory(), "Clamp.json"));
        Directory.CreateDirectory(AppDataDirectory());
        string? Warning(Action<System.Text.Json.Nodes.JsonObject> change)
        {
            var file = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(own))!.AsObject();
            change(file);
            File.WriteAllText(changed, file.ToJsonString());
            return GraphNodeDefinition.StandardWarning(changed, "Clamp");
        }
        Require(GraphNodeDefinition.StandardWarning(own, "Clamp") is null && Warning(file => file["order"] = 7) is null, "A standard file with another place in the list is not used.");
        foreach (var said in new[] { Warning(file => file["content"] = new System.Text.Json.Nodes.JsonArray("output Value = 1")), Warning(file => file["resultLine"] = "a") })
            Require(said == "Clamp.json: The \"content\" of a standard node cannot be changed. Write a node of the project. (using built-in definition)", $"The warning says: {said}");
        Require(Warning(file => file["typeId"] = Guid.NewGuid().ToString()) == "Clamp.json: The file holds another node. (using built-in definition)", "A file with another node has no warning.");
    }

    // ---- Around the converter

    /// <summary>A number of the card that changes while the effect plays goes to every line that reads it; another choice is another program.</summary>
    private static void LivePreview()
    {
        GraphSnapshot With(double part, string shape) => Host(Places[0], [.. Cards.Select(line => line.Replace("b: number, part: reads", $"b: number, part: {part.ToString(System.Globalization.CultureInfo.InvariantCulture)}").Replace("shape: 'line'", $"shape: '{shape}'"))], CardIds());
        var (before, after) = (With(0.25, "line"), With(0.75, "line"));
        Require(PackageParameterDelta.TryCreatePayload(before, after, 1, out var payload), "A number of a card with a content needs no new program.");
        using var delta = JsonDocument.Parse(payload.AsMemory(CompiledPreviewProtocol.HeaderSize));
        var updates = delta.RootElement.GetProperty("updates").EnumerateArray().ToArray();
        Require(updates.Length == 1 && updates[0].GetProperty("nodeId").GetGuid() == LineIds()["wide__part"], "The number goes to the line that reads it: " + delta.RootElement);
        Require(!PackageParameterDelta.TryCreatePayload(before, With(0.25, "dot"), 1, out _), "Another choice is another program.");
    }

    private static void WatchedOutputs()
    {
        var card = Card("Steer");
        var made = NodeContent.Expand(new([card], []), card.Id, out var outputs);
        Require(outputs["value"].Node == card.Id && made.Nodes.Any(node => node.Id == outputs["length"].Node) && made.Nodes.All(node => node.Kind != NamedValues.Declaration) && made.Connections.Count == 2,
            "The outputs of a card that nothing reads can be watched.");
    }

    private static void EditorWires()
    {
        var mix = Node("Mix");
        Require(mix.AnyPins.Count == 3 && mix.GetInputPortType("a") == "Float" && mix.GetInputPortType("part") == "Float", "The pins of Any.");
        foreach (var width in ContentText.Widths) Require(WireTypes.MayFit([width], mix.Kind, false, "a", "Float", false), "A wire of each width fits.");
        Require(!WireTypes.MayFit(["Color"], mix.Kind, false, "a", "Float", false) && !WireTypes.MayFit(["FloatX3"], mix.Kind, false, "part", "Float", false), "No other wire fits.");
        Require(WireTypes.Fits("Float", "FloatX3", mix.Kind, false, "b", false) && !WireTypes.Fits("Float", "FloatX3", mix.Kind, false, "part", false), "A number beside a vector.");
        // A wire that got there another way is refused at the pin of the card, not at a line that could take it.
        var wide = GraphNodeDefinition.Find(GraphNodeKind.FloatX3)!;
        var (source, taker) = (new GraphNodeSnapshot(Given("wide source"), wide.Kind, "Wide", 0, 0, wide.PortType, wide.PortCategory), Card(mix));
        IReadOnlyList<GraphTypeDiagnostic>? wrong = null;
        try { NodeContent.Expand(new([source, taker], [new(source.Id, taker.Id, "part", wide.OutputPorts?.FirstOrDefault()?.Id)])); }
        catch (InvalidDataException error) { wrong = error.Data[GraphTypeDiagnostics.ExceptionDataKey] as IReadOnlyList<GraphTypeDiagnostic>; }
        Require(wrong is [{ InputPortId: "part", SourceType: "FloatX3", ExpectedType: "Float" } only] && only.NodeId == taker.Id, "A vector into a number of a card with a content is refused at the pin of the card.");
        var profiles = new LiberaFx.Services.Settings.TeamProfilesService(Path.Combine(AppDataDirectory(), "content-profiles.json"));
        Require(profiles.Save(profiles.Active.Id, "Contents", "", Path.Combine(Folder, "ContentNodes")), profiles.Status);
        using var catalog = new NodeDefinitionCatalog(profiles);
        var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager(), nodeDefinitions: catalog);
        var (vector, number, card) = (workspace.CreateNode(GraphNodeKind.FloatX3), workspace.CreateNode(GraphNodeKind.Float), workspace.CreateNode(mix.Kind));
        Require(workspace.TryConnectNodes(number, card, out _, "a") && workspace.TryConnectNodes(vector, card, out _, "b"), "A number and a vector on one card.");
        Require(card.Definition.GetInputPortType("a") == "FloatX3" && card.Definition.GetOutputPortType(null) == "FloatX3", "The card is as wide as its vector.");
    }

    /// <summary>docs/design/carina-grammar.md: every example is read as what it says it is.</summary>
    private static void TheGrammarPage()
    {
        var seen = new Dictionary<string, int>();
        var lines = File.ReadAllLines(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "docs", "design", "carina-grammar.md"));
        for (var start = 0; start < lines.Length; start++)
        {
            if (!lines[start].StartsWith("```", StringComparison.Ordinal)) continue;
            var (kind, block) = (lines[start][3..], lines.Skip(start + 1).TakeWhile(line => line != "```").ToArray());
            start += block.Length + 1;
            var text = string.Join('\n', block);
            seen[kind] = seen.GetValueOrDefault(kind) + 1;
            switch (kind)
            {
                case "text": break;
                case "carina code":
                    Require(CodeText.Read(text, Guid.NewGuid()) is { HasMistakes: false }, $"The grammar page: {string.Join("; ", CodeText.Read(text, Guid.NewGuid()).Problems)}");
                    break;
                case "carina graph":
                    var file = EffectFile.Read(File.ReadAllText(Path.Combine(Folder, "Nodes", "ContentInCpuParticles.lfxproj")));
                    var emission = file.Graphs["Fountain/emission"];
                    emission.Code.Clear();
                    emission.Code.AddRange(block);
                    emission.Ids.Clear();
                    Require(EffectReader.Read(file).Problems is { Count: 0 }, $"The grammar page: {string.Join("; ", EffectReader.Read(file).Problems)}");
                    break;
                case "json definition":
                    var directory = Directory.CreateDirectory(Path.Combine(AppDataDirectory(), "grammar")).FullName;
                    File.WriteAllText(Path.Combine(directory, "Example.json"), text);
                    var loaded = GraphNodeDefinition.LoadDirectory(directory, out var warnings);
                    Require(loaded.Count == 1 && ContentReading.Check(loaded[0]).Count == 0, $"The grammar page: {string.Join("; ", warnings.Concat(loaded.SelectMany(ContentReading.Check)))}");
                    break;
                case "carina wrong":
                    foreach (var line in block)
                    {
                        var (wrong, says) = (line[..line.IndexOf(" // ", StringComparison.Ordinal)], line[(line.IndexOf(" // ", StringComparison.Ordinal) + 4)..]);
                        var problems = CodeText.Read(wrong, Guid.NewGuid()).Problems;
                        Require(problems.Any(problem => problem.Message.Contains(says, StringComparison.Ordinal)), $"The grammar page: '{wrong}' says: {string.Join("; ", problems)}");
                    }
                    break;
                default: throw new InvalidOperationException($"The grammar page has an example that nobody reads: {kind}");
            }
        }
        Require(new[] { "carina code", "carina graph", "carina wrong", "json definition" }.All(seen.ContainsKey), "The grammar page has an example of each place.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Content of nodes: " + message);
    }
}
