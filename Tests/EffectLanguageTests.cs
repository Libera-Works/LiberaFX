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

    public static void Run()
    {
        Calls();
        EveryNode();
        WrittenByHand();
        Errors();
        UnknownNode();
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
                // A sample that needs names of a project does not export here; then it says the same after the round trip.
                var (before, after) = (Packages(graph, file), Packages(read.Graph, file));
                Require(before.Error == after.Error, $"{name}: the export says '{after.Error}' instead of '{before.Error}'.");
                Require(before.Files.Keys.SequenceEqual(after.Files.Keys), $"{name}: the export has other files.");
                foreach (var (part, bytes) in before.Files) Require(bytes.AsSpan().SequenceEqual(after.Files[part]), $"{name}: {part} has other bytes.");
                if (before.Error is null) Interlocked.Increment(ref exported);
            }
            catch (Exception error) { problems.Add($"{name}: {error.Message}"); }
        });
        Require(problems.IsEmpty, string.Join('\n', problems.Order(StringComparer.Ordinal)));
        Require(exported >= files.Length - 2, $"Only {exported} of {files.Length} samples were exported.");
        Console.WriteLine($"{files.Length} samples are the same graph again, {exported} of them give the same package bytes, the others do not export either way.");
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
        var printed = EffectPrinter.Print(read.Graph, read.Names, read.Loose);
        Require(printed.Graphs[EffectFile.Main].Code.SequenceEqual(file.Graphs[EffectFile.Main].Code), "The printer changes text that was right:\n" + string.Join('\n', printed.Graphs[EffectFile.Main].Code));
        Require(printed.Ids.Count == 0, "An id that follows from its line is written.");
    }

    private static void Errors()
    {
        var wrongPlaces = new List<string>();
        // The line, the column where it is wrong, and what the message has to name.
        foreach (var (line, column, words) in new[]
        {
            ("wind = nothing(1)", 8, "value needs the name"), ("wind = clamp(speeed)", 14, "'speeed'"), ("wind = clamp(speed", 19, "missing"),
            ("wind = clamp(speed) * 2", 21, "too much"), ("wind = speed * 2 * 3", 18, "line of its own"), ("wind = clamp(speed, max(speed, 1))", 21, "line of its own"),
            ("wind = speed", 8, "another name"), ("wind = clamp(speed, q: 1)", 21, "no q"), ("wind = clamp(speed, q: speed)", 21, "no pin q"), ("wind = clamp(a: 'text')", 17, "a number"),
            ("wind = clamp(a: 1, a: 2)", 23, "two values"), ("wind = clamp(a: speed, a: speed)", 27, "a wire already"), ("wind = 1.6.2", 8, "no number"), ("wind = 01", 8, "no number"),
            ("wind = 1e999", 8, "too large"), ("wind = 'text", 8, "closing"), ("wind = \"text\"", 8, "single quotes"), ("wind = (1, 2, 3, 4, 5)", 8, "not 5"), ("wind = (1, speed)", 12, "Only numbers"),
            ("wind", 1, "no line"), ("= 5", 1, "no line"), ("speed = 5", 1, "taken by line 1"), ("wind : input Nothing", 14, "'Nothing'"), ("wind : output Float", 8, "'input' or 'capture'"),
            ("wind = clamp(speed.q)", 14, "no output q"), ("wind = clamp(wind)", 14, "its own value"), ("wind = speed % 2", 14, "does not belong"), ("}", 1, "closes no"), ("on speed {", 4, "Signal"), ("on nobody {", 4, "'nobody'"),
            ("signal Hit : Nothing", 14, "'Nothing'"), ("wind = clamp(a: .Name)", 17, "no choice"), ("wind = clamp(a: @)", 14, "no value"), ("wind = ''", 8, "Only numbers"), ("wind = model()", 8, "'wind'"), ("output wind = 1", 15, "value of a line"),
            ("wind = clamp(a: int 1)", 0, ""), ("\u0000", 1, "does not belong"), ("wind = clamp(a: 1,,)", 19, "missing"), ("wind = 1 1", 10, "expected")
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
            var printed = EffectPrinter.Print(read.Graph, read.Names, read.Loose);
            var lines = printed.Graphs.Values.SelectMany(item => item.Code).ToHashSet(StringComparer.Ordinal);
            foreach (var problem in read.Problems.Where(item => item.Kind == EffectProblemKind.Closed))
                Require(lines.Contains(file.Graphs[problem.Graph].Code[problem.Line - 1]), $"{sample}, seed {seed}, turn {turn}: a closed line is lost: {problem}");
            foreach (var (path, before) in file.Graphs)
                foreach (var (name, _) in before.Data)
                    Require(printed.Graphs.TryGetValue(path, out var after) && after.Data.ContainsKey(name), $"{sample}, seed {seed}, turn {turn}: the data of '{name}' in '{path}' is lost.");
            var again = EffectReader.Read(EffectFile.Read(printed.Write()));
            Require(Same(read.Graph, again.Graph), $"{sample}, seed {seed}, turn {turn}: a damaged effect is another one after it was printed.");
            Require(EffectPrinter.Print(again.Graph, again.Names, again.Loose).Write() == printed.Write(), $"{sample}, seed {seed}, turn {turn}: a damaged effect is printed in another way the second time.");
            // A card beside a closed line is deleted: the rest can still be written, with the closed lines in it.
            var gone = read.Graph.Nodes.Count == 0 ? Guid.Empty : read.Graph.Nodes[random.Next(read.Graph.Nodes.Count)].Id;
            var fewer = read.Graph with
            {
                Nodes = read.Graph.Nodes.Where(node => node.Id != gone).ToArray(),
                Connections = read.Graph.Connections.Where(wire => wire.SourceNodeId != gone && wire.TargetNodeId != gone).ToArray()
            };
            var rest = EffectPrinter.Print(fewer, read.Names, read.Loose);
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
            "{\"format\":1,\"graphs\":{\"main\":{\"code\":[]},\"main\":{\"code\":[]}}}", "{\"format\":1,\"assetId\":\"x\",\"graphs\":{\"main\":{\"code\":[]}}}", "{\"format\":1,\"graphs\":{\"main\":{\"code\":[]}},\"ids\":{\"a\":1}}"
        }) Refused(() => EffectFile.Read(text), $"{text} is read.");
        Refused(() => EffectReader.Read(EffectFile.Read("{\"format\":1,\"graphs\":{\"other\":{\"code\":[]}}}")), "An effect without its outermost graph is read.");

        // What this version does not know, and what nothing uses, is kept.
        var root = (JsonObject)JsonNode.Parse(good)!;
        root["future"] = new JsonObject { ["a"] = 1 };
        root["graphs"]!["main"]!["later"] = "b";
        root["graphs"]!["nobody"] = new JsonObject { ["code"] = new JsonArray("x = 1") };
        var read = EffectReader.Read(EffectFile.Read(root.ToJsonString()));
        var back = (JsonObject)JsonNode.Parse(EffectPrinter.Print(read.Graph, read.Names, read.Loose).Write())!;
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
            var printed = EffectPrinter.Print(read.Graph, read.Names, read.Loose);
            Require(printed.Graphs.Count == file.Graphs.Count, $"{depth} graphs in each other lose some.");
        }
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
        Require(Same(graph, read.Graph) && GraphSnapshot.ContentEquals(graph, read.Graph), $"{name} is another graph after it was printed and read.");
        Require(EffectPrinter.Print(graph).Write() == text, $"{name} is not printed in the same way each time.");
        Require(EffectPrinter.Print(read.Graph, read.Names, read.Loose).Write() == text, $"{name} is printed in another way after it was read.");
        return read;
    }

    private static void Kept(EffectFile file, EffectRead read, string line)
    {
        var printed = EffectPrinter.Print(read.Graph, read.Names, read.Loose);
        Require(printed.Graphs[EffectFile.Main].Code.Contains(line), $"'{Cut(line)}' does not come back:\n{Cut(string.Join('\n', printed.Graphs[EffectFile.Main].Code))}");
        Require(Same(read.Graph, EffectReader.Read(EffectFile.Read(printed.Write())).Graph), $"'{Cut(line)}' is something else after it was printed.");
    }

    private static string Cut(string text) => text.Length <= 400 ? text : text[..400] + "…";
    private static bool Same(GraphSnapshot left, GraphSnapshot right) => JsonSerializer.Serialize(left, Json) == JsonSerializer.Serialize(right, Json);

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
