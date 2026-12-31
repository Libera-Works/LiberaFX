using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Emit from Shape (#192, docs/design/shape-attribute.md), before the Point Sets are collected: the node of a CPU particle's
/// Spawn becomes a Point Set Sample and its reads, or, for the inside of a bare Sphere or Box and the edge of a bare Circle,
/// the emitter shape operations with the same random draw. The Spawn step of a GPU particle becomes the same. A shape card
/// that only formulas read is no Point Set any more, so the package has no points of it. The inside of any other solid is a
/// place on its skin, moved towards its middle; those places come from a second Point Set of the same shape, which weighs its
/// triangles by volume and is there only for such a reader. Each reader is decided alone.
/// </summary>
internal static class EmitShapeLowering
{
    public static GraphSnapshot Lower(GraphSnapshot root) => Lower(root, null);

    /// <summary><paramref name="only"/>: the containers whose cards are lowered now (null = all of the document); the others keep theirs.</summary>
    internal static GraphSnapshot Lower(GraphSnapshot root, Func<GraphNodeSnapshot, bool>? only)
    {
        RefuseOwnShapes(root);
        if (!Uses(root)) return root;
        var sources = new Dictionary<string, EmitSource>(StringComparer.Ordinal);
        var replaced = new HashSet<string>(StringComparer.Ordinal);
        var filled = new SortedSet<string>(StringComparer.Ordinal);
        EmitSource Source(string owner, string name, EmitPick pick)
        {
            name = name.Trim();
            if (name.Length == 0) throw new InvalidDataException($"'{owner}' needs a shape: choose one from the Attribute Graph.");
            if (!sources.TryGetValue(name, out var source))
                sources.Add(name, source = EmitShapes.Find(root, name) ?? throw new InvalidDataException(
                    $"'{owner}' emits from '{name}', which is not in the Attribute Graph. Add a shape named '{name}'."));
            if (EmitShapes.ExportRefusal(source, pick) is { } reason) throw new InvalidDataException($"{owner}: {EmitShapes.Text(reason, name)}");
            if (source.Formula(pick)) replaced.Add(name);
            else if (pick == EmitPick.Inside)
            {
                replaced.Add(name);
                filled.Add(name);
            }
            return source;
        }
        var lowered = Graph(root, Source, only, only is null);
        if (filled.Count != 0) lowered = Fill(lowered, filled);
        return replaced.Count == 0 ? lowered : DropUnread(lowered, replaced);
    }

    // The converter still has the shape setting of a Spawn step, for the formulas. A document names a shape instead.
    private static void RefuseOwnShapes(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.KindDomain == "GpuParticle" && GpuParticleEditorService.ReadState(node).Program.Flow
                    .FirstOrDefault(step => step.SpawnShape is { PointSet: null or "", Kind: not GpuSpawnShapeKind.Point })?.SpawnShape is { } shape)
                throw new InvalidDataException($"The Spawn step of '{node.Name}' has a {shape.Kind} of its own, from an earlier version. Choose a shape of the Attribute Graph there.");
            if (node.ChildGraph is { } child) RefuseOwnShapes(child);
        }
    }

    private const string FilledParameter = "filled";

    /// <summary>Whether a Point Set Output is one that <see cref="Fill"/> made.</summary>
    public static bool IsFilled(GraphNodeSnapshot output) => output.Parameters?.Any(value => value.Id == FilledParameter) == true;

    private static string FilledName(string name) => name + " (inside)";

    // A second output behind the source of each shape whose inside is read, with the weights by volume. It has no tags.
    private static GraphSnapshot Fill(GraphSnapshot root, IEnumerable<string> names)
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
        var graph = layer.ChildGraph!;
        var expanded = ShapeCards.Expand(graph);
        var definition = GraphNodeDefinition.Find(new(PointSetTable.OutputKind))!;
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        foreach (var name in names)
        {
            // The cards on the GPU are lowered before the others: both may read the inside of one shape.
            if (nodes.Any(node => IsFilled(node) && PointSetTable.OutputName(node) == FilledName(name))) continue;
            if (PointSetTable.Names(root).Contains(FilledName(name), StringComparer.Ordinal))
                throw new InvalidDataException($"The Point Set name '{FilledName(name)}' is taken by the inside of '{name}'. Give that Point Set another name.");
            var output = expanded.Nodes.First(node => node.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(node) == name);
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.FilledShape.v1:{output.Id:D}")).AsSpan(0, 16), true);
            nodes.Add(new GraphNodeSnapshot(id, definition.Kind, definition.Name, output.X, output.Y, definition.PortType, definition.PortCategory,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement(FilledName(name))), new(FilledParameter, "bool", JsonSerializer.SerializeToElement(true))]));
            edges.Add(expanded.Connections.First(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "model") with { TargetNodeId = id });
        }
        var kept = graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = kept } : node)] };
    }

    private static bool Uses(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind.Value == EmitShapes.NodeKind ||
        node.KindDomain == "GpuParticle" && GpuParticleEditorService.ReadState(node).Program.Flow.Any(step => step.SpawnShape?.PointSet is { Length: > 0 }) ||
        node.ChildGraph is { } child && Uses(child));

    private static GraphSnapshot Graph(GraphSnapshot graph, Func<string, string, EmitPick, EmitSource> find, Func<GraphNodeSnapshot, bool>? only, bool inside)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        for (var index = 0; index < nodes.Count; index++)
        {
            var node = nodes[index];
            if (inside && node.KindDomain == "GpuParticle") nodes[index] = node = Gpu(node, find);
            if (node.ChildGraph is { } child) nodes[index] = node with { ChildGraph = Graph(child, find, only, inside || only!(node)) };
        }
        if (!inside) return graph with { Nodes = nodes.ToArray() };
        foreach (var node in nodes.Where(node => node.Kind.Value == EmitShapes.NodeKind).ToArray())
        {
            nodes.Remove(node);
            new Builder(node, nodes, edges).Lower(find);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static GraphNodeSnapshot Gpu(GraphNodeSnapshot node, Func<string, string, EmitPick, EmitSource> find)
    {
        var state = GpuParticleEditorService.ReadState(node);
        if (state.Program.Flow.FirstOrDefault(step => step.SpawnShape?.PointSet is { Length: > 0 })?.SpawnShape is not { } shape) return node;
        var pick = EmitShapes.Pick(shape.Pick);
        var source = find(node.Name, shape.PointSet!, pick);
        var bare = source.Formula(pick) ? source.Bare : null;
        var program = bare is null && pick == EmitPick.Inside
            ? GpuEmitterShapeLowering.LowerNamedShape(state.Program, filled: FilledName(source.Name), middle: Middle(source))
            : GpuEmitterShapeLowering.LowerNamedShape(state.Program, bare?.Shape, bare?.Size, bare?.Standing == true);
        return GpuParticleEditorService.WithState(node, state with { Program = program });
    }

    private static float[] Middle(EmitSource source) =>
        source.Middle ?? throw new InvalidDataException(EmitShapes.Text("Unknown", source.Name));

    // Shapes that something else stands for now, and whose name nothing else says: a card loses its name, so that it is no
    // Point Set, and an output goes.
    // Any string of the document that is the name counts as a reader; one too many only keeps the points.
    private static GraphSnapshot DropUnread(GraphSnapshot root, HashSet<string> replaced)
    {
        if (GraphLayers.Find(root, GraphLayer.Attribute) is not { ChildGraph: { } graph } layer) return root;
        var said = new HashSet<string>(StringComparer.Ordinal);
        void Value(JsonElement value)
        {
            if (value.ValueKind == JsonValueKind.String) said.Add(value.GetString()!.Trim());
            else if (value.ValueKind == JsonValueKind.Array) foreach (var item in value.EnumerateArray()) Value(item);
            else if (value.ValueKind == JsonValueKind.Object) foreach (var item in value.EnumerateObject()) Value(item.Value);
        }
        void Nodes(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                foreach (var parameter in node.Parameters ?? [])
                    if (parameter.Id != ShapeCards.NameParameter && !(parameter.Id == "name" && node.Kind.Value == PointSetTable.OutputKind)) Value(parameter.Value);
                if (node.ChildGraph is { } child) Nodes(child);
            }
        }
        Nodes(root);
        bool Unread(GraphNodeSnapshot node, string name) => name.Length > 0 && replaced.Contains(name) && !said.Contains(name) && GraphLayers.ReadTags(node).Count == 0;
        var gone = graph.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind && Unread(node, PointSetTable.OutputName(node))).Select(node => node.Id).ToHashSet();
        var kept = graph with
        {
            Connections = [.. graph.Connections.Where(edge => !gone.Contains(edge.TargetNodeId))],
            Nodes = [.. graph.Nodes.Where(node => !gone.Contains(node.Id)).Select(node => Unread(node, ShapeCards.Name(node))
                    ? node with { Parameters = [.. node.Parameters!.Where(value => value.Id != ShapeCards.NameParameter)] } : node)]
        };
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = kept } : node)] };
    }

    private readonly record struct Value(Guid Node, string? Port);

    private sealed class Builder(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        private JsonElement Parameter(string id) => PointSetTable.EffectiveValue(node, id);

        private Guid Add(string kind, string role, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.EmitFromShape.v1:{node.Id:D}:{role}")).AsSpan(0, 16), true);
            nodes.Add(new GraphNodeSnapshot(id, definition.Kind, $"{node.Name}: {role}", node.X, node.Y, definition.PortType, definition.PortCategory,
                Parameters: values.Select(v => new NodeParameterSnapshot(v.Id, v.Type, JsonSerializer.SerializeToElement(v.Value))).ToArray()));
            return id;
        }

        private Value Op(string kind, string role, (string Id, string Type, object Value)[] values, params (string Port, Value Source)[] inputs)
        {
            var id = Add(kind, role, values);
            foreach (var (port, source) in inputs) edges.Add(new(source.Node, id, port, source.Port));
            return new(id, GraphNodeDefinition.Find(new GraphNodeKind(kind))!.OutputPorts is { Count: 1 } ports ? ports[0].Id : null);
        }

        private bool Used(string port) => edges.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == port);

        private void Output(string port, Value value)
        {
            for (var index = 0; index < edges.Count; index++)
                if (edges[index].SourceNodeId == node.Id && edges[index].SourcePortId == port)
                    edges[index] = edges[index] with { SourceNodeId = value.Node, SourcePortId = value.Port };
        }

        public void Lower(Func<string, string, EmitPick, EmitSource> find)
        {
            var pick = EmitShapes.Pick(Parameter("pick").GetString() ?? "");
            var source = find(node.Name, Parameter("pointSet").GetString() ?? "", pick);
            var offset = Parameter("offset").EnumerateArray().Select(item => item.GetDouble()).ToArray();
            Value? wired = null;
            if (edges.SingleOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "offset") is { } incoming)
            {
                edges.Remove(incoming);
                wired = new(incoming.SourceNodeId, incoming.SourcePortId);
            }
            Value position;
            Func<Value> normal;
            if (source.Formula(pick))
            {
                if (Used("location")) throw new InvalidDataException($"{node.Name}: {EmitShapes.Text("Location", source.Name)}");
                (position, normal) = Formula(source.Bare!, offset, wired);
            }
            else
            {
                var inside = pick == EmitPick.Inside;
                if (inside && Used("location")) throw new InvalidDataException($"{node.Name}: {EmitShapes.Text("Location", source.Name)}");
                // Lines are picked by their length, which is the surface pick of a set that has segments.
                var sample = Add("PointSetSample", "sample", ("pointSet", "string", inside ? FilledName(source.Name) : source.Name), ("domain", "string", pick == EmitPick.Points ? "vertex" : "surface"));
                var read = Add("PointSetRead", "read");
                edges.Add(new(sample, read, "location", "location"));
                Output("location", new(sample, "location"));
                position = Moved(inside ? Within(new(read, "Position"), Middle(source)) : new(read, "Position"), offset, wired);
                // The normal of a place inside is its direction from the middle, as the formulas give it: a solid with a small
                // Taper sends its particles where the bare one does.
                normal = () => inside ? Op("NormalizeVector3", "outward", [], ("a", Op("SubtractVector3", "from middle", [("b", "vector3", Middle(source))], ("a", new Value(read, "Position"))))) : new(read, "Normal");
            }
            if (Parameter("followEmitter").ValueKind == JsonValueKind.True)
            {
                var emitter = Add("CpuParticleEmitterInput", "emitter");
                if (Used("normal"))
                {
                    var turned = Op("TransformDirection", "turned", [], ("matrix", new(emitter, "matrix")), ("direction", normal())) with { Port = "value" };
                    Output("normal", Op("NormalizeVector3", "normal", [], ("a", turned)));
                }
                position = Op("TransformPoint", "placed", [], ("matrix", new(emitter, "matrix")), ("point", position)) with { Port = "value" };
            }
            else if (Used("normal")) Output("normal", normal());
            Output("position", position);
        }

        private Value Moved(Value position, double[] offset, Value? wired) => wired is { } value ? Op("AddVector3", "offset", [], ("a", position), ("b", value))
            : offset.All(lane => lane == 0) ? position : Op("AddVector3", "offset", [("b", "vector3", offset)], ("a", position));

        // A place on the skin moved towards the middle. The part of the way is a cube root, so that the outer layers, which are
        // larger, get more; it is drawn from the emitter shapes' random numbers, which the sample does not use.
        private Value Within(Value skin, float[] middle)
        {
            var draw = new Value(Add("CpuParticleEmitterRuntimeBox", "depth", ("center", "vector3", new[] { .5f, 0, 0 }), ("extent", "vector3", new[] { .5f, 0, 0 })), "value");
            var way = Op("Pow", "way", [("b", "float", 1.0 / 3)], ("a", Op("BreakVector3", "depth lane", [], ("a", draw)) with { Port = "x" })) with { Port = "value" };
            var ways = Op("ComposeVector3", "ways", [], ("x", way), ("y", way), ("z", way));
            var arm = Op("SubtractVector3", "arm", [("b", "vector3", middle)], ("a", skin));
            return Op("AddVector3", "within", [("b", "vector3", middle)], ("a", Op("MultiplyVector3", "part", [], ("a", arm), ("b", ways))));
        }

        private (Value Position, Func<Value> Normal) Formula(BareShape bare, double[] offset, Value? wired)
        {
            // Round and as the emitter shapes always stood: one operation, whose middle is the offset.
            var (size, radius) = (bare.Size, bare.Size[0] / 2);
            var plain = bare.Shape == "Box" || bare.Shape == "Sphere" && size[0] == size[1] && size[1] == size[2] ||
                bare.Shape == "Disk" && bare.Standing && size[0] == size[2];
            var middle = plain ? offset : [0, 0, 0];
            var shape = bare.Shape switch
            {
                "Box" => Add("CpuParticleEmitterRuntimeBox", "box", ("center", "vector3", middle), ("extent", "vector3", size.Select(side => side / 2).ToArray())),
                "Sphere" => Add("CpuParticleEmitterRuntimeSphere", "sphere", ("center", "vector3", middle), ("radius", "float", plain ? radius : 1f)),
                _ => Add("CpuParticleEmitterRuntimeCircle", "circle", ("center", "vector3", middle), ("radius", "float", plain ? radius : 1f))
            };
            var place = new Value(shape, "value");
            if (plain)
            {
                if (wired is { } value) edges.Add(new(value.Node, shape, "center", value.Port));
                return (place, () => new(shape, "normal"));
            }
            if (bare.Shape == "Disk" && !bare.Standing)
            {
                var lanes = Op("BreakVector3", "lanes", [], ("a", place));
                place = Op("ComposeVector3", "ground", [], ("x", lanes with { Port = "x" }), ("z", lanes with { Port = "y" }));
            }
            // The flat side of a circle has no thickness, whatever its size says.
            float[] half = bare.Shape == "Disk" && bare.Standing ? [size[0] / 2, size[2] / 2, 1] : [size[0] / 2, size[1] / 2, size[2] / 2];
            var scaled = Op("MultiplyVector3", "size", [("b", "vector3", half)], ("a", place));
            return (Moved(scaled, offset, wired), () => Op("NormalizeVector3", "outward", [], ("a", scaled)));
        }
    }
}
