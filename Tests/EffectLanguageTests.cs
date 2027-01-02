using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

/// <summary>#395 stage 2: today's graph as text and back (docs/design/effect-ir.md): nothing is lost, the packages have the same bytes, and damaged text
/// is an error with its place and never a crash.</summary>
internal static class EffectLanguageTests
{
    private static readonly JsonSerializerOptions Json = new() { Converters = { new JsonStringEnumConverter() }, MaxDepth = 256 };

    /// <summary>A line that is none names every form that a line can have (#648, finding 14).</summary>
    private static void LinesAreNamed()
    {
        try { LiberaFx.Converter.Language.LineParser.Parse("fade + 1"); }
        catch (LiberaFx.Converter.Language.LineSyntaxException error)
        {
            foreach (var form in new[] { "name = ", "call(", ": input ", ": capture ", "output name", "signal name", "on name {" })
                if (!error.Message.Contains(form, StringComparison.Ordinal)) throw new InvalidOperationException($"The message does not name '{form}': {error.Message}");
            return;
        }
        throw new InvalidOperationException("'fade + 1' was read as a line.");
    }

    public static void Run()
    {
        LinesAreNamed();
        Calls();
        EveryNode();
        WrittenByHand();
        Errors();
        WordsOfTypes();
        NamedValue();
        NameOfItsOwnLine();
        Vectors();
        UnknownNode();
        PinsOfNodesInside();
        PinsThatCouldMeanTwoThings();
        NamesOfPins();
        IdsAsNames();
        Renderers();
        ExposedValues();
        ClosedLinesComeBack();
        DamagedFile();
        DeepNesting();
        Samples();
        Console.WriteLine("PASS: the effect language says every node and every sample, and keeps what it cannot read.");
    }

    // ---- What there is to say

    private static void Calls()
    {
        foreach (var definition in GraphNodeDefinition.All.Where(item => !UnknownNodes.IsUnknown(item)))
        {
            var call = EffectCalls.Name(definition.Kind) ?? throw new InvalidOperationException($"{definition.Kind.Value} has no call.");
            Require(EffectCalls.Find(call)?.Kind == definition.Kind, $"{call} is not the call of {definition.Kind.Value} alone.");
            Require(EffectCalls.Find(definition.QualifiedName)?.Kind == definition.Kind, $"{definition.QualifiedName} is not understood.");
            Require(!NodePins.IsId(call) && NodePins.Of(definition, null, _ => null) is var pins && !pins.Inputs.Concat(pins.Outputs).Any(NodePins.IsId), $"{call} or one of its pins shows an id.");
            Require(!GraphNodeDefinition.Core.Contains(definition) || !call.StartsWith("LiberaFx.", StringComparison.Ordinal), $"{definition.Kind.Value} has only its long name; give it a \"call\".");
            Require(definition.Call is null || definition.Call == call, $"{definition.Kind.Value} asks for the call {definition.Call}, which another node has.");
        }
    }

    /// <summary>Each node that the catalog has, with its default values.</summary>
    private static void EveryNode()
    {
        var count = 0;
        foreach (var definition in GraphNodeDefinition.All.Where(item => !UnknownNodes.IsUnknown(item) && item.Kind != GraphNodeKind.Comment && !EffectReader.NeedsGraph(item.Kind)))
        {
            var parameters = definition.Parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, item.DefaultValue.Clone())).ToArray();
            var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 12.5, -3, definition.PortType, definition.PortCategory, Parameters: parameters)
                { Curve = definition.Kind == GraphNodeKind.FloatFCurve ? new([new(Guid.NewGuid(), 0, 1, 0, 0, default)]) : null };
            RoundTrip(new([node], []), definition.Kind.Value);
            count++;
        }
        Require(count > 500, $"Only {count} nodes were looked at.");
    }

    private static void Samples()
    {
        var files = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal).ToArray();
        Require(files.Length > 100, $"Only {files.Length} samples were found.");
        var problems = new System.Collections.Concurrent.ConcurrentBag<string>();
        var exported = 0;
        Parallel.ForEach(files, file =>
        {
            var name = Path.GetFileNameWithoutExtension(file);
            try
            {
                using var stream = System.IO.File.OpenRead(file);
                var graph = ProjectDocumentReader.LoadAsync(stream, false).GetAwaiter().GetResult().Graph;
                var read = RoundTrip(graph, name);
                Require(read.Problems.All(problem => problem.Kind == EffectProblemKind.Note), $"{name}: {read.Problems.FirstOrDefault()}");
                var (before, after) = (Packages(graph, file), Packages(read.Graph, file));
                Require(before.Error == after.Error, $"{name}: the export says '{after.Error}' instead of '{before.Error}'.");
                Require(before.Files.Keys.SequenceEqual(after.Files.Keys), $"{name}: the export has other files.");
                OnlyKnownIds(EffectPrinter.Print(graph), name);
                foreach (var (part, bytes) in before.Files) Require(bytes.AsSpan().SequenceEqual(after.Files[part]), $"{name}: {part} has other bytes.");
                if (before.Error is null) Interlocked.Increment(ref exported);
            }
            catch (Exception error) { problems.Add($"{name}: {error.Message}"); }
        });
        Require(problems.IsEmpty, string.Join('\n', problems.Order(StringComparer.Ordinal)));
        Require(exported == files.Length, $"Only {exported} of {files.Length} samples were exported.");
        Console.WriteLine($"{files.Length} samples are the same graph again and give the same package bytes.");
    }

    private static (SortedDictionary<string, byte[]> Files, string? Error) Packages(GraphSnapshot graph, string file)
    {
        var files = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        try
        {
            var resolved = new GroupCompilationResolver([], false).Resolve(graph, file) with
            {
                ResourceIdentities = graph.ResourceIdentities, TargetEngines = graph.TargetEngines, SortGroups = graph.SortGroups, LodLevels = graph.LodLevels, AssetId = graph.AssetId
            };
            foreach (var package in EnginePackageExport.Compile(resolved, "effect"))
            {
                files[package.FileName] = package.Bytes;
                foreach (var library in package.Libraries) files[library.FileName] = library.Bytes;
            }
            return (files, null);
        }
        catch (InvalidDataException error) { return ([], error.Message); }
    }

    // ---- Text that somebody wrote

    private static readonly string[] Written =
    [
        "speed = 1.6",
        "wind = vector : no",
        "push = direction * (1.6, 0.8, 1.6)",
        "direction = randomInSphere(sampleIndex: 21)",
        "signal Hit : WorldPosition",
        "on Hit {",
        "  outputSignal(name: 'Echo')",
        "}"
    ];

    private static void WrittenByHand()
    {
        var file = File(Written.Where((_, index) => index != 1).ToArray());
        var read = EffectReader.Read(file);
        Require(read.Problems.Count == 0, $"Text that is right has a problem: {read.Problems.FirstOrDefault()}");
        Require(read.Graph.Nodes.Count == 5 && read.Graph.Connections.Count == 2, "The text gives other nodes or wires.");
        var push = read.Graph.Nodes.Single(node => node.Name == "push");
        Require(push.Kind.Value == "MultiplyVector3" || push.IsPolymorphic, "A calculation does not take the type of its wire.");
        Require(read.Graph.Nodes.All(node => read.Names.ContainsKey(node.Id)), "A node has no name.");
        Require(read.Graph.Nodes.Select(node => (node.X, node.Y)).Distinct().Count() == 5, "Cards without a place stand on each other.");
        // The same text gives the same ids, and the names stay when it is printed.
        Require(Same(read.Graph, EffectReader.Read(file).Graph), "The same text gives another graph.");
        var printed = EffectPrinter.Print(read.Graph);
        Require(printed.Graphs[EffectFile.Main].Code.SequenceEqual(file.Graphs[EffectFile.Main].Code), "The printer changes text that was right:\n" + string.Join('\n', printed.Graphs[EffectFile.Main].Code));
        Require(printed.Graphs[EffectFile.Main].Ids.Count == 0, "An id that follows from its line is written.");
    }

    private static void WordsOfTypes()
    {
        foreach (var word in Words.Types)
        {
            var (constant, type) = word switch
            {
                "scalar" or "int" => ("(-1)", word == "int" ? "int" : "float"), "bool" => ("true", "bool"), "string" => ("'a'", "string"), "color" => ("(1, 0.5, 0, 1)", "color"),
                _ => ($"({string.Join(", ", Enumerable.Range(1, word[^1] - '0'))})", word)
            };
            // The pins of a node that is not there have no type, so only int and color have to say theirs.
            string[] code = [$"{word} = 1.6", $"less = {word} - 1", $"more = {word} * 2", $"wave = sin({word})", $"wind = my.pack.Wind({word}, strength: {(word is "int" or "color" ? word + " " : "")}{(word == "scalar" ? "-1" : constant)})"];
            var file = File(code);
            var read = EffectReader.Read(file);
            Require(!read.HasClosedLines && read.Graph.Nodes.Count == 5, $"Beside {word}: {string.Join("; ", read.Problems)}");
            foreach (var line in code) Kept(file, read, line);

            foreach (var line in new[] { $"a = {word} - 1", $"a = {word} -1", $"a = {word}-1" })
                Require(LineParser.Parse(line) is { Form: LineForm.Infix, Word: "-", Arguments: [{ Value: WireOperand { Pin: null } wire }, { Value: LiteralOperand { Json: "1" } }] } && wire.Name == word, $"'{line}' is no calculation.");
            Require(LineParser.Parse($"a = call({word}, {word}: {word} {constant})") is { Arguments: [{ Value: WireOperand }, { Pin: var pin, Value: LiteralOperand value }] } && pin == word && value.Type == type, $"{word} {constant} is no constant.");
            foreach (var (line, form) in new[] { ($"{word} : input Scalar", LineForm.Input), ($"{word} : capture Scalar", LineForm.Capture), ($"output {word} = a", LineForm.Output), ($"signal {word} : Scalar", LineForm.Signal), ($"on {word} {{", LineForm.On) })
                Require(LineParser.Parse(line).Form == form && Words.Name(word) == word, $"'{line}' is not read.");
        }
        Require(Words.Typed("scalar", "-1") == "scalar (-1)" && Words.Typed("scalar", "2") == "scalar 2", "A number is not written as it is read.");
    }

    private static void Errors()
    {
        var wrongPlaces = new List<string>();
        // The line, the column where it is wrong, and what the message has to name.
        foreach (var (line, column, words) in new[]
        {
            ("wind = nothing(1)", 8, "value needs the name"), ("wind = clamp(speeed)", 14, "'speeed'"), ("wind = clamp(speed", 19, "missing"),
            ("wind = clamp(speed) * 2", 21, "too much"), ("wind = speed * 2 * 3", 18, "line of its own"), ("wind = clamp(speed, max(speed, 1))", 21, "line of its own"),
            ("wind = speed", 0, ""), ("wind = clamp(speed, q: 1)", 21, "no q"), ("wind = clamp(speed, q: speed)", 21, "no pin q"), ("wind = clamp(a: 'text')", 17, "a number"),
            ("wind = clamp(a: 1, a: 2)", 23, "two values"), ("wind = clamp(a: speed, a: speed)", 27, "a wire already"), ("wind = 1.6.2", 8, "no number"), ("wind = 01", 8, "no number"),
            ("wind = 1e999", 8, "too large"), ("wind = 'text", 8, "closing"), ("wind = \"text\"", 8, "single quotes"), ("wind = (1, 2, 3, 4, 5)", 8, "not 5"), ("wind = (1, speed)", 12, "Only numbers"),
            ("wind", 1, "no line"), ("= 5", 1, "no line"), ("speed = 5", 1, "taken by line 1"), ("wind : input Nothing", 14, "'Nothing'"), ("wind : output Float", 8, "'input' or 'capture'"),
            ("wind = clamp(speed.q)", 14, "no output q"), ("wind = clamp(wind)", 14, "its own value"), ("wind = speed % 2", 14, "does not belong"), ("}", 1, "closes no"), ("on speed {", 4, "Signal"), ("on nobody {", 4, "'nobody'"),
            ("signal Hit : Nothing", 14, "'Nothing'"), ("wind = clamp(a: .Name)", 17, "no choice"), ("wind = clamp(a: @)", 14, "no value"), ("wind = ''", 8, "Only numbers"), ("wind = model()", 8, "'wind'"), ("output wind = 1", 15, "value of a line"),
            ("wind = clamp(a: int 1)", 0, ""), ("\u0000", 1, "does not belong"), ("wind = clamp(a: 1,,)", 19, "missing"), ("wind = 1 1", 10, "expected"),
            ("wind = scalar -1", 8, "There is no line 'scalar'. For a number write scalar (-1)."), ("wind = clamp(scalar - 1)", 21, "For a number write scalar (-1)."), ("wind = clamp(a: scalar (-1))", 0, "")
        })
        {
            var file = File("speed = 1.6", line, "after = max(speed, 2)");
            var read = EffectReader.Read(EffectFile.Read(file.Write()));
            if (column == 0)
            {
                Require(!read.HasClosedLines, $"'{line}' is not read: {read.Problems.FirstOrDefault()}");
                continue;
            }
            if (read.Problems.FirstOrDefault(item => item.Line == 2) is not { } problem)
            {
                wrongPlaces.Add($"'{line}' has no error.");
                continue;
            }
            // An unknown call is no closed line but an unknown node.
            if (line.Contains("nothing(")) continue;
            if (problem.Column != column || !problem.Message.Contains(words, StringComparison.Ordinal) || problem.Graph != EffectFile.Main)
            {
                wrongPlaces.Add($"'{line}' should be wrong at column {column} ({words}), and the error is: {problem}");
                continue;
            }
            Require(read.HasClosedLines, $"'{line}' is not kept as a closed line.");
            Require(read.Graph.Nodes.Any(node => node.Name == "after") && read.Graph.Connections.Count == 1, $"'{line}' stops the lines around it.");
            Kept(file, read, line);
            Refused(() => UnknownNodes.RequireNone(read.Graph), $"'{line}' does not stop the export.");
        }
        Require(wrongPlaces.Count == 0, string.Join('\n', wrongPlaces));

        // A wire of the wrong type stays a wire.
        var wrong = EffectReader.Read(File("place = (1, 2, 3)", "wind = sin(place)"));
        Require(!wrong.HasClosedLines && wrong.Graph.Connections.Count == 1 && wrong.Problems.Any(item => item is { Line: 2, Kind: EffectProblemKind.Wrong } && item.Message.Contains("gives", StringComparison.Ordinal)) ||
            GraphPolymorphism.TryFamily(new("Sin"), out _), $"A wrong type is not said: {string.Join("; ", wrong.Problems)}");
        wrong = EffectReader.Read(File("place = (1, 2, 3)", "wind = randomInSphere(sampleIndex: place)"));
        Require(wrong.Problems.Any(item => item.Line == 2), "A wrong type is not said.");
        var open = EffectReader.Read(File("signal Hit", "on Hit {", "  outputSignal(name: 'Echo')"));
        Require(open.Problems.Any(item => item.Line == 2 && item.Message.Contains('}')) && open.Graph.Connections.Count == 1, "A missing } is not said.");
    }

    /// <summary>A named reroute is a name in the text, and its cards stand in the layout (NamedValues).</summary>
    private static void NamedValue()
    {
        var read = EffectReader.Read(File("speed = 1.6", "`Wind speed` = speed", "a1 = max(`Wind speed`, 1)", "a2 = max(a: `Wind speed`, b: `Wind speed`)"));
        Require(read.Problems.Count == 0 && read.Graph.Nodes.Count == 4 && read.Graph.Connections.Count == 4, $"A name for a value is not read: {read.Problems.FirstOrDefault()}");
        var named = read.Graph.Nodes.Single(node => node.Kind.Value == "NamedRerouteDeclaration");
        Require(named.Parameters is [{ Id: "name" } name] && name.Value.GetString() == "Wind speed", "The reroute has not the name of its line.");
        RoundTrip(read.Graph, "A name for a value");

        // One card for a1, one for both pins of a2, one that nobody reads and one that no declaration belongs to.
        GraphNodeSnapshot Use(int number, string of) => new(new($"39500000-0000-4000-8000-0000000000a{number}"), new("NamedRerouteUsage"), "Named Reroute Usage", number * 10, 5, named.PortType, named.PortCategory,
            Parameters: [new("name", "string", JsonSerializer.SerializeToElement(of))]) { IsPolymorphic = named.IsPolymorphic };
        var uses = new[] { Use(1, "Wind speed"), Use(2, "Wind speed"), Use(3, "Wind speed"), Use(4, "Nobody") };
        Guid Id(string line) => read.Graph.Nodes.Single(node => node.Name == line).Id;
        var graph = read.Graph with
        {
            Nodes = [uses[1], .. read.Graph.Nodes, uses[0], uses[2], uses[3]],
            Connections = [.. read.Graph.Connections.Select(wire => wire.SourceNodeId != named.Id ? wire : wire with { SourceNodeId = wire.TargetNodeId == Id("a1") ? uses[0].Id : uses[1].Id })]
        };
        RoundTrip(graph, "Cards that read a name");
        var text = EffectPrinter.Print(graph).Graphs[EffectFile.Main];
        Require(text.Code.Contains("`Wind speed` = speed") && text.Code.Contains("a1 = max(`Wind speed`, 1)") && text.Code.Contains("a2 = max(`Wind speed`, `Wind speed`)"), $"The cards stand in the code:\n{string.Join('\n', text.Code)}");
        Require(text.Code.Count(line => line.Contains("namedReroute", StringComparison.Ordinal)) == 1 && ((JsonArray)text.Layout["Wind speed"]!["uses"]!).Count == 3, "A card is lost, or one that belongs to nobody is no line.");

        // Somebody writes the text: a pin that reads something else leaves its card, and a card without pins goes.
        var file = EffectPrinter.Print(graph);
        var code = file.Graphs[EffectFile.Main].Code;
        code[code.IndexOf("a1 = max(`Wind speed`, 1)")] = "a1 = max(speed, 1)";
        var changed = EffectReader.Read(EffectFile.Read(file.Write()));
        Require(!changed.HasClosedLines && changed.Graph.Nodes.Count == graph.Nodes.Count - 1 && changed.Graph.Connections.Count == graph.Connections.Count, $"A changed line does not leave its card: {changed.Graph.Nodes.Count} of {graph.Nodes.Count} cards, {changed.Graph.Connections.Count} of {graph.Connections.Count} wires. {changed.Problems.FirstOrDefault()}");
        RoundTrip(changed.Graph, "A changed line");

        // Two declarations of one name: the first one has it, and both keep it.
        var second = named with { Id = new("39500000-0000-4000-8000-0000000000b1") };
        var twice = graph with { Nodes = [.. graph.Nodes, second], Connections = [.. graph.Connections, read.Graph.Connections.First(wire => wire.TargetNodeId == named.Id) with { TargetNodeId = second.Id }] };
        var again = RoundTrip(twice, "Two reroutes of one name");
        Require(again.Graph.Nodes.Count(node => node.Kind == named.Kind && node.Parameters![0].Value.GetString() == "Wind speed") == 2, "One of two reroutes has another name.");
    }

    /// <summary>A reroute with the name of the line that it reads is no line of its own.</summary>
    private static void NameOfItsOwnLine()
    {
        var read = EffectReader.Read(File("place : input Vector3 = (0, 0, 0)", "other = max(place, 1)", "third = max(place, 2)", "fourth = max(place, 3)"));
        var place = read.Graph.Nodes.Single(node => node.Name == "place");
        var named = NamedValues.Make(NamedValues.Declaration, new("39500000-0000-4000-8000-0000000000c1"), "place", null, 10, 20);
        var use = NamedValues.Make(NamedValues.Usage, new("39500000-0000-4000-8000-0000000000c2"), "place", "From far away", 30, 40);
        Guid Id(string line) => read.Graph.Nodes.Single(node => node.Name == line).Id;
        var port = read.Graph.Connections[0].SourcePortId;
        var graph = read.Graph with
        {
            Nodes = [named, use, .. read.Graph.Nodes],
            Connections = [new(place.Id, named.Id, "in", port), .. read.Graph.Connections.Select(wire => wire.TargetNodeId == Id("other") ? wire with { SourceNodeId = named.Id, SourcePortId = "out" }
                : wire.TargetNodeId == Id("third") ? wire with { SourceNodeId = use.Id, SourcePortId = "out" } : wire)]
        };
        RoundTrip(graph, "A reroute with the name of its line");
        var file = EffectPrinter.Print(graph);
        var code = file.Graphs[EffectFile.Main].Code;
        Require(code.Count == 4 && code.Contains("other = max(place, 1)") && code.Contains("third = max(place, 2)"), $"The reroute is a line of its own:\n{string.Join('\n', code)}");
        for (var index = 0; index < code.Count; index++) code[index] = code[index].Replace("max(place, 1)", "max(1, 1)").Replace("max(place, 2)", "max(2, 2)");
        var alone = EffectReader.Read(EffectFile.Read(file.Write()));
        Require(!alone.HasClosedLines && alone.Graph.Nodes.Count == 4 && alone.Graph.Connections.Count == 1, "A name that nobody reads keeps its cards.");
        // Another first reroute has the name, so this one is a line, and both stay.
        RoundTrip(graph with { Nodes = [named with { Id = new("39500000-0000-4000-8000-0000000000c3") }, .. graph.Nodes] }, "A name that another reroute has");
    }

    private static void Vectors()
    {
        var read = EffectReader.Read(File("speed = 1.6", "place = vector3(speed, 0, speed)", "tint = vector4(1, speed, 0, 1)", "flat = vector2(x: speed, y: 2)", "still = (1, 2, 3)"));
        Require(read.Problems.Count == 0 && read.Graph.Connections.Count == 4, $"A vector is not made of its lanes: {read.Problems.FirstOrDefault()}");
        Require(read.Graph.Nodes.Select(node => node.Kind.Value).SequenceEqual(["Float", "ComposeVector3", "ComposeVector4", "ComposeVector2", "FloatX3"]), "A vector is another node.");
        var code = EffectPrinter.Print(RoundTrip(read.Graph, "Vectors").Graph).Graphs[EffectFile.Main].Code;
        Require(code.Contains("place = vector3(speed, 0, speed)") && code.Contains("tint = vector4(1, speed, 0, 1)") && code.Contains("flat = vector2(speed, 2)"), $"A vector is not written with its lanes in order:\n{string.Join('\n', code)}");
        var wrong = EffectReader.Read(File("speed = 1.6", "place = vector2(speed, 0, speed)"));
        Require(wrong.HasClosedLines, "A lane too many is taken.");
    }

    private static void UnknownNode()
    {
        var file = File("speed = 1.6", "wind = my.pack.Wind(speed, strength: 2, name: 'x', mode: int 3)", "`other one` = unknown('My other/Wind', wind.gust)", "sum = max(wind, 1)");
        var read = EffectReader.Read(file);
        Require(!read.HasClosedLines && read.Problems.Count == 2 && read.Graph.Nodes.Count(node => UnknownNodes.IsUnknown(node.Kind)) == 2, $"An unknown node is not kept as one: {string.Join("; ", read.Problems)}");
        Require(read.Graph.Connections.Count == 3, "An unknown node loses a wire.");
        Kept(file, read, "wind = my.pack.Wind(speed, strength: 2, name: 'x', mode: int 3)");
    }

    /// <summary>A real effect, damaged in many ways with a fixed seed: it is always read, and each damaged line is still there afterwards.</summary>
    private static void ClosedLinesComeBack()
    {
        foreach (var name in new[] { "HitShield", "CpuFountain", "SoundSignals" }) Damage(name, 395, 60);
    }

    private static void Damage(string sample, int seed, int turns)
    {
        using var stream = System.IO.File.OpenRead(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj"));
        var good = EffectPrinter.Print(ProjectDocumentReader.LoadAsync(stream, false).GetAwaiter().GetResult().Graph).Write();
        var random = new Random(seed);
        const string signs = "(){}.:,=+-*/@'`\\ 0a\"#\u3042\ud83d";
        for (var turn = 0; turn < turns; turn++)
        {
            var file = EffectFile.Read(good);
            var graph = file.Graphs.Values.ElementAt(random.Next(file.Graphs.Count));
            for (var count = random.Next(1, 4); count > 0 && graph.Code.Count > 0; count--)
            {
                var index = random.Next(graph.Code.Count);
                var line = graph.Code[index];
                var at = random.Next(line.Length + 1);
                switch (random.Next(6))
                {
                    case 0: graph.Code[index] = line[..at]; break;
                    case 1: graph.Code[index] = line.Insert(at, signs[random.Next(signs.Length - 1)].ToString()); break;
                    case 2: graph.Code[index] = at < line.Length ? line.Remove(at, 1) : line; break;
                    case 3: graph.Code.RemoveAt(index); break;
                    case 4: graph.Code.Insert(index, line); break;
                    default: (graph.Code[index], graph.Code[0]) = (graph.Code[0], line); break;
                }
            }
            var damaged = file.Write();
            var read = EffectReader.Read(EffectFile.Read(damaged));
            var printed = EffectPrinter.Print(read.Graph);
            var lines = printed.Graphs.Values.SelectMany(item => item.Code).ToHashSet(StringComparer.Ordinal);
            foreach (var problem in read.Problems.Where(item => item.Kind == EffectProblemKind.Closed))
                Require(lines.Contains(file.Graphs[problem.Graph].Code[problem.Line - 1]), $"{sample}, seed {seed}, turn {turn}: a closed line is lost: {problem}");
            foreach (var (path, before) in file.Graphs)
                foreach (var (name, _) in before.Data)
                    Require(printed.Graphs.TryGetValue(path, out var after) && after.Data.ContainsKey(name), $"{sample}, seed {seed}, turn {turn}: the data of '{name}' in '{path}' is lost.");
            var again = EffectReader.Read(EffectFile.Read(printed.Write()));
            Require(Same(read.Graph, again.Graph), $"{sample}, seed {seed}, turn {turn}: a damaged effect is another one after it was printed.");
            Require(EffectPrinter.Print(again.Graph).Write() == printed.Write(), $"{sample}, seed {seed}, turn {turn}: a damaged effect is printed in another way the second time.");
            // A card beside a closed line is deleted: the rest can still be written, with the closed lines in it.
            var gone = read.Graph.Nodes.Count == 0 ? Guid.Empty : read.Graph.Nodes[random.Next(read.Graph.Nodes.Count)].Id;
            var fewer = read.Graph with
            {
                Nodes = read.Graph.Nodes.Where(node => node.Id != gone).ToArray(),
                Connections = read.Graph.Connections.Where(wire => wire.SourceNodeId != gone && wire.TargetNodeId != gone).ToArray()
            };
            var rest = EffectPrinter.Print(fewer);
            foreach (var node in fewer.Nodes.Where(node => EffectReader.IsClosed(node.Kind)))
                Require(rest.Graphs[EffectFile.Main].Code.Contains(node.Parameters![0].Value.GetString()!), $"{sample}, seed {seed}, turn {turn}: a closed line is lost when a card beside it is deleted.");
            EffectReader.Read(EffectFile.Read(rest.Write()));
        }
    }

    private static void DamagedFile()
    {
        var good = File(Written.Where((_, index) => index != 1).ToArray()).Write();
        for (var length = 0; length < good.TrimEnd().Length; length += 7) Refused(() => EffectFile.Read(good[..length]), $"A file cut after {length} letters is read.");
        foreach (var text in new[]
        {
            "[]", "{}", "{\"format\":2,\"graphs\":{}}", "{\"format\":1}", "{\"format\":1,\"graphs\":[]}", "{\"format\":1,\"graphs\":{\"main\":{}}}", "{\"format\":1,\"graphs\":{\"main\":{\"code\":[1]}}}",
            "{\"format\":1,\"graphs\":{\"main\":{\"code\":[]},\"main\":{\"code\":[]}}}", "{\"format\":1,\"assetId\":\"x\",\"graphs\":{\"main\":{\"code\":[]}}}", "{\"format\":1,\"graphs\":{\"main\":{\"code\":[],\"ids\":{\"a\":1}}}}"
        }) Refused(() => EffectFile.Read(text), $"{text} is read.");
        Refused(() => EffectReader.Read(EffectFile.Read("{\"format\":1,\"graphs\":{\"other\":{\"code\":[]}}}")), "An effect without its outermost graph is read.");

        // What this version does not know, and what nothing uses, is kept.
        var root = (JsonObject)JsonNode.Parse(good)!;
        root["future"] = new JsonObject { ["a"] = 1 };
        root["graphs"]!["main"]!["later"] = "b";
        root["graphs"]!["nobody"] = new JsonObject { ["code"] = new JsonArray("x = 1") };
        var read = EffectReader.Read(EffectFile.Read(root.ToJsonString()));
        var back = (JsonObject)JsonNode.Parse(EffectPrinter.Print(read.Graph).Write())!;
        Require(JsonNode.DeepEquals(back["future"], root["future"]) && (string?)back["graphs"]!["main"]!["later"] == "b" && JsonNode.DeepEquals(back["graphs"]!["nobody"], root["graphs"]!["nobody"]),
            "Something that this version does not know is lost.");
        Require(read.Problems.Any(item => item.Graph == "nobody"), "A graph that nothing uses is not said.");
    }

    private static void DeepNesting()
    {
        foreach (var line in new[]
        {
            "a = " + new string('(', 200_000), "a = " + string.Concat(Enumerable.Repeat("max(", 50_000)), "a = b" + string.Concat(Enumerable.Repeat(".b", 50_000)),
            "a = " + new string('-', 100_000) + "1", string.Concat(Enumerable.Repeat("on a {", 20_000))
        })
        {
            var file = File(line);
            Kept(file, EffectReader.Read(EffectFile.Read(file.Write())), line);
        }
        Refused(() => EffectFile.Read(string.Concat(Enumerable.Repeat("{\"a\":", 100_000))), "JSON that is too deep is read.");

        // Graphs in graphs: 12 are allowed.
        foreach (var depth in new[] { 5, 40 })
        {
            var file = File("g = group()");
            var path = "g";
            for (var index = 1; index < depth; index++, path += "/g") file.Graphs[path] = new() { Code = ["g = group()"] };
            file.Graphs[path] = new() { Code = ["a = 1"] };
            var read = EffectReader.Read(file);
            Require(read.HasClosedLines == depth > EffectReader.MaximumDepth, $"{depth} graphs in each other: {string.Join("; ", read.Problems.Take(3))}");
            var printed = EffectPrinter.Print(read.Graph);
            Require(printed.Graphs.Count == file.Graphs.Count, $"{depth} graphs in each other lose some.");
        }
    }

    // ---- Names in place of ids

    /// <summary>Ids that a line still shows: the link of a particle parameter, a point set of another file, and a name that somebody gave.</summary>
    private static void OnlyKnownIds(EffectFile file, string sample)
    {
        foreach (var (path, graph) in file.Graphs)
        {
            foreach (var line in graph.Code.Where(line => NodePins.IsId(line) || System.Text.RegularExpressions.Regex.IsMatch(line, @"\.p[0-9]+: |\bcase_m?[0-9]+: ")))
                Require(line.Contains("image.particleParam(", StringComparison.Ordinal) || line.Contains("pointSet.externalPoints(", StringComparison.Ordinal),
                    $"{sample}, {path}: a line shows an id: {line}");
            Require(EffectReader.Targets(graph.Settings).All(target => !target.ContainsKey("NodeId")), $"{sample}, {path}: an exposed value shows the id of its node.");
        }
    }

    /// <summary>The same graph and the same text, whatever is wrong in it.</summary>
    private static EffectRead Unchanged(EffectFile file, string what)
    {
        var read = EffectReader.Read(EffectFile.Read(file.Write()));
        var printed = EffectPrinter.Print(read.Graph);
        foreach (var (path, graph) in file.Graphs)
            Require(printed.Graphs[path].Code.SequenceEqual(graph.Code), $"{what}: the text of '{path}' is another one:\n{string.Join('\n', printed.Graphs[path].Code)}");
        Require(Same(read.Graph, EffectReader.Read(EffectFile.Read(printed.Write())).Graph), $"{what}: the graph is another one after it was printed.");
        return read;
    }

    private static EffectFile Material(string pins)
    {
        const string constant = "image.constant(red: 1, green: 1, blue: 1, alpha: 1, exposed: 'red,blue')";
        var file = File("strength = 2", $"picture = material({pins})");
        // Names that are words of the language, that need quotes, and that look like a pin of another line.
        file.Graphs["picture"] = new() { Code = [$"`true` = {constant}", $"`two words` = {constant}", $"`a.red` = {constant}", $"a = {constant}", $"光 = {constant}",
            "both = `true` + a", "image.result(color: both)"] };
        return file;
    }

    private static void PinsOfNodesInside()
    {
        const string all = "true.red: strength, `two words`.blue: strength, `a.red`.red: strength, a.red: strength, 光.blue: strength";
        var read = Unchanged(Material(all), "Pins of the nodes inside");
        Require(read.Problems.Count == 0, $"Pins of the nodes inside: {read.Problems.FirstOrDefault()}");
        Require(read.Graph.Connections.Count == 5 && read.Graph.Connections.All(wire => ProceduralResourceSchema.TryParseScalarPort(wire.TargetPortId, out _, out var index) && index is 0 or 2),
            "A pin of a node inside does not keep its key.");
        foreach (var wrong in new[] { "a.rad: strength", "a.green: strength", "a.p0: strength", "nobody.red: strength" })
        {
            read = Unchanged(Material(wrong), wrong);
            Require(read.Problems.Any(item => item is { Graph: EffectFile.Main, Line: 2, Column: 20, Kind: EffectProblemKind.Closed } && item.Message.Contains("a.red, a.blue", StringComparison.Ordinal)),
                $"'{wrong}' is not refused with the names that there are: {read.Problems.FirstOrDefault()}");
        }
        // The pin is gone, and the wire is still there.
        read = EffectReader.Read(Material("a.red: strength"));
        var gone = read.Graph with { Nodes = read.Graph.Nodes.Select(node => node.ChildGraph is not { } child ? node : node with { ChildGraph = child with { Nodes = child.Nodes.Select(inner =>
            inner with { Parameters = inner.Parameters?.Where(item => item.Id != "exposed").ToArray() }).ToArray() } }).ToArray() };
        var text = EffectPrinter.Print(gone);
        Require(text.Graphs[EffectFile.Main].Code[1].Contains(gone.Connections[0].TargetPortId + ": strength", StringComparison.Ordinal), "A pin that is gone does not keep its id.");
        read = Unchanged(text, "A pin that is gone");
        Require(Same(read.Graph, gone) && !read.HasClosedLines && read.Problems.Any(item => item is { Line: 2, Column: 20, Kind: EffectProblemKind.Wrong }), "A wire to a pin that is gone is lost, or nobody says it.");
    }

    /// <summary>A name that two pins or a value would share belongs to none of them, and each pin has a text of its own that leads back to it.</summary>
    private static void PinsThatCouldMeanTwoThings()
    {
        var definition = GraphNodeDefinition.All.First(item => item.Kind.Value.StartsWith("EnumSelectFloat_", StringComparison.Ordinal));
        GraphInputPortDefinition Case(int value, string name) => new(GraphEnumBranchSchema.CasePortId(value), name, "Float", GraphPortCategory.Parameter) { Call = name };
        var pins = NodePins.Of(definition with { InputPorts = [Case(1, "selector"), Case(2, "case_3"), Case(3, "fallback"), Case(4, "Two Words"), Case(5, "on"), Case(-6, "Same"), Case(7, "Same"),
            new("selector", "Enum", "Float", GraphPortCategory.Parameter)] }, null, _ => null);
        var expected = new Dictionary<string, string>
        {
            ["case_1"] = "case_1", ["case_2"] = "case_2", ["case_3"] = "case_3", ["case_4"] = "`Two Words`", ["case_5"] = "on", ["case_m6"] = "Same", ["case_7"] = "case_7", ["selector"] = "selector"
        };
        foreach (var (port, text) in expected)
            Require(pins.InputText(port) == text && pins.Input(text) == port, $"The pin {port} is called {pins.InputText(port)} and not {text}.");
        // Each enum has its own words, and a call or an input of the graph gives the same node again.
        foreach (var kind in GraphEnumDefinition.All.Keys.SelectMany(id => new[] { GraphEnumBranchSchema.ValueKind(id), GraphEnumBranchSchema.GroupInputKind(id), GraphEnumBranchSchema.GroupOutputKind(id) }))
            Require(EffectCalls.Name(new(kind)) is { } call && call.Contains('.') && EffectCalls.Find(call)?.Kind.Value == kind, $"{kind} has no call that leads back to it.");
        var file = File("choice = group(Phase: phase)", "phase = enumValue.LifecyclePhase(value: .Loop)", "speed = enumSelectScalar.LifecyclePhase(selector: phase, Start: number, End: number)", "number = 2");
        file.Graphs["choice"] = new() { Code = ["Phase : input LifecyclePhase = .End"] };
        var read = Unchanged(file, "Enums");
        Require(read.Problems.Count == 0 && read.Graph.Connections.Count == 4, $"Enums: {read.Problems.FirstOrDefault()}");
    }

    /// <summary>A pin whose id is one letter has the word of its card in the text. The exceptions: pins that are called A and B, and those beside a value of the same name.</summary>
    private static void NamesOfPins()
    {
        var named = 0;
        foreach (var definition in GraphNodeDefinition.Core)
        {
            var pins = NodePins.Of(definition, null, _ => null);
            foreach (var port in definition.InputPorts ?? [])
            {
                var text = pins.InputText(port.Id);
                if (port.Id.Length == 1 && text == port.Id && !port.Name.Equals(port.Id, StringComparison.OrdinalIgnoreCase) && !port.Name.StartsWith("Input ", StringComparison.Ordinal) &&
                    !(port.Name == "Value" && definition.Parameters.Any(item => item.Id == "value")))
                    throw new InvalidOperationException($"{definition.Kind.Value}: the text says '{text}' for the pin '{port.Name}'. Give it a \"call\".");
                if (port.Call is null || port.Id.Length != 1) continue;
                named++;
                Require(text == port.Call && pins.Input(text) == port.Id && pins.Input(port.Id) == port.Id && pins.Inputs.Count(name => name == text) == 1 && !pins.Inputs.Contains(port.Id),
                    $"{definition.Kind.Value}: '{port.Call}' and '{port.Id}' do not both mean the pin.");
                Require(definition.Parameters.All(item => item.Id != port.Id) || pins.Value(text)?.Id == port.Id && pins.Value(port.Id)?.Id == port.Id && pins.ValueText(port.Id) == text, $"{definition.Kind.Value}: the value of '{text}' has another name.");
            }
        }
        Require(named > 50, $"Only {named} pins have a word.");
    }

    /// <summary>Text with the ids of the pins: in the lines, in the data and in the layout. Both the id and the name are read; the name is written.</summary>
    private static void IdsAsNames()
    {
        static EffectFile Written(string value, string low, string high, string y, string x)
        {
            var file = File("speed = 5", "`Wind speed` = speed", $"held = clamp({value}: speed, {low}: @, {high}: `Wind speed`)", $"turned = atan2({x}: `Wind speed`, {y}: 2)", $"reads = held.{high}");
            var text = file.Graphs[EffectFile.Main];
            text.Data["held"] = JsonNode.Parse($$"""{ "values": { "{{low}}": { "type": "float", "value": 0.25 } }, "held": { "{{value}}": { "type": "float", "value": 3 } } }""");
            text.Layout["Wind speed"] = JsonNode.Parse($$"""{ "x": 1, "y": 2, "uses": [{ "x": 3, "y": 4, "to": ["held.{{high}}", "turned.{{x}}"] }] }""");
            return file;
        }
        EffectRead before = EffectReader.Read(Written("a", "b", "c", "a", "b")), today = EffectReader.Read(Written("value", "min", "max", "y", "x"));
        Require(before.Problems.Count == 0 && today.Problems.Count == 0, "Not read: " + string.Join("; ", before.Problems.Concat(today.Problems)));
        Require(Same(before.Graph, today.Graph), "The ids give another graph.");
        var clamp = before.Graph.Nodes.Single(node => node.Kind.Value == "Clamp");
        Require(before.Graph.Connections.Count(wire => wire.TargetNodeId == clamp.Id && wire.TargetPortId is "a" or "c") >= 2 && clamp.Parameters!.Single(item => item.Id == "b").Value.GetDouble() == .25 &&
            clamp.Parameters!.Single(item => item.Id == "a").Value.GetDouble() == 3 && before.Graph.Nodes.Any(node => node.Kind == NamedValues.Usage) &&
            before.Graph.Nodes.Any(node => node.ReadsParameter?.ParameterId == "c"), "A value, a card or a wire is lost.");
        var printed = EffectPrinter.Print(before.Graph).Write();
        Require(new[] { "reads = held.max", "\"held.max\"", "\"turned.x\"", "{\"value\":{" }.All(part => printed.Contains(part, StringComparison.Ordinal)),
            "The names of today are not written: " + printed);
        foreach (var code in new[] { "held = clamp(a: 1, value: 2)", "held = clamp(min: 1, b: 2)", "held = clamp(max: speed, c: speed)" })
            Require(EffectReader.Read(File("speed = 5", code)).HasClosedLines, $"'{code}' gives one pin two values.");
        // A word that a pin had before is no word of it any more.
        Require(EffectReader.Read(File("speed = 5", "whole = floor(src: speed)")).HasClosedLines, "A former word of Floor is read.");
        Require(EffectReader.Read(File("speed : input Int32 = 1")).HasClosedLines && !EffectReader.Read(File("speed : input Int = 1")).HasClosedLines, "Int32 is no type of an input.");
    }

    private static void Renderers()
    {
        using var stream = System.IO.File.OpenRead(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj"));
        var good = EffectPrinter.Print(ProjectDocumentReader.LoadAsync(stream, false).GetAwaiter().GetResult().Graph).Write();
        Require(!good.Contains("rendererType", StringComparison.Ordinal), "A renderer is said inside its own card.");
        var (path, index) = EffectFile.Read(good).Graphs.SelectMany(pair => pair.Value.Code.Select((line, at) => (pair.Key, at, line))).Where(item => item.line.Contains("render.output(", StringComparison.Ordinal))
            .Select(item => (item.Key, item.at)).First();
        (EffectFile File, int Column) With(string value)
        {
            var file = EffectFile.Read(good);
            var line = file.Graphs[path].Code[index];
            var start = line.IndexOf("render.output(", StringComparison.Ordinal) + "render.output(".Length;
            file.Graphs[path].Code[index] = $"{line[..start]}rendererType: {value}, {line[start..]}";
            return (file, start + "rendererType: ".Length + 1);
        }
        static GraphNodeSnapshot Output(GraphSnapshot graph, string wanted) => All(graph).First(node => node.Kind.Value == RenderGraphSchema.OutputKind &&
            node.Parameters!.Any(item => item.Id == RenderGraphSchema.RendererTypeParameter && item.Value.GetString() == wanted));
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);
        var wires = EffectReader.Read(EffectFile.Read(good)).Graph is var graph ? Wires(graph) : 0;
        static int Wires(GraphSnapshot graph) => graph.Connections.Count + graph.Nodes.Sum(node => node.ChildGraph is { } child ? Wires(child) : 0);

        // Nobody knows the order of the pins without a renderer, so the wires come after the values when it is printed.
        static EffectRead Unordered(EffectFile file)
        {
            var read = EffectReader.Read(file);
            Require(Same(read.Graph, Unchanged(EffectPrinter.Print(read.Graph), "A renderer that is not known").Graph), "A renderer that is not known makes another graph.");
            return read;
        }

        // Every renderer has a name of its own.
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.RenderGraph is not null && !UnknownNodes.IsUnknown(item)))
            Require(EffectCalls.Renderer(definition.TypeId.ToString("D")) is { } call && call == EffectCalls.Name(definition.Kind) && EffectCalls.RendererId(call) == definition.TypeId.ToString("D"),
                $"The renderer {definition.Kind.Value} has no name that leads back to it.");
        // The words of the former GPU card: only files that have such a card use them, nobody is offered them.
        Require(!EffectCalls.All.Concat(EffectCalls.RendererList.Split(", ")).Any(call => call.StartsWith("gpuParticle", StringComparison.Ordinal)), "A word of the former GPU card is offered.");
        var former = EffectFile.Read(good);
        var at = former.Graphs.First(pair => pair.Value.Code.Any(line => line.Contains("particle.spriteRenderer(", StringComparison.Ordinal)));
        var row = at.Value.Code.FindIndex(line => line.Contains("particle.spriteRenderer(", StringComparison.Ordinal));
        at.Value.Code[row] = at.Value.Code[row].Replace("particle.spriteRenderer(", "gpuParticle.spriteRenderer(", StringComparison.Ordinal);
        Require(EffectReader.Read(former).Problems.Any(item => item.Graph == at.Key && item.Line == row + 1 && item.Message.EndsWith("It is called particle.spriteRenderer.", StringComparison.Ordinal)),
            "A former word in the Particle card of today is not told.");
        // One that nobody knows keeps its id and its wires; an id in another writing stays as it is.
        const string unknown = "12345678-1234-4234-8234-123456789abc";
        var (file, column) = With($"'{unknown}'");
        var read = Unordered(file);
        Output(read.Graph, unknown);
        Require(Wires(read.Graph) == wires && !read.HasClosedLines, "A renderer that is not known loses a wire.");
        Require(read.Problems.Any(item => item.Graph == path && item.Line == index + 1 && item.Column == column && item.Kind == EffectProblemKind.Wrong && item.Message.Contains("particle.spriteRenderer", StringComparison.Ordinal)),
            $"A renderer that is not known is not said: {string.Join("; ", read.Problems)}");
        var known = EffectCalls.RendererId("particle.spriteRenderer")!;
        read = Unordered(With($"'{known.ToUpperInvariant()}'").File);
        Output(read.Graph, known.ToUpperInvariant());
        read = Unordered(With("string 'particle.spriteRenderer'").File);
        Output(read.Graph, "particle.spriteRenderer");
        (file, column) = With("'particle.spritDraw'");
        read = EffectReader.Read(file);
        Require(EffectPrinter.Print(read.Graph).Graphs[path].Code.Contains(file.Graphs[path].Code[index]), "A line with a wrong renderer is lost.");
        Require(read.Problems.Any(item => item.Graph == path && item.Line == index + 1 && item.Column == column && item.Kind == EffectProblemKind.Closed && item.Message.Contains("particle.spriteRenderer", StringComparison.Ordinal)),
            $"A renderer with a wrong name is not said: {string.Join("; ", read.Problems)}");
    }

    private static void ExposedValues()
    {
        EffectFile Group(string line)
        {
            var file = File("lamp = group()");
            file.Graphs["lamp"] = new() { Code = ["`on` = 1", "other = 2"], Settings = (JsonObject)JsonNode.Parse(
                $$"""{"ExposedItems":[{"Id":"39500000-0000-4000-8000-000000000002","Name":"Light","Description":"","Category":"","Order":0,"Editor":"parameter","Targets":[{"Line":"{{line}}","ParameterId":"value"}]}]}""")! };
            return file;
        }
        var read = Unchanged(Group("on"), "An exposed value");
        var child = read.Graph.Nodes[0].ChildGraph!;
        Require(read.Problems.Count == 0 && child.ExposedItems![0].Targets[0].NodeId == child.Nodes[0].Id, $"An exposed value does not find its line: {read.Problems.FirstOrDefault()}");
        Require((string?)EffectReader.Targets(EffectPrinter.Print(read.Graph).Graphs["lamp"].Settings).Single()["Line"] == "on", "An exposed value does not name its line.");
        read = Unchanged(Group("nobody"), "An exposed value without its line");
        Require(read.Problems.Any(item => item.Graph == "lamp" && item.Message.Contains("'nobody'", StringComparison.Ordinal) && item.Message.Contains("on, other", StringComparison.Ordinal)), "An exposed value without its line is not said.");
    }

    // ---- Tools

    private static EffectFile File(params string[] code)
    {
        var file = new EffectFile { AssetId = new("39500000-0000-4000-8000-000000000001") };
        file.Graphs[EffectFile.Main] = new() { Code = [.. code] };
        return file;
    }

    private static EffectRead RoundTrip(GraphSnapshot graph, string name)
    {
        var text = EffectPrinter.Print(graph).Write();
        var read = EffectReader.Read(EffectFile.Read(text));
        Require(Same(EffectForm.Of(graph), read.Graph), $"{name} is another graph after it was printed and read.");
        Require(EffectPrinter.Print(graph).Write() == text, $"{name} is not printed in the same way each time.");
        Require(EffectPrinter.Print(read.Graph).Write() == text, $"{name} is printed in another way after it was read.");
        return read;
    }

    private static void Kept(EffectFile file, EffectRead read, string line)
    {
        var printed = EffectPrinter.Print(read.Graph);
        Require(printed.Graphs[EffectFile.Main].Code.Contains(line), $"'{Cut(line)}' does not come back:\n{Cut(string.Join('\n', printed.Graphs[EffectFile.Main].Code))}");
        Require(Same(read.Graph, EffectReader.Read(EffectFile.Read(printed.Write())).Graph), $"'{Cut(line)}' is something else after it was printed.");
    }

    private static string Cut(string text) => text.Length <= 400 ? text : text[..400] + "…";
    private static bool Same(GraphSnapshot left, GraphSnapshot right) => JsonSerializer.Serialize(Bare(left), Json) == JsonSerializer.Serialize(Bare(right), Json);

    /// <summary>Without the ids that are not saved, those of comments, of the keys of curves and of the cards that are no lines.</summary>
    internal static GraphSnapshot Bare(GraphSnapshot graph)
    {
        var uses = NamedValues.Of(graph).Keys.ToHashSet();
        var ids = graph.Nodes.Where(node => uses.Contains(node.Id)).Select((node, index) => (node.Id, index)).ToDictionary(item => item.Id, item => new Guid(item.index + 1, 0, 0, new byte[8]));
        return graph with
        {
            Nodes = graph.Nodes.Select(node => EffectForm.WithKeys(node, _ => Guid.Empty) with
            {
                Id = node.Kind == GraphNodeKind.Comment ? Guid.Empty : ids.GetValueOrDefault(node.Id, node.Id), ChildGraph = node.ChildGraph is { } child ? Bare(child) : null
            }).ToArray(),
            Connections = graph.Connections.Select(wire => wire with { SourceNodeId = ids.GetValueOrDefault(wire.SourceNodeId, wire.SourceNodeId), TargetNodeId = ids.GetValueOrDefault(wire.TargetNodeId, wire.TargetNodeId) }).ToArray()
        };
    }

    private static void Refused(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException error) when (!string.IsNullOrWhiteSpace(error.Message)) { return; }
        throw new InvalidOperationException(message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
