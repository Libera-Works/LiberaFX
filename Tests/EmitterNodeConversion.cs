using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>
/// One-off (#192 step 5; it goes with the old nodes): turns Emitter Sphere, Box and Circle, and the shape setting of a GPU
/// Spawn step, into shapes of the Attribute Graph. A node whose value reaches a place becomes Emit from Shape with a shape of
/// its own; one that only gives a velocity becomes Random In Sphere; one that nothing reads goes.
///   --convert-emitter-nodes report &lt;folder&gt;   writes no project: what each would become, and which played values change
///   --convert-emitter-nodes write &lt;folder&gt;    converts the projects of the folder
/// </summary>
internal static class EmitterNodeConversion
{
    private static readonly JsonSerializerOptions Json = new() { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } };

    public sealed class Result
    {
        public List<string> Shapes { get; } = [];
        public List<string> Random { get; } = [];
        public int Removed { get; set; }
        public List<string> Gpu { get; } = [];
        public int Count => Shapes.Count + Random.Count + Removed + Gpu.Count;
    }

    /// <summary>The samples written by their generators against the ones of the repository: what plays differently.</summary>
    public static void Compare(string before, string after)
    {
        var pairs = Directory.GetFiles(after, "*" + ProjectFileService.FileExtension).Order(StringComparer.Ordinal)
            .Select(path => (Before: Path.Combine(before, Path.GetFileName(path)), After: path)).Where(pair => File.Exists(pair.Before)).ToArray();
        var differences = PastAssetTests.Differences(pairs);
        for (var index = 0; index < pairs.Length; index++)
        {
            var (failure, played, exact) = differences[index];
            var old = EmitterNames.Any(File.ReadAllText(pairs[index].After).Contains) ? " OLD NODES LEFT" : "";
            Console.WriteLine($"{Path.GetFileNameWithoutExtension(pairs[index].After)}: " + (failure ?? (exact ? "the same" : played.Count == 0 ? "the same within the tolerance"
                : $"{played.Count} values: " + string.Join("; ", played.Take(3)))) + old);
        }
    }

    private static readonly string[] EmitterNames = ["\"CpuParticleEmitterSphere\"", "\"CpuParticleEmitterBox\"", "\"CpuParticleEmitterCircle\""];

    public static void Run(string mode, string folder)
    {
        if (mode is not ("report" or "write")) throw new ArgumentException("Use report or write.");
        var temporary = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "emitter-conversion");
        Directory.CreateDirectory(temporary);
        var projects = new List<(string Path, string Converted, Result Result)>();
        foreach (var path in Directory.GetFiles(folder, "*" + ProjectFileService.FileExtension, SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            var (text, result) = Project(File.ReadAllText(path));
            if (result.Count == 0) continue;
            var converted = mode == "write" ? path : Path.Combine(temporary, Path.GetFileName(path));
            File.WriteAllText(converted, text);
            projects.Add((path, converted, result));
        }
        if (mode == "write") { Console.WriteLine($"{projects.Count} projects converted."); return; }
        var differences = PastAssetTests.Differences(projects.Select(project => (project.Path, project.Converted)).ToArray());
        Console.WriteLine("| Project | Nodes | Shape | Random In Sphere | Removed | GPU Spawn | What plays |");
        Console.WriteLine("| --- | --- | --- | --- | --- | --- | --- |");
        for (var index = 0; index < projects.Count; index++)
        {
            var (path, _, result) = projects[index];
            var (failure, played, exact) = differences[index];
            var plays = failure is not null ? "FAILS: " + failure : played.Count == 0 ? exact ? "the same" : "the same within the tolerance"
                : $"{played.Count} values: " + string.Join("; ", played.Select(Short).Distinct().Take(6));
            Console.WriteLine($"| {Path.GetFileNameWithoutExtension(path)} | {result.Count} | {string.Join(", ", result.Shapes)} | {string.Join(", ", result.Random)} | {result.Removed} | {string.Join(", ", result.Gpu)} | {plays} |");
        }
        Console.WriteLine($"{projects.Count} projects, {projects.Sum(project => project.Result.Count)} nodes: {projects.Sum(project => project.Result.Shapes.Count)} shapes, " +
            $"{projects.Sum(project => project.Result.Random.Count)} random directions, {projects.Sum(project => project.Result.Removed)} removed, {projects.Sum(project => project.Result.Gpu.Count)} GPU Spawn steps.");
    }

    // "~ play.checkpoints[0].systems[Sparks].min[1]: ..." without the numbers.
    private static string Short(string line) => string.Concat(line.Split(": - ")[0].Split(" = ")[0].Where(letter => letter is not '~' and not '|')).Trim();

    // The document keeps everything but the graphs: the current one is at the top and in the history.
    private static (string Text, Result Result) Project(string text)
    {
        var document = JsonNode.Parse(text)!;
        var result = new Result();
        var states = new List<JsonNode> { document };
        if (document["History"]?["Entries"] is JsonArray entries) states.AddRange(entries.Select(entry => entry!["State"]).OfType<JsonObject>());
        for (var index = 0; index < states.Count; index++)
        {
            var state = states[index];
            if (state["Nodes"] is null) continue;
            var before = new GraphSnapshot(state["Nodes"].Deserialize<GraphNodeSnapshot[]>(Json)!, state["Connections"].Deserialize<GraphConnectionSnapshot[]>(Json)!);
            var each = new Result();
            var after = Convert(before, each);
            if (index == 0) result = each;
            if (each.Count == 0) continue;
            state["Nodes"] = Merge(state["Nodes"], JsonSerializer.SerializeToNode(before.Nodes, Json), JsonSerializer.SerializeToNode(after.Nodes, Json));
            state["Connections"] = Merge(state["Connections"], JsonSerializer.SerializeToNode(before.Connections, Json), JsonSerializer.SerializeToNode(after.Connections, Json));
        }
        return (document.ToJsonString(new JsonSerializerOptions { WriteIndented = true }), result);
    }

    // The saved text with only what differs between before and after: a field that today's editor writes and the file does not
    // have stays away, and the order of the fields stays.
    private static JsonNode? Merge(JsonNode? saved, JsonNode? before, JsonNode? after)
    {
        if (saved is not null && JsonNode.DeepEquals(before, after)) return saved.DeepClone();
        if (saved is JsonObject fields && before is JsonObject old && after is JsonObject current)
        {
            var merged = new JsonObject();
            foreach (var (key, value) in fields)
                if (!old.ContainsKey(key) || current.ContainsKey(key)) merged[key] = old.ContainsKey(key) ? Merge(value, old[key], current[key]) : value?.DeepClone();
            foreach (var (key, value) in current)
                if (!fields.ContainsKey(key) && !(old.ContainsKey(key) && JsonNode.DeepEquals(old[key], value))) merged[key] = value?.DeepClone();
            return merged;
        }
        if (saved is JsonArray items && before is JsonArray was && after is JsonArray now && items.Count == was.Count)
        {
            var open = Enumerable.Range(0, was.Count).ToList();
            var merged = new JsonArray();
            foreach (var item in now)
            {
                var index = open.FindIndex(at => JsonNode.DeepEquals(was[at], item));
                if (index < 0 && item is JsonObject { } named && named["Id"] is { } id) index = open.FindIndex(at => was[at] is JsonObject other && JsonNode.DeepEquals(other["Id"], id));
                merged.Add(index < 0 ? item?.DeepClone() : Merge(items[open[index]], was[open[index]], item));
                if (index >= 0) open.RemoveAt(index);
            }
            return merged;
        }
        return after?.DeepClone();
    }

    public static GraphSnapshot Convert(GraphSnapshot root, Result result)
    {
        var cards = new List<GraphNodeSnapshot>();
        var names = PointSetTable.Names(root).ToList();
        string Card(Guid owner, string system, string shape, double[] size, bool standing)
        {
            var name = ShapeCards.FreeName($"{system} {(shape == "Disk" ? "circle" : shape.ToLowerInvariant())}", names);
            names.Add(name);
            var recipe = ShapeCards.WithStanding(ShapeCards.Recipe(shape) with { Size = [.. size.Select(side => (float)side)] }, standing);
            var id = Derived(owner, "shape");
            // The same ids each time: the history holds the current graph too, and both must be equal.
            recipe = recipe with { Modifiers = [.. recipe.Modifiers.Select(modifier => modifier with { Id = Derived(owner, "facing") })] };
            var card = ShapeCards.Create(shape, name, cards.Count * 260) with { Id = id, ChildGraph = ProceduralGeometryGraph.FromRecipe(recipe, id) };
            cards.Add(card);
            return name;
        }
        var converted = Graph(root, "Emitter", Card, result);
        if (cards.Count == 0) return converted;
        var existing = GraphLayers.Find(converted, GraphLayer.Attribute);
        converted = GraphLayers.Ensure(converted, GraphLayer.Attribute, out var layer);
        var below = layer.ChildGraph!.Nodes.Select(node => node.Y + 480).DefaultIfEmpty(0).Max();
        return converted with
        {
            Nodes = [.. converted.Nodes.Select(node => node.Id != layer.Id ? node : node with
            {
                Id = existing?.Id ?? Derived(cards[0].Id, "layer"),
                ChildGraph = layer.ChildGraph with { Nodes = [.. layer.ChildGraph.Nodes, .. cards.Select(card => card with { Y = below })] }
            })]
        };
    }

    private static GraphSnapshot Graph(GraphSnapshot graph, string system, Func<Guid, string, string, double[], bool, string> card, Result result)
    {
        var nodes = graph.Nodes.Select(node =>
        {
            var name = node.Kind.Value == "CpuParticle" || node.KindDomain == "GpuParticle" ? node.Name : system;
            if (node.ChildGraph is { } child) node = node with { ChildGraph = Graph(child, name, card, result) };
            return node.KindDomain == "GpuParticle" ? Gpu(node, name, card, result) : node;
        }).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in nodes.Where(node => node.Kind.Value is "CpuParticleEmitterSphere" or "CpuParticleEmitterBox" or "CpuParticleEmitterCircle").ToArray())
        {
            var at = nodes.IndexOf(node);
            var shape = node.Kind.Value["CpuParticleEmitter".Length..];
            var readers = edges.Where(edge => edge.SourceNodeId == node.Id).ToArray();
            var ends = Ends(node.Id, nodes, edges);
            if (readers.Length == 0 || ends.Count == 0)
            {
                nodes.RemoveAt(at);
                edges.RemoveAll(edge => edge.SourceNodeId == node.Id || edge.TargetNodeId == node.Id);
                result.Removed++;
                continue;
            }
            var center = Numbers(node, "center");
            var size = shape == "Box" ? Numbers(node, "extent") : [Numbers(node, "radius")[0]];
            var middle = edges.SingleOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "center");
            var wired = edges.SingleOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId is ("radius" or "extent"));
            edges.RemoveAll(edge => edge.TargetNodeId == node.Id || edge.SourceNodeId == node.Id);
            GraphNodeSnapshot Add(string kind, string name, params (string Id, string Type, object Value)[] values)
            {
                var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
                var made = new GraphNodeSnapshot(name == node.Name ? node.Id : Derived(node.Id, name), definition.Kind, name, node.X, node.Y + (name == node.Name ? 0 : 140), definition.PortType,
                    definition.PortCategory, Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
                nodes.Add(made);
                return made;
            }
            string? Port(string kind) => GraphNodeDefinition.Find(new GraphNodeKind(kind))!.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null;
            nodes.RemoveAt(at);
            if (ends.All(end => end == "velocity") && shape == "Sphere" && readers.All(edge => edge.SourcePortId != "normal"))
            {
                // Only a direction, or a direction with a length: the radius counts unless every reader normalizes it.
                var random = Add("RandomInSphere", node.Name);
                var (from, port) = (random.Id, Port("RandomInSphere"));
                var normalized = readers.All(edge => nodes.Single(other => other.Id == edge.TargetNodeId).Kind.Value == "NormalizeVector3");
                if (middle is not null || wired is not null) throw new InvalidDataException($"{node.Name}: a wired random direction.");
                if (!normalized && size[0] != 1)
                {
                    var scaled = Add("MultiplyVector3", "Speed", ("b", "vector3", new[] { size[0], size[0], size[0] }));
                    edges.Add(new(from, scaled.Id, "a", port));
                    (from, port) = (scaled.Id, Port("MultiplyVector3"));
                }
                if (center.Any(lane => lane != 0))
                {
                    var moved = Add("AddVector3", "Base velocity", ("b", "vector3", center));
                    edges.Add(new(from, moved.Id, "a", port));
                    (from, port) = (moved.Id, Port("AddVector3"));
                }
                edges.AddRange(readers.Select(edge => edge with { SourceNodeId = from, SourcePortId = port }));
                result.Random.Add($"{system}: {node.Name}");
                continue;
            }
            double[] sides = wired is not null ? [2, shape == "Circle" ? 1 : 2, 2] : shape == "Box" ? [.. size.Select(half => half * 2)]
                : shape == "Circle" ? [size[0] * 2, 1, size[0] * 2] : [size[0] * 2, size[0] * 2, size[0] * 2];
            var set = card(node.Id, system, shape == "Circle" ? "Disk" : shape, sides, shape == "Circle");
            var from2 = Add(EmitShapes.NodeKind, node.Name, ("pointSet", "string", set), ("pick", "string", shape == "Circle" ? "edge" : "inside"),
                ("offset", "vector3", wired is null ? center : [0, 0, 0]), ("followEmitter", "bool", false)).Id;
            (Guid Node, string? Port) place = (from2, "position");
            if (wired is not null)
            {
                // A radius from a wire: a shape of size 1, multiplied.
                if (shape == "Box" || middle is not null || center.Any(lane => lane != 0)) throw new InvalidDataException($"{node.Name}: a wired size with a middle.");
                var lanes = Add("ScalarToVector3", "Radius on each axis");
                var scaled = Add("MultiplyVector3", "Radius");
                edges.Add(new(wired.SourceNodeId, lanes.Id, "a", wired.SourcePortId));
                edges.Add(new(from2, scaled.Id, "a", "position"));
                edges.Add(new(lanes.Id, scaled.Id, "b", Port("ScalarToVector3")));
                place = (scaled.Id, Port("MultiplyVector3"));
            }
            else if (middle is not null) edges.Add(middle with { TargetNodeId = from2, TargetPortId = "offset" });
            edges.AddRange(readers.Select(edge => edge.SourcePortId == "normal" ? edge with { SourceNodeId = from2 } : edge with { SourceNodeId = place.Node, SourcePortId = place.Port }));
            result.Shapes.Add($"{set}{(wired is not null ? " (radius wired)" : "")}{(ends.Contains("velocity") ? " (and velocity)" : "")}");
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static GraphNodeSnapshot Gpu(GraphNodeSnapshot node, string system, Func<Guid, string, string, double[], bool, string> card, Result result)
    {
        var state = GpuParticleEditorService.ReadState(node);
        if (!state.Program.Flow.Any(step => step.SpawnShape is { PointSet: null or "", Kind: not GpuSpawnShapeKind.Point })) return node;
        var cards = new Dictionary<string, (string Shape, float[] Size)>(StringComparer.Ordinal);
        var made = GpuParticleEditorService.WithState(node, state with
        {
            Program = state.Program with
            {
                Flow = [.. state.Program.Flow.Select(step =>
                {
                    if (step.SpawnShape is not { PointSet: null or "", Kind: not GpuSpawnShapeKind.Point } shape) return step;
                    var (name, size) = shape.Kind switch
                    {
                        GpuSpawnShapeKind.Box => ("Box", shape.HalfExtents.Select(half => (double)half * 2).ToArray()),
                        GpuSpawnShapeKind.Sphere => ("Sphere", [shape.Radius * 2, shape.Radius * 2, shape.Radius * 2]),
                        _ => ("Disk", new double[] { shape.Radius * 2, 1, shape.Radius * 2 })
                    };
                    var set = card(node.Id, system, name, size, name == "Disk");
                    cards.Add(set, (name, [.. size.Select(side => (float)side)]));
                    return step with { SpawnShape = new() { PointSet = set, Picked = name == "Disk" ? "edge" : "inside" } };
                })]
            }
        });
        // The preview does not play GPU particles: the program after the lowering has to be the one of today.
        foreach (var (set, (shape, size)) in cards)
        {
            string Program(GpuProgram program) => JsonSerializer.Serialize(program with { Kernels = [.. program.Kernels] }, GpuParticleEditorService.Json);
            var lowered = GpuEmitterShapeLowering.LowerNamedShape(GpuParticleEditorService.ReadState(made).Program, shape, size, shape == "Disk");
            string Flat(GpuProgram program) => Program(GpuEmitterShapeLowering.LowerSpawnShape(program));
            result.Gpu.Add(set + (Flat(lowered) == Flat(AsFloats(state.Program)) ? " (same program)" : " (ANOTHER PROGRAM)"));
        }
        return made;
    }

    // The packet holds constants as floats, and so does a shape.
    private static GpuProgram AsFloats(GpuProgram program) => program with
    {
        Flow = [.. program.Flow.Select(step => step.SpawnShape is not { } shape ? step : step with
        {
            SpawnShape = shape with { Radius = (float)shape.Radius, HalfExtents = [.. shape.HalfExtents.Select(half => (double)(float)half)] }
        })]
    };

    // The ports of the stage output (or of any other last node) that a node's value reaches; "velocity" when it is only that.
    private static HashSet<string> Ends(Guid start, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var (ends, seen, open) = (new HashSet<string>(StringComparer.Ordinal), new HashSet<Guid> { start }, new Queue<Guid>([start]));
        while (open.TryDequeue(out var id))
            foreach (var edge in edges.Where(edge => edge.SourceNodeId == id))
            {
                var target = nodes.Single(node => node.Id == edge.TargetNodeId);
                if (CpuParticleSchema.Name(target.Kind) == "CpuParticleAttributesOutput" || edges.All(next => next.SourceNodeId != target.Id)) ends.Add(edge.TargetPortId ?? "");
                else if (seen.Add(target.Id)) open.Enqueue(target.Id);
            }
        return ends;
    }

    private static double[] Numbers(GraphNodeSnapshot node, string id)
    {
        var value = PointSetTable.EffectiveValue(node, id);
        return value.ValueKind == JsonValueKind.Array ? [.. value.EnumerateArray().Select(item => item.GetDouble())] : [value.GetDouble()];
    }

    private static Guid Derived(Guid id, string role) => new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.EmitterNodeConversion:{id:D}:{role}")).AsSpan(0, 16), true);
}
