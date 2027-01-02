using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// #317: what leaves the VM is recorded as a source node id, and the host reads that node's first output. Every value
/// output of every node of the Effect Graph is wired straight into each kind of place the host feeds, and again through
/// an ordinary node; the effect plays, and both must arrive as the same value. New nodes are covered by themselves.
/// </summary>
internal static partial class HostReadOutputTests
{
    private const string BindingMode = "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65";
    private const string PropertyType = "enum:1e309707-1fa0-4d38-aed9-42d000000001";

    private static readonly Dictionary<string, GraphNodeDefinition> Definitions = GraphNodeDefinition.All
        .Where(item => item.Namespace == "LiberaFx" || item.Kind == GpuParticleEditorService.Kind).GroupBy(item => item.TypeName).ToDictionary(group => group.Key, group => group.First());

    // Nodes whose parameters refuse the telling values below; filled while the sweep runs.
    private static readonly HashSet<string> KeepsDefaults = ["LoopClock"];

    // Nodes that cannot play alone in an Effect Graph: only particle stages read a Point Set, and a compiled Set of a
    // variable (#359) needs the number of the node that holds the value.
    private static readonly HashSet<string> StageOnly = ["CpuParticleWorldFieldValues", "PointSetCount", "PointSetCurveSample", "PointSetInfo",
        "PointSetRead", "PointSetReadAttribute", "VariableRuntimeSet"];

    public static void Run()
    {
        using var host = new Host();
        VerifyValueOutputs(host);
        VerifyMatrixOutputs(host);
        VerifyToMatrix3x4(host);
        VerifyRibbonAndDebugValues(host);
        VerifyUnchangedGraphs();
    }

    // One scope's nodes and wires; the same content plays at the root and as a Spawnable Group's body.
    private sealed class Scope
    {
        public readonly List<GraphNodeSnapshot> Nodes = [];
        public readonly List<GraphConnectionSnapshot> Edges = [];
        public GraphNodeSnapshot Add(string type, params (string Id, string Type, object Value)[] values) => Add(Node(type, values));
        public GraphNodeSnapshot Add(GraphNodeSnapshot node)
        {
            Nodes.Add(node);
            return node;
        }
        public void Wire(GraphNodeSnapshot from, GraphNodeSnapshot to, string? input, string? output = null) =>
            Edges.Add(new(from.Id, to.Id, input, output ?? GraphNodeDefinition.Find(from.Kind)?.OutputPorts?.FirstOrDefault()?.Id));
        public GraphSnapshot Graph => new(Nodes.ToArray(), Edges.ToArray()) { AutoDestroyWhenIdle = false };
    }

    private static GraphNodeSnapshot Node(string type, params (string Id, string Type, object Value)[] values) =>
        new(Guid.NewGuid(), Definitions[type].Kind, type, 0, 0, Definitions[type].PortType, Definitions[type].PortCategory,
            Parameters: values.Length == 0 ? null : values.Select(item =>
                new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value))).ToArray());

    private static double[] Lanes(int count) => Enumerable.Range(0, count).Select(lane => lane + 1.5).ToArray();

    // The node under test with telling values: every lane of its inputs differs, so a wrong output shows.
    private static GraphNodeSnapshot Source(Scope scope, GraphNodeDefinition definition)
    {
        var values = KeepsDefaults.Contains(definition.TypeName) ? [] : definition.Parameters
            .Where(item => item.Type is "vector2" or "vector3" or "vector4" ||
                item.Type == "float" && item.DefaultValue.ValueKind == JsonValueKind.Number && item.DefaultValue.GetDouble() == 0)
            .Select(item => (item.Id, item.Type, item.Type == "float" ? .75 : (object)Lanes(item.Type[^1] - '0'))).ToList();
        if (definition.TypeName is "InputProperty" or "OutputProperty") values.Add(("name", "string", definition.TypeName));
        var node = scope.Add(definition.TypeName, values.ToArray());
        foreach (var port in definition.InputPorts ?? [])
            if (port.PortType?.StartsWith("Matrix", StringComparison.Ordinal) == true)
                scope.Wire(Placement(scope), node, port.Id); // To Matrix 3x4 too: its Valid is then a constant
            else if (definition.Parameters.All(item => item.Id != port.Id) && Literal(port.PortType) is { } literal)
                scope.Wire(scope.Add(literal), node, port.Id);
        return node;
    }

    // A constant for an input without a default of its own (converters, Break Vector, Enum Select).
    private static GraphNodeSnapshot? Literal(string? type)
    {
        if (type is not null && GraphEnumDefinition.TryGetTypeId(type, out var enumType))
        {
            var kind = new GraphNodeKind(GraphEnumBranchSchema.ValueKind(enumType));
            var value = GraphNodeDefinition.Find(kind)!;
            return new(Guid.NewGuid(), value.Kind, value.Name, 0, 0, value.PortType, value.PortCategory);
        }
        return type switch
        {
            "Float" => Node("Float", ("value", "float", .75)),
            "Int32" => Node("Int32", ("value", "int", 3)),
            "FloatX2" or "FloatX3" or "FloatX4" => Node(type, ("value", "vector" + type[^1], Lanes(type[^1] - '0'))),
            "Color" => Node("Color", ("value", "color", new[] { .1, .2, .3, .4 })),
            _ => null
        };
    }

    private static GraphNodeSnapshot Placement(Scope scope) => scope.Add("Transform", ("position", "vector3", new[] { 1d, 2, 3 }),
        ("rotation", "vector3", new[] { 10d, 20, 30 }), ("scale", "vector3", new[] { 2d, 3, 4 }));

    // The same value through an ordinary node, which the host could always read (a Bool and a Color as numbers).
    private static (GraphNodeSnapshot Node, string Type) Through(Scope scope, GraphNodeSnapshot source, string? port, string type)
    {
        if (type is "Bool" or "Color")
        {
            var numbers = scope.Add(type == "Bool" ? "BoolToFloat" : "ColorToVector4");
            scope.Wire(source, numbers, GraphNodeDefinition.Find(numbers.Kind)!.InputPorts![0].Id, port);
            return (numbers, type == "Bool" ? "Float" : "FloatX4");
        }
        var node = type == "Float" ? scope.Add("Add", ("b", "float", 0d))
            : scope.Add("AddVector" + type[^1], ("b", "vector" + type[^1], new double[type[^1] - '0']));
        scope.Wire(source, node, "a", port);
        return (node, type);
    }

    private static string InputName(string prefix, string type) =>
        prefix + (type.StartsWith("FloatX", StringComparison.Ordinal) ? "Vector" + type[^1] : type);

    // A CPU Particle whose Spawn writes |direct - through| to the colour's red and whose Update writes it to size X.
    private static GraphNodeSnapshot Comparer(string directType, string throughType, List<(Guid Input, bool Direct)> pins)
    {
        var system = Node("CpuParticle", ("rate", "float", 0d), ("burst", "int", 1));
        var child = CpuParticleSchema.CreateChild(system.Kind);
        GraphNodeSnapshot Stage(GraphNodeSnapshot stage)
        {
            var name = CpuParticleSchema.Name(stage.Kind);
            if (name is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var scope = new Scope();
            scope.Nodes.AddRange(stage.ChildGraph!.Nodes);
            scope.Edges.AddRange(stage.ChildGraph.Connections);
            var last = scope.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var direct = scope.Add(InputName("CpuParticleInput", directType));
            var through = scope.Add(InputName("CpuParticleInput", throughType));
            pins.Add((direct.Id, true));
            pins.Add((through.Id, false));
            if (directType == "Bool") direct = Through(scope, direct, null, "Bool").Node;
            var vector = throughType == "Float" ? "" : "Vector" + throughType[^1];
            var difference = scope.Add("Subtract" + vector);
            scope.Wire(direct, difference, "a");
            scope.Wire(through, difference, "b");
            var size = scope.Add(vector == "" ? "Abs" : "Length" + vector);
            scope.Wire(difference, size, "a");
            GraphNodeSnapshot write;
            if (name == "CpuParticleUpdate")
            {
                var pair = scope.Add("ComposeVector2", ("y", "float", 1d));
                scope.Wire(size, pair, "x");
                write = scope.Add("CpuParticleSetSize");
                scope.Wire(pair, write, "value");
            }
            else
            {
                var lanes = scope.Add("ComposeVector4", ("a", "float", 1d));
                scope.Wire(size, lanes, "r");
                var color = scope.Add("Vector4ToColor");
                scope.Wire(lanes, color, "a");
                write = scope.Add("CpuParticleSetColor");
                scope.Wire(color, write, "value");
            }
            scope.Wire(last, write, "signal", "then");
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = scope.Nodes.ToArray(), Connections = scope.Edges.ToArray() } };
        }
        return system with { ChildGraph = child with { Nodes = child.Nodes.Select(Stage).ToArray() } };
    }

    private sealed record Built(Guid Source, Guid Through, Guid? System);

    // The source, the pass-through, and the Particle Inputs and material parameters that take this type.
    private static Built Build(Scope scope, GraphNodeDefinition definition, string? port, string type)
    {
        var source = Source(scope, definition);
        var (through, throughType) = Through(scope, source, port, type);
        if (type is "FloatX2" or "Color") return new(source.Id, through.Id, null); // no Particle Input of this type
        var pins = new List<(Guid Input, bool Direct)>();
        var system = scope.Add(Comparer(type, throughType, pins));
        foreach (var (input, direct) in pins)
            scope.Wire(direct ? source : through, system, CpuParticleSchema.PortId(input), direct ? port : null);
        if (type is "Float" or "FloatX4")
        {
            var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "builtin:unlit-color", "Unlit color",
                [new EngineMaterialParameter("Value", type == "Float" ? "scalar" : "vector",
                    type == "Float" ? JsonSerializer.SerializeToElement(0d) : JsonSerializer.SerializeToElement(new double[4]))])]);
            var material = scope.Add("EngineMaterial", ("materialSchema", "string", schema));
            scope.Wire(source, material, RenderNodeSchema.Describe(schema).Single().Id, port);
            scope.Wire(material, system, CpuParticleSchema.PortId(system.ChildGraph!.Nodes.Single(node =>
                CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial").Id), "value");
            var (gpu, pin) = GpuRenderGraph.RendererPin(Node("GpuParticle"));
            scope.Wire(material, scope.Add(gpu), pin, "value");
        }
        return new(source.Id, through.Id, system.Id);
    }

    private static void VerifyValueOutputs(Host host)
    {
        int cases = 0, replaced = 0;
        var refused = new SortedSet<string>(StringComparer.Ordinal);
        var enumSelects = new HashSet<string>(StringComparer.Ordinal);
        foreach (var definition in Definitions.Values.OrderBy(item => item.TypeName, StringComparer.Ordinal))
        {
            if (!NodeAvailability.IsUsable(definition, NodePlace.Effect) || definition.TypeName.StartsWith("Group", StringComparison.Ordinal)) continue;
            // Enum Select is one node per Enum and value type: one Enum stands for all.
            if (GraphEnumBranchSchema.TryGetSelector(definition.Kind, out _, out var selected, out _) && !enumSelects.Add(selected.ToString()!)) continue;
            var ports = definition.OutputPorts is { Count: > 0 } named ? named.Select(item => ((string?)item.Id, item.PortType)).ToArray()
                : [(null, definition.PortType)];
            foreach (var (port, type) in ports)
            {
                if (type is not ("Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" or "Bool")) continue;
                var name = $"{definition.TypeName}.{port ?? "value"} ({type})";
                // Not a value the Effect Graph can use by itself: the ordinary node refuses it too.
                if (!PlaysAlone(host, definition, port, type) && (!KeepsDefaults.Add(definition.TypeName) || !PlaysAlone(host, definition, port, type)))
                {
                    Require(ports.Length == 1 || StageOnly.Contains(definition.TypeName),
                        $"{name} cannot play alone. Give it what it needs in Source(), or name it in StageOnly when only particle stages run it.");
                    refused.Add(definition.TypeName);
                    continue;
                }
                var root = new Scope();
                var top = Build(root, definition, port, type);
                var body = new Scope();
                var inside = NodeAvailability.IsUsable(definition, NodePlace.Spawnable) ? Build(body, definition, port, type) : null;
                var captured = body.Add(InputName("SpawnInput", type));
                var live = body.Add(InputName("SpawnInput", type), ("bindingMode", BindingMode, 1));
                // A scope has at most one; the effect's root may have one too (#369).
                if (definition.TypeName != "LifeTime") body.Add("LifeTime", ("seconds", "float", 5d));
                var group = root.Add(Node("SpawnableGroup") with { ChildGraph = body.Graph });
                root.Wire(root.Add("OnStart"), group, "spawn", "then");
                foreach (var input in new[] { captured, live }) root.Edges.Add(new(top.Source, group.Id, SpawnableGroupSchema.PortId(input.Id), port));
                var property = root.Add("OutputProperty", ("name", "string", "Read"), ("valueType", PropertyType,
                    type switch { "Float" => 0, "FloatX2" => 1, "FloatX3" => 2, "FloatX4" => 3, "Color" => 4, _ => 6 }));
                root.Edges.Add(new(top.Source, property.Id, "value", port));

                SpawnableGroupPackage package;
                try
                {
                    package = SpawnableGroupPackage.Compile(root.Graph);
                }
                catch (Exception error)
                {
                    throw new InvalidOperationException($"{name} wired straight to the host does not compile: {error.Message}", error);
                }
                host.Play(package, name, play =>
                {
                    var expected = play.Root(top.Through);
                    Same(expected, play.Root(property.Id), name, "an Output Property");
                    CheckScope(play, name, "the Effect Graph", play.Root, top, expected, null, package.RootRenderConfiguration, package.RootGpuPrograms);
                    var instance = play.Instance(group.Id);
                    double[] Child(Guid id) => play.Child(group.Id, instance, id);
                    Same(expected, Child(live.Id), name, "a live Spawnable input");
                    // The Spawnable began on the first frame: what it captured is the value of that frame.
                    Same(play.First(top.Through), Child(captured.Id), name, "a captured Spawnable input");
                    if (inside is not null)
                        CheckScope(play, name, "a Spawnable", Child, inside, Child(inside.Through), (group.Id, instance),
                            package.Templates.Single().RenderConfiguration, package.Templates.Single().GpuPrograms);
                }, top.Through);
                ++cases;
                if (TwoPointTransformLowering.IsNode(definition.Kind)) ++replaced;
            }
        }
        Require(cases > 150 && replaced >= 4, $"The sweep covers the node set ({cases} outputs, {replaced} of replaced nodes).");
        Console.WriteLine($"  {cases} value outputs reach the host as through an ordinary node ({refused.Count} nodes give the Effect Graph no value by themselves).");
    }

    private static bool PlaysAlone(Host host, GraphNodeDefinition definition, string? port, string type)
    {
        var scope = new Scope();
        var through = Through(scope, Source(scope, definition), port, type).Node.Id;
        try
        {
            host.Play(SpawnableGroupPackage.Compile(scope.Graph), definition.TypeName, _ => { }, through);
            return true;
        }
        catch (Exception error) when (error is InvalidDataException or NotSupportedException or InvalidOperationException)
        {
            return false;
        }
    }

    private static void CheckScope(Host.Playing play, string name, string place, Func<Guid, double[]> read, Built built, double[] expected,
        (Guid Group, ulong Instance)? scope, byte[] render, byte[] gpuPrograms)
    {
        if (built.System is not { } system) return;
        var particle = play.Particle(system, scope);
        Require(particle.Color[0] == 0, $"{name} in {place}: a Particle Input of Spawn is off by {particle.Color[0]:R}.");
        Require(particle.Size[0] == 0, $"{name} in {place}: a Particle Input of Update is off by {particle.Size[0]:R}.");
        if (!name.EndsWith("(Float)", StringComparison.Ordinal) && !name.EndsWith("(FloatX4)", StringComparison.Ordinal)) return;
        foreach (var (renderer, json) in new[] { ("CPU", render), ("GPU", gpuPrograms) })
        {
            var bindings = Bindings(json);
            Require(bindings.Count > 0, $"{name} in {place}: the {renderer} renderer's material parameter has no source.");
            foreach (var (id, component) in bindings)
                Same(expected, read(id).Skip(component).Take(expected.Length).ToArray(), name, $"a {renderer} material parameter in {place}");
        }
    }

    // Every value binding of a render configuration or GPU program payload: its source node and first component.
    private static List<(Guid Source, int Component)> Bindings(byte[] json)
    {
        var found = new List<(Guid, int)>();
        Visit(json.Length == 0 ? null : JsonNode.Parse(json), value =>
        {
            if (value["sourceNodeId"] is JsonValue id && value["sourceComponent"] is JsonValue component && value["defaults"] is not null)
                found.Add((Guid.Parse((string)id!), (int)component));
        });
        return found;
    }

    private static List<Guid[]> RowLists(byte[] json)
    {
        var found = new List<Guid[]>();
        Visit(JsonNode.Parse(json), value => found.AddRange(value
            .Where(item => item.Key.EndsWith("owNodeIds", StringComparison.Ordinal) && item.Value is JsonArray { Count: 4 })
            .Select(item => item.Value!.AsArray().Select(row => Guid.Parse((string)row!)).ToArray())));
        return found;
    }

    private static void Visit(JsonNode? node, Action<JsonObject> found)
    {
        if (node is JsonArray array)
            foreach (var item in array) Visit(item, found);
        if (node is not JsonObject value) return;
        found(value);
        foreach (var (_, item) in value) Visit(item, found);
    }

    private static void Same(double[] expected, double[] actual, string name, string place) =>
        Require(expected.SequenceEqual(actual), $"{name} wired straight into {place} gives ({string.Join(", ", actual)}), " +
            $"and ({string.Join(", ", expected)}) through another node.");

    // Matrix outputs: the Emitter and Draw Matrix of a GPU and a CPU Particle.
    private static void VerifyMatrixOutputs(Host host)
    {
        var cases = 0;
        foreach (var definition in Definitions.Values.OrderBy(item => item.TypeName, StringComparer.Ordinal))
        {
            if (!NodeAvailability.IsUsable(definition, NodePlace.Effect) || definition.TypeName.StartsWith("Group", StringComparison.Ordinal) ||
                StageOnly.Contains(definition.TypeName)) continue;
            foreach (var port in (definition.OutputPorts ?? []).Where(item => item.PortType is "Matrix" or "Matrix3x4"))
            {
                var name = $"{definition.TypeName}.{port.Id} (matrix)";
                var scope = new Scope();
                var source = Source(scope, definition);
                var split = scope.Add("MatrixBreak");
                scope.Wire(source, split, "matrix", port.Id);
                var rows = Enumerable.Range(0, 4).Select(row => Through(scope, split, "row" + row, "FloatX4").Node.Id).ToArray();
                var system = Node("CpuParticle", ("rate", "float", 0d), ("burst", "int", 1));
                system = scope.Add(system with { ChildGraph = CpuParticleSchema.CreateChild(system.Kind) });
                foreach (var target in new[] { scope.Add("GpuParticle"), system })
                foreach (var pin in new[] { "emitterMatrix", "drawMatrix" }) scope.Wire(source, target, pin, port.Id);
                SpawnableGroupPackage package;
                try
                {
                    package = SpawnableGroupPackage.Compile(scope.Graph);
                }
                catch (Exception error)
                {
                    throw new InvalidOperationException($"{name} does not compile: {error.Message}", error);
                }
                host.Play(package, name, play =>
                {
                    var expected = rows.Select(play.Root).ToArray();
                    var lists = RowLists(package.RootRenderConfiguration);
                    Require(lists.Count >= 3, $"{name}: the GPU Emitter Matrix and both Draw Matrices have rows ({lists.Count}).");
                    foreach (var list in lists)
                        for (var row = 0; row < 4; ++row) Same(expected[row], play.Root(list[row]), name, "a matrix row");
                    Require(play.Particle(system.Id, null).Size.Length == 2, "The particle lives.");
                }, rows[0]);
                ++cases;
            }
        }
        Require(cases >= 8, $"The matrix sweep covers the node set ({cases}).");
        Console.WriteLine($"  {cases} matrix outputs reach the particles' Emitter and Draw Matrices");
    }

    // Whatever matrix is wired to it. From a 3x4 or a 3x3 it cannot fail, so its Valid is a constant and no output of the operation:
    // Core refused such a package.
    private static void VerifyToMatrix3x4(Host host)
    {
        foreach (var from in new[] { "MatrixCompose", "Transform", "ToMatrix3x3", "ToMatrix4x4" })
        {
            var scope = new Scope();
            var placed = scope.Add("MatrixCompose");
            var matrix = from == "Transform" ? Placement(scope) : placed;
            if (from.StartsWith("To", StringComparison.Ordinal))
            {
                matrix = scope.Add(from);
                scope.Wire(Placement(scope), matrix, "matrix");
            }
            var converted = scope.Add("ToMatrix3x4");
            scope.Wire(matrix, converted, "matrix");
            var valid = Through(scope, converted, "valid", "Float").Node.Id;
            var split = scope.Add("MatrixBreak");
            scope.Wire(converted, split, "matrix");
            var row = Through(scope, split, "row0", "FloatX4").Node.Id;
            host.Play(SpawnableGroupPackage.Compile(scope.Graph), $"To Matrix 3x4 from {from}", play =>
            {
                Same([1], play.Root(valid), from, "Valid of To Matrix 3x4");
                var x = play.Root(row)[3]; // the position, which a 3x3 has not
                Require(from switch { "MatrixCompose" => true, "ToMatrix3x3" => x == 0, _ => x == 1 }, $"To Matrix 3x4 from {from}: the position is {x}.");
            }, valid);
        }
    }

    // The other render bindings: a Ribbon renderer's Width and a Debug Text's Visible.
    private static void VerifyRibbonAndDebugValues(Host host)
    {
        foreach (var (type, port) in new[] { ("BreakVector3", "z"), ("MatrixInverse", "valid"), ("TwoPointTransform", "length"), ("DecomposeTransform", "valid") })
        {
            var scope = new Scope();
            var source = Source(scope, Definitions[type]);
            var through = Through(scope, source, port, "Float").Node.Id;
            scope.Wire(source, scope.Add("DebugText", ("enabled", "bool", true), ("text", "string", "x")), "visible", port);
            var ribbon = TopologyDrawMatrixTests.Merged(ownMatrix: false);
            var card = ribbon.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
            var graph = RibbonTestGraphs.Direct(ribbon with { Nodes = [.. scope.Nodes, .. ribbon.Nodes],
                Connections = [.. scope.Edges, .. ribbon.Connections, new(source.Id, card.Id, "width", port)] });
            var package = SpawnableGroupPackage.Compile(graph, options: new VfxCompileOptions { IncludePreviewDebugDraw = true });
            host.Play(package, type, play =>
            {
                var expected = play.Root(through);
                // The Debug Text's and each of the two producers' Ribbons' (the Debug Text's matrix has no source).
                var bindings = Bindings(package.RootRenderConfiguration);
                Require(bindings.Count == 3, $"{type}.{port}: the Ribbons' Width and the Debug Text's Visible have a source ({bindings.Count}).");
                foreach (var (id, component) in bindings)
                    Same(expected, play.Root(id).Skip(component).Take(1).ToArray(), $"{type}.{port}", "a Ribbon or Debug value");
            }, through);
        }
    }

    // A wire the host could always read keeps its program: nothing is added.
    private static void VerifyUnchangedGraphs()
    {
        var scope = new Scope();
        var value = scope.Add("AddVector3");
        var pins = new List<(Guid Input, bool Direct)>();
        var system = scope.Add(Comparer("FloatX3", "FloatX3", pins));
        foreach (var (input, _) in pins) scope.Wire(value, system, CpuParticleSchema.PortId(input));
        var graph = scope.Graph;
        Require(ReferenceEquals(HostReadOutputLowering.Lower(graph), graph), "A first output keeps its wire.");
        var split = scope.Add("MatrixAxes");
        scope.Wire(Placement(scope), split, "matrix");
        scope.Edges.RemoveAll(edge => edge.TargetNodeId == system.Id);
        foreach (var (input, _) in pins) scope.Wire(split, system, CpuParticleSchema.PortId(input), "translation");
        var once = HostReadOutputLowering.Lower(scope.Graph);
        Require(once.Nodes.Count == scope.Nodes.Count + 1, "Wires from one output share one value node.");
        Require(ReferenceEquals(HostReadOutputLowering.Lower(once), once), "A second pass changes nothing.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
