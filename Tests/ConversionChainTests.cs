using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

// #564: the frame of the conversion chain (docs/design/file-conversion.md), each promise with a small step of this file, and the
// pairs of files (input, output) of every step that LIBERA FX has.
internal static class ConversionChainTests
{
    private static readonly Guid First = new("10000000-0000-4000-8000-000000000001"), Second = new("10000000-0000-4000-8000-000000000002"),
        Third = new("10000000-0000-4000-8000-000000000003");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Conversion chain: " + message);
    }

    /// <summary>Turns nodes of kind Old into New, moves the old value into a new node beside it, and refuses what the test asks for.</summary>
    private sealed class TestStep(string id = "test", string from = "Old", string to = "New", bool repaired = false) : IConversionStep
    {
        public string Id => id;
        public string Title => $"{from} became {to}.";
        public bool IsOldForm(JsonObject node) => (string?)node["Kind"] == from;

        public void Convert(GraphLevel level, JsonObject node)
        {
            node["Kind"] = to;
            if (node["value"] is { } value)
            {
                node.Remove("value");
                var made = level.NewId(Guid.Parse((string)node["Id"]!), "value");
                level.Nodes.Add(new JsonObject { ["Id"] = made.ToString("D"), ["Kind"] = "Value", ["Name"] = "Value", ["X"] = 0, ["Y"] = 0, ["of"] = value.DeepClone(),
                    ["ChildGraph"] = new JsonObject { ["Nodes"] = new JsonArray(new JsonObject { ["Id"] = level.NewId(made, "inner").ToString("D"), ["Kind"] = from, ["Name"] = "Made", ["X"] = 0, ["Y"] = 0 }), ["Connections"] = new JsonArray() } });
                level.Connections.Add(new JsonObject { ["SourceNodeId"] = made.ToString("D"), ["TargetNodeId"] = (string)node["Id"]!, ["TargetPortId"] = "value" });
            }
            switch (repaired ? null : (string?)node["trouble"])
            {
                case "refuse": level.Report(node, ConversionNoteKind.CouldNotConvert, "It uses a thing that is gone."); break;
                case "crash": throw new NullReferenceException("oops");
                case "wires": level.Connections.Clear(); break;
                case "lose": level.Nodes.Remove(level.Nodes.First(item => (string?)item!["Kind"] == "Float")!); break;
                case "say": level.Report(node, ConversionNoteKind.PleaseCheck, "The wires are gone."); level.Connections.Clear(); break;
            }
        }
    }

    // The step after a repair: only a crash is left.
    private sealed class OnlyCrash : IConversionStep
    {
        private readonly TestStep _step = new();
        public string Id => _step.Id;
        public string Title => _step.Title;
        public bool IsOldForm(JsonObject node) => _step.IsOldForm(node);
        public void Convert(GraphLevel level, JsonObject node)
        {
            if ((string?)node["trouble"] == "refuse") node.Remove("trouble");
            _step.Convert(level, node);
        }
    }

    /// <summary>Makes one node of two: the node that "pair" names goes, and the report says so.</summary>
    private sealed class JoinStep(bool repaired = false) : IConversionStep
    {
        public string Id => "join";
        public string Title => "Joined.";
        public bool IsOldForm(JsonObject node) => (string?)node["Kind"] == "Old";

        public void Convert(GraphLevel level, JsonObject node)
        {
            node["Kind"] = "New";
            if ((string?)node["pair"] is { } pair && level.Nodes.FirstOrDefault(item => (string?)item!["Id"] == pair) is JsonObject other)
            {
                level.Report(other, ConversionNoteKind.Changed, "It is a part of the other one now.");
                level.Nodes.Remove(other);
                node["joined"] = true;
            }
            if (!repaired && node["trouble"] is not null) throw new CouldNotConvertException("It cannot be joined.");
        }
    }

    public static void Run()
    {
        WalksEveryDepth();
        LibraryCopies();
        RunsInOrder();
        Seals();
        TriesAgain();
        Joins();
        ManyFail();
        Copies();
        ReaderKeepsTheCard();
        ReferencesNothing();
        Pairs();
        Console.WriteLine("Conversion chain tests passed.");
    }

    private static ConversionChain Practice(params IConversionStep[] steps) => new([], steps);

    private static JsonObject Node(Guid id, string kind, string name, JsonObject? child = null, string? trouble = null)
    {
        var node = new JsonObject { ["Id"] = id.ToString("D"), ["Kind"] = kind, ["Name"] = name, ["X"] = 10, ["Y"] = 20 };
        if (child is not null) node["ChildGraph"] = child;
        if (trouble is not null) node["trouble"] = trouble;
        return node;
    }

    private static JsonObject Graph(params JsonObject[] nodes) => new() { ["FormatVersion"] = 1, ["Nodes"] = new JsonArray(nodes), ["Connections"] = new JsonArray() };

    private static JsonObject Wire(Guid from, Guid to) => new() { ["SourceNodeId"] = from.ToString("D"), ["TargetNodeId"] = to.ToString("D"), ["TargetPortId"] = "in" };

    private static byte[] Bytes(JsonNode node) => JsonSerializer.SerializeToUtf8Bytes(node);
    private static JsonObject Parse(ReadOnlyMemory<byte> bytes) => JsonNode.Parse(bytes.Span)!.AsObject();
    private static string Kind(JsonObject graph, int index) => (string)graph["Nodes"]![index]!["Kind"]!;

    private static void Refuses(string part, Action action)
    {
        try { action(); }
        catch (InvalidDataException ex) when (ex.Message.Contains(part, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Conversion chain: '{part}' was expected as an error.");
    }

    private static void WalksEveryDepth()
    {
        var inner = Node(Second, "Old", "Inner");
        var outer = Node(First, "Old", "Outer", new JsonObject { ["Nodes"] = new JsonArray(inner), ["Connections"] = new JsonArray(), ["WarmupFps"] = 30 });
        outer["value"] = 7;
        outer["unknown"] = "kept";
        var project = Graph(outer, Node(Third, "Float", "Number"));
        project["Later"] = "kept too";
        project["History"] = "as it is";
        var file = Bytes(project);
        var result = Practice(new TestStep()).Convert(file);
        var made = Parse(result.Bytes);
        Require(result.Result.Changed && result.FromVersion == 1 && Kind(made, 0) == "New" && Kind(made, 1) == "Float" && (string?)made["Nodes"]![0]!["ChildGraph"]!["Nodes"]![0]!["Kind"] == "New", "a node was not converted, or the order changed.");
        Require((string?)made["Nodes"]![0]!["unknown"] == "kept" && (string?)made["Later"] == "kept too" && (string?)made["History"] == "as it is", "a field that nobody knows was lost.");
        Require((string?)made["Nodes"]![2]!["ChildGraph"]!["Nodes"]![0]!["Kind"] == "Old", "a graph that the step made was visited by the same step.");
        Require(result.Result.Notes.Select(note => note.Path).SequenceEqual(["Outer / Inner", "Outer"]) && result.Result.Notes.All(note => note is { Kind: ConversionNoteKind.Changed, Text: "Old became New." }), "the report is wrong.");
        Require(Practice(new TestStep()).Convert(file).Bytes.Span.SequenceEqual(result.Bytes.Span), "the same file gives other ids.");
        var today = Bytes(Graph(Node(First, "New", "Outer")));
        var untouched = Practice(new TestStep()).Convert(today);
        Require(!untouched.Result.Changed && untouched.Bytes.Span.SequenceEqual(today) && untouched.Result.Notes.Count == 0, "a file in today's form was written again.");
        // A module has its graph one level down.
        var module = new JsonObject { ["FormatVersion"] = 1, ["Id"] = Third.ToString("D"), ["Graph"] = Graph(Node(First, "Old", "Part")) };
        Require(Kind(Parse(Practice(new TestStep()).Convert(Bytes(module)).Bytes)["Graph"]!.AsObject(), 0) == "New", "a module was not converted.");
    }

    // A Point Set library's copy is a graph in a text: converted with the file, sealed inside, and opened again there.
    private static void LibraryCopies()
    {
        JsonObject Card(JsonObject copy)
        {
            var card = Node(First, "Points", "Card");
            card["Parameters"] = new JsonArray(new JsonObject { ["Id"] = "source", ["Type"] = "string", ["Value"] = "library" }, new JsonObject { ["Id"] = "libraryGraph", ["Type"] = "string", ["Value"] = copy.ToJsonString() });
            return card;
        }
        JsonObject Copy(ReadOnlyMemory<byte> file) => JsonNode.Parse((string)Parse(file)["Nodes"]![0]!["Parameters"]![1]!["Value"]!)!.AsObject();
        var library = Graph(Node(Second, "Old", "Good"), Node(Third, "Old", "Bad", trouble: "refuse"));
        var made = Practice(new TestStep()).Convert(Bytes(Graph(Card(library))));
        Require(Kind(Copy(made.Bytes), 0) == "New" && SealedNode.Is(Kind(Copy(made.Bytes), 1)) &&
            made.Result.Notes.Select(note => note.Path).SequenceEqual(["Card / Good", "Card / Bad"]), "the copy of a library was not converted.");
        var again = Practice(new TestStep()).Convert(made.Bytes);
        Require(!again.Result.Changed && again.Bytes.Span.SequenceEqual(made.Bytes.Span), "the copy of a library is written again.");
        Require(Kind(Copy(Practice(new TestStep(repaired: true)).Convert(made.Bytes).Bytes), 1) == "New", "a sealed card in the copy of a library does not open.");
        var broken = Graph(Card(library));
        broken["Nodes"]![0]!["Parameters"]![1]!["Value"] = "{ not a graph";
        Require(!Practice(new TestStep()).Convert(Bytes(broken)).Result.Changed, "a damaged copy is the reader's business.");
    }

    private static void RunsInOrder()
    {
        var chain = new ConversionChain([new TestStep("a", "Old", "Middle"), new TestStep("b", "Middle", "New")], []);
        Require(chain.CurrentVersion == 3, "two steps end with version 3.");
        var made = Parse(chain.Convert(Bytes(Graph(Node(First, "Old", "One")))).Bytes);
        Require(Kind(made, 0) == "New" && (int)made["FormatVersion"]! == 3, "version 1 does not go through both steps.");
        var second = Graph(Node(First, "Old", "One"), Node(Second, "Middle", "Two"));
        second["FormatVersion"] = 2;
        made = Parse(chain.Convert(Bytes(second)).Bytes);
        Require(Kind(made, 0) == "Old" && Kind(made, 1) == "New", "version 2 starts with the second step.");
        var number = Graph(Node(First, "Float", "One"));
        Require(chain.Convert(Bytes(number)) is { Result.Changed: true } only && (int)Parse(only.Bytes)["FormatVersion"]! == 3, "a file without old nodes keeps its old number.");
        number["FormatVersion"] = 4;
        Refuses("newer version", () => chain.Convert(Bytes(number)));
        number.Remove("FormatVersion");
        Refuses("does not say its version", () => chain.Convert(Bytes(number)));
        Refuses("cannot be read", () => chain.Convert(Encoding.UTF8.GetBytes("{ \"FormatVersion\": 1, ")));
        Refuses("cannot be read", () => chain.Convert(Encoding.UTF8.GetBytes("{ \"FormatVersion\": 1, \"FormatVersion\": 1 }")));
    }

    private static void Seals()
    {
        foreach (var (trouble, reason) in new[] { ("refuse", "a thing that is gone"), ("crash", "oops"), ("wires", "removed a wire"), ("lose", "removed the node") })
        {
            var bad = Node(First, "Old", "Bad", new JsonObject { ["Nodes"] = new JsonArray(Node(Second, "Old", "Inside")) }, trouble);
            bad["value"] = 1.50; // the step has made a node and a wire before it fails
            var good = Node(new Guid("10000000-0000-4000-8000-000000000004"), "Old", "Good");
            var project = Graph(Node(Third, "Float", "Number"), good, bad);
            project["Connections"]!.AsArray().Add(Wire(Third, First));
            var result = Practice(new TestStep()).Convert(Bytes(project));
            var made = Parse(result.Bytes);
            var card = made["Nodes"]![2]!.AsObject();
            Require(made["Nodes"]!.AsArray().Count == 3 && Kind(made, 1) == "New" && JsonNode.DeepEquals(made["Connections"], project["Connections"]), trouble + ": something of the failed attempt is left, or a neighbour was not converted.");
            Require(SealedNode.Is((string?)card["Kind"]) && (string?)card["Id"] == First.ToString("D") && (string?)card["Name"] == "Bad" && (int)card["X"]! == 10, trouble + ": the card is not in the place of the node.");
            var content = card["Parameters"]![0]!["Value"]!;
            Require(content["node"]!.ToJsonString() == bad.ToJsonString() && (int)content["version"]! == 1 && ((string)content["reason"]!).Contains(reason, StringComparison.Ordinal), trouble + ": the raw node was changed, or the reason is missing.");
            Require(result.Result.Notes.Select(note => (note.Kind, note.Path)).SequenceEqual([(ConversionNoteKind.Changed, "Good"), (ConversionNoteKind.CouldNotConvert, "Bad")]), trouble + ": the report is wrong.");
        }
        var told = Graph(Node(Third, "Float", "Number"), Node(First, "Old", "Told", trouble: "say"));
        told["Connections"]!.AsArray().Add(Wire(Third, First));
        var said = Practice(new TestStep()).Convert(Bytes(told));
        Require(Kind(Parse(said.Bytes), 1) == "New" && said.Result.Notes.Single().Kind == ConversionNoteKind.PleaseCheck, "a step may remove a wire when it says so.");
    }

    private static void TriesAgain()
    {
        var deep = Node(First, "Old", "Outer", new JsonObject { ["Nodes"] = new JsonArray(Node(Second, "Old", "Bad", trouble: "refuse")), ["Connections"] = new JsonArray(Wire(Third, Second)) });
        var sealedFile = Practice(new TestStep()).Convert(Bytes(Graph(deep))).Bytes;
        Require(Kind(Parse(sealedFile), 0) == "New" && SealedNode.Is((string?)Parse(sealedFile)["Nodes"]![0]!["ChildGraph"]!["Nodes"]![0]!["Kind"]), "the smallest node is sealed, and the one around it is converted.");
        var again = Practice(new TestStep()).Convert(sealedFile);
        Require(!again.Result.Changed && again.Bytes.Span.SequenceEqual(sealedFile.Span) && again.Result.Notes.Single() is { Kind: ConversionNoteKind.CouldNotConvert, Path: "Outer / Bad" }, "a second failure changes the file.");
        Require(!Practice().Convert(sealedFile).Result.Changed, "without the step that refused it, a card stays closed.");
        var moved = Parse(sealedFile);
        var card = moved["Nodes"]![0]!["ChildGraph"]!["Nodes"]![0]!;
        (card["Name"], card["X"]) = ("Renamed", 99);
        var opened = Practice(new TestStep(repaired: true)).Convert(Bytes(moved));
        var level = Parse(opened.Bytes)["Nodes"]![0]!["ChildGraph"]!;
        Require(opened.Result.Changed && (string?)level["Nodes"]![0]!["Kind"] == "New" && (string?)level["Nodes"]![0]!["Name"] == "Renamed" && (int)level["Nodes"]![0]!["X"]! == 99 &&
            level["Connections"]!.AsArray().Count == 1, "the repaired step does not open the card with its place and wires.");

        // Two cards beside each other, one of them inside: the first one stays closed, the others open.
        var pair = Graph(Node(First, "Old", "Stays", trouble: "crash"), Node(Second, "Old", "Opens", new JsonObject { ["Nodes"] = new JsonArray(Node(Third, "Old", "Inside", trouble: "refuse")) }, "refuse"));
        var both = Practice(new TestStep()).Convert(Bytes(pair)).Bytes;
        var half = Practice(new OnlyCrash()).Convert(both);
        var halfMade = Parse(half.Bytes);
        Require(half.Result.Changed && SealedNode.Is(Kind(halfMade, 0)) && Kind(halfMade, 1) == "New" && (string?)halfMade["Nodes"]![1]!["ChildGraph"]!["Nodes"]![0]!["Kind"] == "New" &&
            half.Result.Notes.Select(note => note.Path).SequenceEqual(["Stays", "Opens / Inside", "Opens"]), "a card that stays closed disturbs the next one.");

        // A card of version 1 in a file that is version 3 by now: both steps, and only for this node.
        var chain = new ConversionChain([new TestStep("a", "Old", "Middle", repaired: true), new TestStep("b", "Middle", "New")], []);
        var first = new ConversionChain([new TestStep("a", "Old", "Middle"), new TestStep("b", "Middle", "New")], []);
        var third = Parse(first.Convert(Bytes(Graph(Node(First, "Old", "Bad", trouble: "refuse"), Node(Second, "Float", "Number")))).Bytes);
        third["Nodes"]!.AsArray().Add(Node(Third, "Old", "Not touched"));
        Require((int)third["FormatVersion"]! == 3 && SealedNode.Is(Kind(third, 0)), "the card has to wait in a file of today's version.");
        var secondFails = chain.Convert(Bytes(third));
        Require(!secondFails.Result.Changed && (int)Parse(secondFails.Bytes)["Nodes"]![0]!["Parameters"]![0]!["Value"]!["version"]! == 1, "a card that fails later in the chain keeps its version.");
        chain = new ConversionChain([new TestStep("a", "Old", "Middle", repaired: true), new TestStep("b", "Middle", "New", repaired: true)], []);
        var done = Parse(chain.Convert(Bytes(third)).Bytes);
        Require(Kind(done, 0) == "New" && Kind(done, 2) == "Old", "the card does not go through both steps alone.");
    }

    // A step may take a neighbour in, also one that it has not converted yet, or one that is a sealed card.
    private static void Joins()
    {
        JsonObject One(Guid id, string name, Guid? pair, string? trouble = null)
        {
            var node = Node(id, "Old", name, trouble: trouble);
            if (pair is { } other) node["pair"] = other.ToString("D");
            return node;
        }
        var firstTakes = Practice(new JoinStep()).Convert(Bytes(Graph(One(First, "A", Second), One(Second, "B", First))));
        Require(Parse(firstTakes.Bytes)["Nodes"]!.AsArray().Single() is { } a && (string?)a["Name"] == "A" && a["joined"] is not null &&
            firstTakes.Result.Notes.Single() is { Path: "B", Text: "It is a part of the other one now." }, "a node that is gone was converted after all.");
        var secondTakes = Parse(Practice(new JoinStep()).Convert(Bytes(Graph(One(First, "A", null), One(Second, "B", First)))).Bytes);
        Require((string?)secondTakes["Nodes"]!.AsArray().Single()!["Name"] == "B", "the second node does not take the first one in.");
        foreach (var firstFails in new[] { false, true })
        {
            var made = Parse(Practice(new JoinStep()).Convert(Bytes(Graph(One(First, "A", firstFails ? Second : null, firstFails ? "yes" : null), One(Second, "B", firstFails ? null : First, firstFails ? null : "yes")))).Bytes);
            Require(made["Nodes"]!.AsArray().Count == 2 && SealedNode.Is(Kind(made, firstFails ? 0 : 1)) && Kind(made, firstFails ? 1 : 0) == "New", "a join that fails takes the other node with it.");
        }
        var cards = Practice(new JoinStep()).Convert(Bytes(Graph(One(First, "A", Second, "yes"), One(Second, "B", First, "yes")))).Bytes;
        Require(Kind(Parse(cards), 0) != "New" && Kind(Parse(cards), 1) != "New", "both cards have to wait.");
        Require((string?)Parse(Practice(new JoinStep(repaired: true)).Convert(cards).Bytes)["Nodes"]!.AsArray().Single()!["Name"] == "A", "a card that was taken in was opened after all.");
    }

    private static void ManyFail()
    {
        var file = Bytes(Graph(Enumerable.Range(0, 500).Select(index =>
        {
            var node = Node(GraphLevel.NewId("many", First, index.ToString()), "Old", "N" + index, trouble: index % 5 == 0 ? null : "refuse");
            node["Parameters"] = new JsonArray(Enumerable.Range(0, 8).Select(item => (JsonNode)new JsonObject { ["Id"] = "p" + item, ["Type"] = "float", ["Value"] = item }).ToArray());
            return node;
        }).ToArray()));
        var clock = System.Diagnostics.Stopwatch.StartNew();
        var result = Practice(new TestStep()).Convert(file).Result;
        Console.WriteLine($"500 nodes in one graph, 400 of them sealed: {clock.ElapsedMilliseconds} ms.");
        Require(result.Notes.Count(note => note.Kind == ConversionNoteKind.CouldNotConvert) == 400 && result.Notes.Count == 500, "not every node was handled once.");
        Require(clock.Elapsed.TotalSeconds < 20, "many failures take far too long."); // about one second; the limit is for a busy machine
    }

    private static void Copies()
    {
        var bad = Node(First, "Old", "Bad", new JsonObject { ["Nodes"] = new JsonArray(Node(Second, "New", "Inside")) }, "refuse");
        bad["value"] = 1;
        bad["text"] = $"{{\"node\":\"{Second:D}\"}}";
        var project = Parse(Practice(new TestStep()).Convert(Bytes(Graph(bad))).Bytes);
        var copy = project["Nodes"]![0]!.DeepClone();
        copy["Id"] = Third.ToString("D");
        project["Nodes"]!.AsArray().Add(copy);
        var made = Parse(Practice(new TestStep(repaired: true)).Convert(Bytes(project)).Bytes);
        var nodes = made["Nodes"]!.AsArray().SelectMany(node => All(node!.AsObject())).ToArray();
        IEnumerable<JsonObject> All(JsonObject node) => (node["ChildGraph"]?["Nodes"]?.AsArray() ?? []).SelectMany(inner => All(inner!.AsObject())).Prepend(node);
        Require(nodes.Length == 8 && nodes.Select(node => (string)node["Id"]!).Distinct().Count() == 8, "a copied card has ids of the original.");
        var second = made["Nodes"]!.AsArray().Single(node => (string?)node!["Id"] == Third.ToString("D"))!;
        Require(((string)second["text"]!).Contains((string)second["ChildGraph"]!["Nodes"]![0]!["Id"]!, StringComparison.Ordinal), "a text inside a copied card names the old id.");
    }

    /// <summary>Makes a Cos of each Sin of a real file, when it is repaired.</summary>
    private sealed class SineStep(bool repaired = false) : IConversionStep
    {
        public string Id => "sine";
        public string Title => "Cosine.";
        public bool IsOldForm(JsonObject node) => (string?)node["Kind"] == "Sin";
        public void Convert(GraphLevel level, JsonObject node) => node["Kind"] = repaired ? "Cos" : throw new CouldNotConvertException("Not yet.");
    }

    // The real reader and writer: the card is an unknown node, its content comes back as it was, and it stops the export.
    private static void ReaderKeepsTheCard()
    {
        static GraphNodeSnapshot Real(Guid id, string kind, string name) => GraphNodeDefinition.Find(new(kind)) is { } definition
            ? new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory) : throw new InvalidOperationException($"There is no node {kind}.");
        static LoadedLiberaFxProject Load(byte[] bytes) => ProjectDocumentReader.LoadAsync(new MemoryStream(bytes)).GetAwaiter().GetResult();
        var file = SavedGraph.Bytes(new([Real(Third, "Float", "Number"), Real(First, "Sin", "Bad")], [new(Third, First, "a")]));
        var before = FileConversion.Chain;
        try
        {
            FileConversion.Chain = Practice(new SineStep());
            var graph = Load(file).Graph;
            Require(UnknownNodes.Find(graph).Single() is { Name: "Bad" } card && card.Kind.Value == SealedNode.KindPrefix + First.ToString("D") && graph.Connections.Count == 1, "the reader does not keep the card and its wire.");
            try { UnknownNodes.RequireNone(graph); Require(false, "a sealed card does not stop the export."); }
            catch (InvalidDataException ex) { Require(ex.Message.Contains("'Bad'", StringComparison.Ordinal), "the export error does not name the card: " + ex.Message); }
            var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new());
            workspace.InitializeFromSnapshot(graph);
            using var saved = new MemoryStream();
            new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
            string Raw(GraphSnapshot level) => level.Nodes.Single(node => node.Id == First).Parameters!.Single().Value.GetRawText();
            Require(Raw(Load(saved.ToArray()).Graph) == Raw(graph), "saving changes the raw node in the card.");
            FileConversion.Chain = Practice(new SineStep(repaired: true));
            var opened = Load(saved.ToArray());
            Require(opened.Conversion is { Result.Changed: true } && opened.Graph.Nodes.Any(node => node.Id == First && node.Kind.Value == "Cos"), "after a save, the repaired step does not open the card.");
        }
        finally { FileConversion.Chain = before; }
    }

    private static void ReferencesNothing()
    {
        var steps = ConversionSteps.Numbered.Concat(ConversionSteps.Practice).ToArray();
        Require(steps.Select(step => step.Id).Distinct().Count() == steps.Length, "two steps have one id.");
        foreach (var assembly in steps.Select(step => step.GetType().Assembly).Append(typeof(ConversionChain).Assembly).Append(typeof(IConversionStep).Assembly).Distinct())
        {
            var frame = assembly == typeof(ConversionChain).Assembly;
            var bad = assembly.GetReferencedAssemblies().Select(item => item.Name!).Where(name => !name.StartsWith("System", StringComparison.Ordinal) &&
                name != "LiberaFx.Conversion.Contracts" && !(frame && name.StartsWith("LiberaFx.Conversion.", StringComparison.Ordinal))).ToArray();
            Require(bad.Length == 0, $"{assembly.GetName().Name} references {string.Join(", ", bad)}.");
        }
        Require(ConversionChain.Default.CurrentVersion == FormatVersions.Project && FormatVersions.Project == FormatVersions.GroupAsset, "the chain does not end with today's version of projects and modules.");
    }

    // The step of the tests, and every step that the chain has: Conversion/Steps/<Name>/Pairs/<case>.in.json and .out.json, where the DLL of the step is LiberaFx.Conversion.<Name>.
    private static void Pairs()
    {
        Pairs(new TestStep(), Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "ConversionPairs", "TestStep"));
        foreach (var step in ConversionSteps.Numbered.Concat(ConversionSteps.Practice))
            Pairs(step, Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Conversion", "Steps", step.GetType().Assembly.GetName().Name!["LiberaFx.Conversion.".Length..], "Pairs"));
    }

    private static void Pairs(IConversionStep step, string folder)
    {
        var inputs = Directory.Exists(folder) ? Directory.GetFiles(folder, "*.in.json") : [];
        Require(inputs.Length > 0, $"the step {step.Id} has no pairs in {folder}.");
        foreach (var input in inputs)
        {
            var graph = Parse(File.ReadAllBytes(input));
            var expected = Parse(File.ReadAllBytes(input[..^".in.json".Length] + ".out.json"));
            Practice(step).ConvertGraph(graph, 1);
            Require(JsonNode.DeepEquals(graph, expected), $"{input}: the result is\n{graph.ToJsonString(new() { WriteIndented = true })}");
            Require(!Practice(step).ConvertGraph(graph, 1).Changed, $"{input}: a second run finds old nodes in what the step made.");
        }
    }
}
