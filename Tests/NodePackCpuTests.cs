using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;

/// <summary>
/// #328: an operator of a project's node pack as a node of a CPU graph (docs/design/node-pack-contract.md, section 1.2): its formula gives
/// the GPU's value, a C++ version is an ordinary custom node, and one that only the GPU has is refused with what to do about it.
/// </summary>
internal static class NodePackCpuTests
{
    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_gpu_pure_operation(uint[] instruction, uint[] operands, uint[]? constants, uint constantWords, [Out] uint[] result);

    // Numbers where the two sides could differ: the functions' guards, halves, signs, and the wrong side of every limit.
    private static readonly float[] Numbers = [0f, 1f, -1f, 0.5f, -0.5f, 1.5f, 2.5f, -2.5f, 3.5f, 0.25f, -0.75f, 2f, 3f, -3f, 7.3f, -7.3f, 0.1f, 100f, -100f, 0.49999997f, 8388609f, 1e-20f];

    // Every function that a formula can use on the CPU, over a (and b, c) of one type.
    private static readonly (string Formula, int Inputs)[] Formulas =
    [
        ("a + b", 2), ("a - b", 2), ("a * b", 2), ("a / b", 2), ("a / 4", 1), ("a / 0", 1), ("-a", 1), ("min(a, b)", 2), ("max(a, 0.5)", 1),
        ("clamp(a, b, c)", 3), ("sin(a)", 1), ("cos(a)", 1), ("abs(a)", 1), ("floor(a)", 1), ("ceil(a)", 1), ("round(a)", 1), ("frac(a)", 1),
        ("mod(a, b)", 2), ("mod(a, 0.7)", 1), ("sign(a)", 1), ("pow(a, b)", 2), ("pow(a, 2)", 1), ("pow(a, 0.5)", 1), ("pow(a, 0)", 1), ("pow(a, -1)", 1), ("pow(a, -0.5)", 1),
        ("sqrt(a)", 1), ("exp(a)", 1), ("log(a)", 1), ("lerp(a, b, c)", 3), ("smoothstep(a, b, c)", 3), ("easespeeds(a, b, c)", 3), ("easespeeds(a, 0, 2.5)", 1), ("smoothstep(0.1, 0.9, a)", 1), ("smoothstep(0.9, 0.1, a)", 1),
        ("saturate(a)", 1), ("remap(a, float2(1, 3), float2(-2, 5))", 1), ("remap(a, float2(1, 1), float2(-2, 5))", 1), ("remap(a, float2(0.5, 3), float2(5, -2))", 1), ("ease(a, 9)", 1), ("ease(a, 29)", 1), ("ease(a, 99)", 1),
        ("fsin(a)", 1), ("fcos(a)", 1), ("ftan(a)", 1), ("fexp(a)", 1), ("flog(a)", 1), ("fatan2(a, b)", 2), ("fpow(a, b)", 2)
    ];
    // Over two Float3, giving a Float.
    private static readonly string[] Vectors =
    [
        "select(greaterthan(a.x, b.x), a.x, b.x * 2)", "select(lessthan(a.x, b.x), 1 / a.x, sqrt(a.x))", "select(true, a.x, b.x)", "remap(a.x, float2(a.y, b.x), float2(b.y, 2))", "distance(a.x, b.x)",
        "distance(a, b)", "length(a)", "normalize(b).y", "normalize(float2(a.x, b.y)).y",
        "dot(a, b)", "dot(float4(a.x, a.y, a.z, 2), float4(b.z, b.y, b.x, 1))", "cross(a, b).z", "float4(a.x, b.x, 1, 2).wzyx.z",
        "gradientnoise3d(a * 0.037)", "fbm(a * 0.037, 7u, 3i)", "turbulence(b * 0.037)", "curlnoise(a * 0.037, 3u, 2i, 0.4).y"
    ];

    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-cpu-tests", Guid.NewGuid().ToString("N")[..8]);
        try
        {
            Values(root);
            Messages(root);
            Refusals(root);
            CpuVersions(root);
            MadeByDll(root);
            MadeNodes(root);
        }
        finally { ProjectNodePacks.Use([], null); }
        Console.WriteLine("Node pack operators on the CPU: values, messages, refusals, C++, GPU only and nodes without a definition file.");
    }

    private static void Values(string root)
    {
        var cases = Formulas.SelectMany(item => new[] { (item.Formula, item.Inputs, Type: "Float", Policy: "FloatBroadcast"), (item.Formula, item.Inputs, Type: "FloatX3", Policy: "FloatBroadcast") })
            // Cross is the policy that takes two Float3 and nothing else.
            .Concat(Vectors.Select(formula => (Formula: $"float3({formula}, 0, 1)", Inputs: 2, Type: "FloatX3", Policy: "Cross")))
            .Select((item, index) => (item.Formula, item.Inputs, item.Type, item.Policy, Name: $"Case{index}")).ToArray();
        var folder = Path.Combine(root, "values");
        Pack(folder, string.Join(",\n", cases.Select(item => $$"""
            { "id": "{{item.Name}}", "typePolicy": "{{item.Policy}}", "cpu": "graph", "renderNodes": ["Studio.{{item.Name}}"],
              "inputs": [{{string.Join(", ", new[] { "a", "b", "c" }.Take(item.Inputs).Select(id => $$"""{ "id": "{{id}}", "type": "{{(item.Policy == "Cross" ? "Float3" : "Float")}}" }"""))}}], "graph": "{{item.Formula}}" }
            """)));
        var checkedValues = 0;
        ProjectNodePacks.Use([folder], "studio");
        if (ProjectNodePacks.Found.Single().Error is { } error) throw new InvalidOperationException(error);
        foreach (var item in cases) Definition(folder, item.Name, item.Type, item.Inputs);
        Load(folder);
        foreach (var item in cases)
        {
            var definition = GraphNodeDefinition.All.Single(node => node.QualifiedName == "Studio." + item.Name);
            var width = item.Type == "Float" ? 1 : 3;
            var ports = definition.InputPorts!.Select(port => port.Id).ToArray();
            var sources = ports.Select(_ => Node(item.Type)).ToArray();
            var node = Node(definition);
            var after = Node(item.Type);
            var graph = new GraphSnapshot([.. sources, node, after], [.. ports.Select((port, index) => new GraphConnectionSnapshot(sources[index].Id, node.Id, port)), new(node.Id, after.Id, null, "value")]);
            var lowered = GraphPolymorphism.Lower(PackNodeLowering.Lower(graph));
            Require(lowered.Nodes.All(one => GraphNodeDefinition.Find(one.Kind)!.Namespace == "LiberaFx"), item.Formula + ": only LIBERA FX's nodes are left");
            Require(GraphSnapshot.ContentEquals(lowered, GraphPolymorphism.Lower(PackNodeLowering.Lower(graph))), item.Formula + ": the same nodes each time");
            var type = width == 1 ? GpuType.Float : GpuType.Float3;
            var inputs = ports.Select((_, index) => new GpuNode { Id = "in" + index, Op = GpuOp.Reroute, Type = type }).ToArray();
            var next = 0;
            var (made, result) = PackNodes.Link(definition)!.Formula(inputs, type, () => "n" + next++);
            var before = checkedValues;
            foreach (var values in Samples(ports.Length, width))
            {
                // The built-in sine and cosine themselves part at such angles (their range reduction differs), with or without a pack.
                if ((item.Formula.Contains("sin(", StringComparison.Ordinal) || item.Formula.Contains("cos(", StringComparison.Ordinal)) && values.Any(value => value.Any(lane => lane > 1e6f))) continue;
                var gpu = Gpu(made, result.Id, inputs.Select((input, index) => (input.Id, values[index])));
                if (gpu.Any(value => !float.IsFinite(value) || Math.Abs(value) > 1e30f)) continue; // the CPU stops at such a number, as in any graph
                float[] cpu;
                try { cpu = Cpu(lowered, after.Id, sources.Select((source, index) => (source.Id, values[index])).ToDictionary()); }
                catch (InvalidOperationException stopped)
                {
                    // Something in the formula itself is larger than a float.
                    if (GpuOverflows(made, inputs.Select((input, index) => (input.Id, values[index])))) continue;
                    throw new InvalidOperationException($"{item.Formula} ({item.Type}) of {Text(values)}: the CPU stops ({stopped.Message}), the GPU gives {Text([gpu])}");
                }
                for (var lane = 0; lane < width; lane++)
                    Require(Math.Abs(cpu[lane] - gpu[lane]) <= Math.Max(2e-5f, Math.Abs(gpu[lane]) * 2e-5f), $"{item.Formula} ({item.Type}) of {Text(values)}: CPU {Text([cpu])}, GPU {Text([gpu])}");
                checkedValues++;
            }
            Require(checkedValues - before >= 11, $"{item.Formula} ({item.Type}): only {checkedValues - before} values were compared");
        }
        Require(checkedValues > 5000, "Enough values were compared: " + checkedValues);
        Console.WriteLine($"  {cases.Length} formulas, {checkedValues} values the same on the CPU and the GPU.");
    }

    private static IEnumerable<float[][]> Samples(int inputs, int width)
    {
        var random = new Random(328);
        for (var a = 0; a < Numbers.Length; a++)
            for (var b = 0; b < (inputs > 1 ? Numbers.Length : 1); b++)
                yield return [.. Enumerable.Range(0, inputs).Select(input => Enumerable.Range(0, width).Select(lane =>
                    input == 0 ? Numbers[(a + lane * 5) % Numbers.Length] : input == 1 ? Numbers[(b + lane * 3) % Numbers.Length] : Numbers[random.Next(Numbers.Length)]).ToArray())];
    }

    private static Dictionary<string, (uint Type, uint[] Words)> Evaluate(IReadOnlyList<GpuNode> nodes, IEnumerable<(string Id, float[] Value)> inputs)
    {
        static uint Bits(double value) => BitConverter.SingleToUInt32Bits((float)value);
        var values = inputs.ToDictionary(input => input.Id, input => (input.Value.Length == 1 ? 0u : (uint)input.Value.Length + 2, Four(input.Value.Select(value => Bits(value)))));
        foreach (var node in nodes)
        {
            var type = node.Type switch { GpuType.Float => 0u, GpuType.Int => 1u, GpuType.UInt => 2u, GpuType.Bool => 3u, _ => (uint)ParticleAbi.FloatComponentCount(node.Type) + 2 };
            if (node.Op == GpuOp.Constant)
            {
                var count = ParticleAbi.FloatComponentCount(node.Type);
                var numbers = Enumerable.Range(0, count).Select(lane => node.Value[node.Value.Count == count ? lane : 0]);
                values[node.Id] = (type, Four(numbers.Select(value => type is 1 or 2 ? (uint)(long)value : type == 3 ? value != 0 ? 1u : 0u : Bits(value))));
                continue;
            }
            uint[] instruction = [(uint)node.Op | type << 16, 0, ~0u, ~0u, ~0u, ~0u, (uint)(node.ComponentIndex ?? 0), 0], operands = new uint[16], result = new uint[4];
            for (var index = 0; index < node.Inputs.Count; index++)
            {
                var (operandType, words) = values[node.Inputs[index]];
                instruction[2 + index] = operandType << 24 | (uint)(index * 4);
                words.CopyTo(operands, index * 4);
            }
            Require(libera_gpu_pure_operation(instruction, operands, null, 0, result) == 0, $"The GPU's {node.Op} runs");
            values[node.Id] = (type, result);
        }
        return values;
    }
    private static uint[] Four(IEnumerable<uint> words) => [.. words.Concat(new uint[4]).Take(4)];

    internal static float[] Gpu(IReadOnlyList<GpuNode> nodes, string result, IEnumerable<(string, float[])> inputs)
    {
        var (type, words) = Evaluate(nodes, inputs)[result];
        return [.. words.Take(type >= 4 ? (int)type - 2 : 1).Select(BitConverter.UInt32BitsToSingle)];
    }
    private static bool GpuOverflows(IReadOnlyList<GpuNode> nodes, IEnumerable<(string, float[])> inputs)
    {
        var values = Evaluate(nodes, inputs);
        return nodes.Any(node => node.Type is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4 && values[node.Id].Words.Select(BitConverter.UInt32BitsToSingle).Any(value => !float.IsFinite(value) || Math.Abs(value) > 1e30f) ||
            // These say 0 for a result that is larger than a float.
            node.Op is GpuOp.Pow or GpuOp.FPow && Math.Abs(Math.Pow(BitConverter.UInt32BitsToSingle(values[node.Inputs[0]].Words[0]), BitConverter.UInt32BitsToSingle(values[node.Inputs[1]].Words[0]))) > 1e30 ||
            node.Op is GpuOp.Pow or GpuOp.FPow && Enumerable.Range(0, 3).Any(lane => Math.Abs(Math.Pow(BitConverter.UInt32BitsToSingle(values[node.Inputs[0]].Words[lane]),
                BitConverter.UInt32BitsToSingle(values[node.Inputs[1]].Words[values[node.Inputs[1]].Type >= 4 ? lane : 0]))) > 1e30));
    }

    /// <summary>The nodes as Core computes them, one after the other.</summary>
    private static float[] Cpu(GraphSnapshot graph, Guid result, Dictionary<Guid, float[]> given)
    {
        var values = new Dictionary<(Guid, string?), float[]>();
        float[] Of(Guid id, string? port)
        {
            if (given.TryGetValue(id, out var start)) return start;
            if (values.TryGetValue((id, port), out var known)) return known;
            var node = graph.Nodes.Single(item => item.Id == id);
            var definition = EaseSchema.Runtime(GraphNodeDefinition.Find(node.Kind)!, node.Parameters);
            float[] Input(string? name, int width)
            {
                var edge = graph.Connections.SingleOrDefault(item => item.TargetNodeId == id && item.TargetPortId == name);
                if (edge is not null) return Of(edge.SourceNodeId, edge.SourcePortId);
                var value = node.Parameters?.FirstOrDefault(item => item.Id == (name ?? "value"))?.Value ?? definition.Parameters.Single(item => item.Id == (name ?? "value")).DefaultValue;
                return value.ValueKind == JsonValueKind.Array ? [.. value.EnumerateArray().Select(item => item.GetSingle())] : [value.GetSingle()];
            }
            var kind = definition.TypeName;
            var width = definition.PortType[^1] is >= '2' and <= '4' and var digit ? digit - '0' : 1;
            float[] made;
            if (kind is "Float" or "FloatX2" or "FloatX3" or "FloatX4") made = Input(null, width);
            else if (kind.StartsWith("BreakVector", StringComparison.Ordinal)) made = [Input("a", 0)["xyzw".IndexOf(port![0])]];
            else if (kind.StartsWith("ScalarToVector", StringComparison.Ordinal)) made = [.. Enumerable.Repeat(Input("a", 0)[0], width)];
            else if (kind.StartsWith("Vector4ToVector", StringComparison.Ordinal)) made = Input("a", 0)[..width];
            else if (SelectSchema.IsRuntime(node.Kind))
                made = CoreValues.Vm(Enum.Parse<VmOp>("SelectF" + width), width, [Input("number", 1)[0], Input("limit", 1)[0], .. Input("below", width), .. Input("reached", width)]);
            else if (definition.Runtime is not null)
            {
                var inputs = definition.InputPorts!.SelectMany(item => Input(item.Id, 0)).ToList();
                if (kind == "Ease" && !EaseSchema.HasSpeeds(node.Parameters)) inputs.Add(Input("type", 1)[0]);
                made = CoreValues.Node(definition.TypeId.ToByteArray(bigEndian: true), definition.GetOutputPortType(definition.OutputPorts?[0].Id) is var type && type![^1] is >= '2' and <= '4' and var lanes ? lanes - '0' : 1, [.. inputs]);
            }
            else
            {
                var by = Input("b", width);
                made = kind.StartsWith("Divide", StringComparison.Ordinal) && by.Contains(0) ? Divided(Input("a", width), by)
                    : CoreValues.Vm(Enum.Parse<VmOp>(kind.Split("Vector")[0] + "F" + width), width, [.. Input("a", width), .. by]);
                if (made.Any(value => !float.IsFinite(value))) throw new InvalidOperationException($"{kind} is not finite");
            }
            return values[(id, port)] = made;
        }
        return Of(result, null);
    }

    // A division by 0 in an effect that plays: Core's own rule for it (LbValueRules.cpp, #581).
    private static readonly Dictionary<string, float[]> Known = [];
    private static float[] Divided(float[] a, float[] b)
    {
        var key = string.Join(" ", a.Concat(b).Select(BitConverter.SingleToUInt32Bits));
        if (Known.TryGetValue(key, out var known)) return known;
        GraphNodeSnapshot Number(float[] value) => value.Length == 1 ? Node("Float", ("value", "float", (double)value[0])) : Node($"FloatX{value.Length}", ("value", $"vector{value.Length}", value.Select(lane => (double)lane).ToArray()));
        var (first, second, divide) = (Number(a), Number(b), Node(a.Length == 1 ? "Divide" : $"DivideVector{a.Length}"));
        return Known[key] = Play(new([first, second, divide], [new(first.Id, divide.Id, "a"), new(second.Id, divide.Id, "b")]), divide.Id, out _);
    }

    private static float[] Play(GraphSnapshot graph, Guid read, out string[] notes)
    {
        using var effect = new NativeSpawnableSession(new SpawnableGroupPackage(VfxProgram.Compile(graph).ToPackageBinary(), []) { AutoDestroyWhenIdle = false }, TestEnvironment.NativeLibrary());
        effect.Advance(0);
        notes = [.. effect.Report().Values.Select(note => note.Note)];
        var value = effect.ReadRoot(read);
        return [.. value.Lanes.Take(value.Width).Select(lane => (float)lane)];
    }

    /// <summary>A formula that guards itself: the side that select did not choose is no mistake of the author (#359), the chosen one is told (#581).</summary>
    private static void Messages(string root)
    {
        // v is a Float3 and x its first number: each formula is played with v and, as one number, with x for v.
        (string Formula, float A, float Want, bool Told)[] cases =
        [
            ("select(greaterthan(x, 0), 1 / v, v * 0)", 0, 0, false), ("select(greaterthan(x, 0), 1 / v, v * 0)", 2, 0.5f, false), ("select(greaterthan(x, 0), 1 / v + 1, v + 3)", 0, 3, false),
            ("select(greaterthan(x, 0), v + 1, 1 / v)", 0, 0, true), ("select(greaterthan(x, 0), v + 1, 1 / v)", 2, 3, false), ("1 / v", 0, 0, true),
            ("select(greaterthan(x, 0), select(greaterthan(x, 1), v + 5, 1 / (v - 1)), v)", 1, 0, true), ("select(greaterthan(x, 0), select(greaterthan(x, 1), v + 5, 1 / (v - 1)), v)", 2, 7, false),
            ("1 / v * select(greaterthan(x, 0), 1, 0)", 0, 0, true), // read by more than a Select
            ("select(lessthan(x, 1), v, v + 5)", -0f, -0f, false) // the value as it is, as on the GPU
        ];
        var played = cases.SelectMany(item => new[] { (item, Wide: true), (item, Wide: false) })
            .Select((one, index) => (one.item.A, one.item.Want, one.item.Told, one.Wide, Name: "Guard" + index,
                Formula: one.Wide ? one.item.Formula.Replace("greaterthan(x", "greaterthan(a.x").Replace("lessthan(x", "lessthan(a.x").Replace("v", "a")
                    : $"float3({one.item.Formula.Replace("(x", "(a.x").Replace("v", "a.x")}, 0, 1)")).ToArray();
        var folder = Path.Combine(root, "messages");
        Pack(folder, string.Join(",\n", played.Select(item => $$"""{ "id": "{{item.Name}}", "typePolicy": "Cross", "cpu": "graph", "renderNodes": ["Studio.{{item.Name}}"], "inputs": [{ "id": "a", "type": "Float3" }, { "id": "b", "type": "Float3" }], "graph": "{{item.Formula}}" }""")));
        ProjectNodePacks.Use([folder], "studio");
        if (ProjectNodePacks.Found.Single().Error is { } error) throw new InvalidOperationException(error);
        foreach (var item in played) Definition(folder, item.Name, "FloatX3", 2);
        Load(folder);
        foreach (var item in played)
        {
            // The value is read behind the pack's node, times 1.
            GraphNodeSnapshot Three(double value) => Node("FloatX3", ("value", "vector3", new[] { value, value, value }));
            var (source, one, node, after) = (Three(item.A), Three(1), Node(GraphNodeDefinition.All.Single(found => found.QualifiedName == "Studio." + item.Name)), Node("MultiplyVector3"));
            var got = Play(new([source, one, node, after], [new(source.Id, node.Id, "a"), new(node.Id, after.Id, "a", "value"), new(one.Id, after.Id, "b")]), after.Id, out var notes);
            Require(got.Length == 3 && got.Take(item.Wide ? 3 : 1).All(value => BitConverter.SingleToInt32Bits(value) == BitConverter.SingleToInt32Bits(item.Want)), $"{item.Formula} of {item.A}: {Text([got])}, not {item.Want}");
            Require(notes.SequenceEqual(item.Told ? ["Divide"] : []), $"{item.Formula} of {item.A} tells [{string.Join(", ", notes)}]");
        }
        // In a block of CPU particles, of which one has 0: the same formulas.
        foreach (var item in played.Where(item => item.Formula.Contains("1 / a") && !item.Formula.Contains("- 1")).DistinctBy(item => item.Formula))
        {
            var (id, from, three, node, first) = (Node("CpuParticleId"), Node("Subtract", ("b", "float", 100d)), Node("ScalarToVector3"),
                Node(GraphNodeDefinition.All.Single(found => found.QualifiedName == "Studio." + item.Name)), Node("BreakVector3"));
            var size = Node("Abs"); // no size below 0
            var guarded = item.Formula.Contains("), 1 / a", StringComparison.Ordinal);
            PreviewReportValueTests.InParticles(TestEnvironment.NativeLibrary(), item.Formula + " in particles", 200, [id, from, three, node, first, size],
                [new(id.Id, from.Id, "a", GraphNodeDefinition.Find(id.Kind)!.OutputPorts?.FirstOrDefault()?.Id), new(from.Id, three.Id, "a"), new(three.Id, node.Id, "a"), new(node.Id, first.Id, "a", "value"), new(first.Id, size.Id, "a", "x")],
                size.Id, guarded ? null : "Divide", first.Id); // "in or beside" the next node: the formula's nodes are the converter's own
        }
    }

    private static void Refusals(string root)
    {
        var number = 0;
        void Refused(string operators, params string[] expected)
        {
            var folder = Path.Combine(root, "refused" + number++);
            Pack(folder, operators);
            ProjectNodePacks.Use([folder], "studio");
            var error = ProjectNodePacks.Found.Single().Error ?? throw new InvalidOperationException("Must be refused: " + operators);
            foreach (var part in expected) Require(error.Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {error}");
        }
        Refused(Operator("sin(time)", "\"cpu\": \"formula\""), "operator 'Pulse'", "\"cpu\" 'formula' is neither \"graph\" nor");
        Refused(Operator("sin(time)", $"\"cpu\": \"{Guid.NewGuid():D}\""), "\"cpu\" needs \"renderNodes\"");
        Refused(Operator("greaterthan(time, 1)", "\"cpu\": \"graph\"").Replace("FloatUnary", "ScalarComparison"), "a result of Float, Float2, Float3 or Float4");
        Refused(Operator("sin(time)", "\"renderNodes\": [\"Pulse\"]"), "'Pulse' is not a node of the project");
        Refused(Operator("sin(time)", "\"renderNodes\": [\"LiberaFx.Sin\"]"), "'LiberaFx.Sin' is not a node of the project");
        Refused(Operator("sin(time)", "\"renderNodes\": [{ \"node\": \"Studio.Pulse\", \"ports\": [] }]"), "unknown field \"ports\"");
        Refused(Operator("sin(time)", Linked) + ", " + Operator("cos(time)", Linked, "Other"), "'Studio.Pulse' is in \"renderNodes\" of 'Pulse' and 'Other'");
        Refused(Operator("time * random(7u)", Linked + ", \"cpu\": \"graph\""), "operator 'Pulse', graph, line 1", "\"cpu\": \"graph\"", "'random'");
        Refused(Operator("ease(time, time)", Linked + ", \"cpu\": \"graph\""), "the type of 'ease' must be a number written in the formula");
        Refused("""{ "id": "Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "lsl": "StudioPulse", "cpu": "graph", "renderNodes": ["Studio.Pulse"] }""", "is a shader function");
    }

    private const string Linked = "\"renderNodes\": [\"Studio.Pulse\"]";
    private static string Operator(string formula, string more, string id = "Pulse") =>
        $$"""{ "id": "{{id}}", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "{{formula}}", {{more}} }""";

    // #325: a node that the pack's DLL makes has no formula, so the CPU can play a C++ version only, and the message must not offer "graph".
    private static void MadeByDll(string root)
    {
        var folder = Path.Combine(root, "dll");
        Definition(folder, "Pulse", "Float", 1);
        Load(folder);
        Pack(folder, """{ "id": "Pulse", "typePolicy": "FloatUnary", "handler": true, "inputs": [{ "id": "time", "type": "Float" }], "renderNodes": ["Studio.Pulse"] }""", "\"assembly\": \"StudioTestNodes.dll\",");
        File.Copy(Path.Combine(AppContext.BaseDirectory, "TestPack", "StudioTestNodes.dll"), Path.Combine(folder, "fx", "StudioTestNodes.dll"));
        var pack = NodePackFile.Read(Path.Combine(folder, "fx", NodePackFile.FileName), "studio");
        var definition = GraphNodeDefinition.All.Single(node => node.QualifiedName == "Studio.Pulse");
        AppContext.SetData("liberafx.test.pack.mistake", "pulse"); // the test DLL then makes the operator Pulse
        try
        {
            ProjectNodePacks.Use([folder], "studio", null, new HashSet<(string, string)> { (pack.Id, pack.Assembly!.Hash) });
            var problem = PackNodes.CpuProblem(definition) ?? throw new InvalidOperationException("Only the GPU has it: " + ProjectNodePacks.DllError(pack.Id));
            Require(problem.Contains("is GPU only") && problem.Contains("write a C++ version") && !problem.Contains("\"graph\""), problem);
        }
        finally { AppContext.SetData("liberafx.test.pack.mistake", null); }
    }

    // #411: a formula is a node without a definition file: made from the pack's file, the same every time; a file that somebody wrote wins.
    private static void MadeNodes(string root)
    {
        var folder = Path.Combine(root, "made");
        var written = Definition(folder, "Written", "Float", 1);
        var definitions = GraphNodeDefinition.LoadDirectory(folder, out _);
        const string mix = "\"inputs\": [{ \"id\": \"from\", \"type\": \"Float3\", \"default\": [1, 2, 3] }, { \"id\": \"amount\", \"type\": \"Float\", \"default\": 0.5 }]";
        void Use(string second = "amount", string[]? off = null)
        {
            Pack(folder, string.Join(", ",
                $$"""{ "id": "MadeMix", "displayName": "Mix", "typePolicy": "FloatBroadcast", {{mix.Replace("amount", second)}}, "graph": "from * {{second}}", "cpu": "graph" }""",
                Operator("time * 3", "\"comment\": \"GPU only\"", "MadeGpu"),
                Operator("time * 4", "\"cpu\": \"graph\", \"renderNodes\": [{ \"node\": \"Studio.MadeNamed\", \"inputs\": [\"age\"] }]", "Named"),
                Operator("time * 5", "\"cpu\": \"graph\", \"renderNodes\": [\"Studio.Written\"]", "Hand"),
                Operator("greaterthan(time, 1)", "\"comment\": \"no wire carries a Bool\"", "Bigger").Replace("FloatUnary", "ScalarComparison")));
            ProjectNodePacks.Use([folder], "studio", off);
            if (ProjectNodePacks.Found.Single().Error is { } error) throw new InvalidOperationException(error);
        }
        Use();
        var made = PackNodes.Load(definitions, out var warnings);
        Require(warnings.Count == 0 && made.Select(item => item.QualifiedName).SequenceEqual(["studio.nodes.fx.MadeMix", "studio.nodes.fx.MadeGpu", "Studio.MadeNamed"]),
            $"One node for each formula without a file: {string.Join(", ", made.Select(item => item.QualifiedName))} {string.Join(", ", warnings)}");
        var (blend, gpu, named) = (made[0], made[1], made[2]);
        Require(blend.Name == "Mix" && blend.Group == "studio.nodes.fx" && blend.PortType == "FloatX3" && blend.InputPorts!.Select(port => (port.Id, port.PortType!)).SequenceEqual([("from", "FloatX3"), ("amount", "Float")]) &&
            blend.Parameters[0].DefaultValue.GetRawText() == "[1,2,3]" && blend.Parameters[1].DefaultValue.GetDouble() == 0.5, "The ports are the operator's: names, types, order and defaults");
        // A saved graph has this id. Another one here: every graph with such a node loses it.
        Require(blend.TypeId == Guid.Parse("88d2d664-1a67-5a0b-6af4-d30f5fbc5301") && blend.Kind.Value == blend.TypeId.ToString("D"), "The id never changes: " + blend.TypeId);
        Require(named.InputPorts!.Single().Id == "age" && GraphNodeDefinition.All.Single(item => item.QualifiedName == "Studio.Written").TypeId == written, "The pack's own port names; the written file wins");
        Require(PackNodes.Load(definitions, out _).SequenceEqual(made), "The next time it is the same");
        Require(NodeAvailability.IsUsable(blend, NodePlace.CpuUpdate) && NodeAvailability.IsUsable(blend, NodePlace.GpuRender) && !NodeAvailability.IsUsable(gpu, NodePlace.CpuUpdate) &&
            NodeAvailability.IsUsable(gpu, NodePlace.GpuRender) && NodeAvailability.Reason(gpu, NodePlace.CpuUpdate)!.Contains("\"cpu\": \"graph\"", StringComparison.Ordinal), "The places follow the operator");

        // With nothing wired, the defaults: (1, 2, 3) * 0.5. A mistake in the order would give another vector.
        GraphNodeSnapshot node = Node(blend), after = Node("FloatX3");
        var graph = new GraphSnapshot([node, after], [new(node.Id, after.Id, null, "value")]);
        Require(Cpu(GraphPolymorphism.Lower(PackNodeLowering.Lower(graph)), after.Id, []).SequenceEqual([0.5f, 1f, 1.5f]), "The CPU plays the formula with the defaults");
        RenderTargetTests.GpuSample(out var system);
        GpuRender(system, gpu, "time");

        // The pack is changed or switched off while the program runs.
        Use("much");
        PackNodes.Load(definitions, out warnings);
        Require(warnings.Count == 0 || warnings.Single().Contains("restart", StringComparison.Ordinal), string.Join(", ", warnings));
        Require(warnings.Count == 1, "Other inputs need a new start, as with a definition file");
        Use(off: ["studio.nodes.fx"]);
        Require(PackNodes.Load(definitions, out warnings).Count == 0 && warnings.Count == 0, "A pack that is switched off offers nothing");
        try { VfxProgram.Compile(graph); throw new InvalidOperationException("A node of a pack that is off must be refused."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("'studio.nodes.fx', which is switched off", StringComparison.Ordinal), error.Message); }
        Require(!NodeAvailability.IsUsable(blend, NodePlace.CpuUpdate) && !NodeAvailability.IsUsable(gpu, NodePlace.GpuRender), "It is not offered anywhere");
    }

    private static void CpuVersions(string root)
    {
        var folder = Path.Combine(root, "versions");
        const string shader = """{ "id": "Shader", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "lsl": "StudioShader", "renderNodes": ["Studio.Shader"]MORE }""";
        var cpp = Definition(folder, "Cpp", "Float", 1, runtime: true);
        Definition(folder, "Formula", "Float", 1);
        Definition(folder, "Formula3", "FloatX3", 1);
        Definition(folder, "OnlyGpu", "Float", 1);
        Definition(folder, "Shader", "Float", 1);
        Definition(folder, "Alone", "Float", 1);
        Load(folder);
        void Use(string more = "", string cppCpu = "")
        {
            Pack(folder, string.Join(", ", Operator("sin(time) * 2", "\"cpu\": \"graph\", \"renderNodes\": [\"Studio.Formula\", \"Studio.Formula3\"]", "Formula"),
                Operator("time * 2", "\"renderNodes\": [\"Studio.OnlyGpu\"]" + more, "OnlyGpu"), shader.Replace("MORE", ""),
                shader.Replace("Shader\"", "Cpp\"").Replace("MORE", cppCpu)));
            var functions = Directory.CreateDirectory(Path.Combine(folder, "fx", NodePackShader.Folder)).FullName;
            File.WriteAllText(Path.Combine(functions, "nodes.lsl"), "float StudioShader(float time) { return time; }\nfloat StudioCpp(float time) { return time * 3.0; }\n");
            ProjectNodePacks.Use([folder], "studio");
            if (ProjectNodePacks.Found.Single().Error is { } error) throw new InvalidOperationException(error);
        }
        static GraphNodeDefinition Of(string name) => GraphNodeDefinition.All.Single(node => node.QualifiedName == "Studio." + name);
        static VfxProgram Compile(string name)
        {
            var definition = Of(name);
            var (source, node, after) = (Node("Float"), Node(definition), Node("Float"));
            return VfxProgram.Compile(new([source, node, after], [new(source.Id, node.Id, "a"), new(node.Id, after.Id, null, "value")]));
        }
        void Refused(string name, params string[] expected)
        {
            try { Compile(name); }
            catch (InvalidDataException error)
            {
                foreach (var part in expected) Require(error.Message.Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {error.Message}");
                return;
            }
            throw new InvalidOperationException(name + " must be refused.");
        }

        Use();
        Require(Compile("Formula").CustomInstructions.Any(item => item.TypeId == GraphNodeDefinition.All.Single(node => node.QualifiedName == "LiberaFx.Sin").TypeId), "The formula is made of LIBERA FX's nodes");
        // GPU only: the node, the operator, and what to do. The editor's menus say the same.
        Refused("OnlyGpu", "'OnlyGpu node'", "'studio.nodes.fx/OnlyGpu' is GPU only", "GPU Particle", "\"cpu\": \"graph\"", NodePackFile.FileName);
        Refused("Shader", "'studio.nodes.fx/Shader' is GPU only", "a C++ version as a custom node");
        Refused("Cpp", "'studio.nodes.fx/Cpp' is GPU only", $"\"cpu\": \"{cpp:D}\"", "Cpp.json says that the node is C++");
        Require(!NodeAvailability.IsUsable(Of("OnlyGpu"), NodePlace.CpuUpdate) && NodeAvailability.IsUsable(Of("OnlyGpu"), NodePlace.GpuRender) &&
            NodeAvailability.IsUsable(Of("Formula"), NodePlace.CpuUpdate) && NodeAvailability.Reason(Of("OnlyGpu"), NodePlace.CpuUpdate)!.Contains("GPU only", StringComparison.Ordinal), "The places follow the pack");

        Use(", \"cpu\": \"graph\"", $", \"cpu\": \"{cpp:D}\"");
        Compile("OnlyGpu");
        Require(Compile("Cpp").CustomInstructions.Single().TypeId == cpp, "The C++ version is an ordinary custom node");
        Use(cppCpu: $", \"cpu\": \"{Guid.NewGuid():D}\"");
        Refused("Cpp", "is the node type", "not this one");
        // A node that no pack names has nothing that plays it.
        Refused("Alone", "'Alone node'");

        // One GPU Render Graph with the node, one CPU Render Graph with it.
        Use();
        foreach (var name in new[] { "Formula3", "OnlyGpu", "Shader" })
        {
            var definition = Of(name);
            var gpu = RenderTargetTests.GpuSample(out var system);
            string? problem = null;
            try { GpuRender(system, definition); }
            catch (Exception error) when (error is GpuValidationException or InvalidDataException) { problem = error.Message; }
            Require(name == "Shader" ? problem?.Contains("studio.nodes.fx/Shader", StringComparison.Ordinal) == true : problem is null, $"{name} in a GPU Render Graph: {problem}");
        }
    }

    /// <summary>
    /// For liberafx_pack_operator_node_tests: a CPU particle whose Update writes one curve over Age three times into Color, by an operator with a
    /// C++ version (red: Core/tests/Host/PackOperator/StudioStep.cpp), by a formula (green) and by the built-in Smoothstep (blue).
    /// cpu.lfxp has all three; formula.lfxp has no C++ and plays in any game. cpu.txt names the particle.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        var folder = Path.Combine(directory, "cpu");
        var step = Definition(folder, "Step", "Float", 3, runtime: true, id: "5d1c2a40-93b7-4c0e-8f11-328000000001");
        Definition(folder, "Curve", "Float", 1, id: "5d1c2a40-93b7-4c0e-8f11-328000000002");
        const string inputs = """{ "id": "edge0", "type": "Float" }, { "id": "edge1", "type": "Float" }, { "id": "value", "type": "Float" }""";
        Pack(folder, $$"""
            { "id": "Step", "typePolicy": "FloatBroadcast", "inputs": [{{inputs}}], "lsl": "StudioStep", "cpu": "{{step:D}}", "renderNodes": [{ "node": "Studio.Step", "inputs": ["b", "c", "a"] }] },
            """ + Operator("Ramp(saturate((time - 0.1) / (0.9 - 0.1)))", "\"cpu\": \"graph\", \"renderNodes\": [\"Studio.Curve\"]", "Curve") + ", " +
            Operator("time * time * (3 - 2 * time)", "\"comment\": \"The curve of a smooth step.\"", "Ramp"));
        File.WriteAllText(Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "fx", NodePackShader.Folder)).FullName, "step.lsl"),
            "float StudioStep(float edge0, float edge1, float value)\n{\n    float t = edge0 == edge1 ? 0.0 : saturate((value - edge0) / (edge1 - edge0));\n    return t * t * (3.0 - 2.0 * t);\n}\n");
        Load(folder);
        ProjectNodePacks.Use([folder], "studio");
        if (ProjectNodePacks.Found.Single().Error is { } error) throw new InvalidOperationException(error);
        void Write(string name, GraphSnapshot graph) =>
            File.WriteAllBytes(Path.Combine(folder, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        foreach (var (name, lanes) in new[] { ("cpu", new[] { "Step", "Curve", "Smoothstep" }), ("formula", ["Curve", "Curve", "Smoothstep"]) })
        {
            Write(name, CpuEffect(lanes, out var particle));
            File.WriteAllText(Path.Combine(folder, name + ".txt"), $"particle {particle:D}\n");
        }
        // For Godot's pack_operator_node_smoke: red by the formula, green by the built-in node, in a CPU Update and in a GPU particle's Render Graph.
        Write("picture-cpu", CpuEffect(["Curve", "Smoothstep"], out _));
        Write("picture-gpu", GpuEffect());
        ProjectNodePacks.Use([], null);
    }

    private static NodeParameterSnapshot Set(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    /// <summary>The graph with one curve over an age in each of the first lanes of the output's color, each lane by the named node; alpha is 1.</summary>
    private static GraphSnapshot Curves(GraphSnapshot graph, GraphNodeSnapshot source, string age, GraphNodeSnapshot output, string[] kinds)
    {
        NodeParameterSnapshot[] edges = [Set("b", "float", 0.1), Set("c", "float", 0.9)];
        var made = kinds.Distinct().ToDictionary(kind => kind, kind => kind switch
        {
            "Curve" => Node(GraphNodeDefinition.All.Single(node => node.QualifiedName == "Studio.Curve")),
            "Step" => Node(GraphNodeDefinition.All.Single(node => node.QualifiedName == "Studio.Step")) with { Parameters = edges },
            _ => Node(kind) with { Parameters = edges }
        });
        var (lanes, color) = (Node("ComposeVector4") with { Parameters = [Set("a", "float", 1d)] }, Node("Vector4ToColor"));
        return graph with
        {
            Nodes = [.. graph.Nodes, .. made.Values, lanes, color],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"),
                .. made.Values.Select(node => new GraphConnectionSnapshot(source.Id, node.Id, "a", age)),
                .. kinds.Select((kind, lane) => new GraphConnectionSnapshot(made[kind].Id, lanes.Id, "rgb"[lane..(lane + 1)], "value")),
                new(lanes.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]
        };
    }

    private static GraphSnapshot GpuEffect()
    {
        RenderTargetTests.GpuSample(out var system, null);
        var child = system.ChildGraph!;
        var renderer = child.Nodes.First(node => GpuRenderGraph.IsRenderer(node.Kind));
        var graph = renderer.ChildGraph!;
        graph = Curves(graph, graph.Nodes.Single(node => node.Kind.Value == "RenderParticle"), "normalizedAge", graph.Nodes.Single(node => node.Kind.Value == "RenderOutput"), ["Curve", "Smoothstep"]);
        system = system with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => node.Id == renderer.Id ? renderer with { ChildGraph = graph } : node)] } };
        return new([system], []) { AutoDestroyWhenIdle = false };
    }

    private static GraphSnapshot CpuEffect(string[] kinds, out Guid particle)
    {
        var graph = RenderTargetTests.CpuSample(out var system, null, material: false);
        var update = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var stage = update.ChildGraph!;
        var input = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        stage = Curves(stage, input, "age", output, kinds);
        particle = system.Id;
        var changed = system with
        {
            Parameters = [Set("rate", "float", 20d)],
            ChildGraph = system.ChildGraph with { Nodes = [.. system.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update with { ChildGraph = stage } : node)] }
        };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == changed.Id ? changed : node)] };
    }

    /// <summary>The GPU particle's first renderer with the node before the output's position.</summary>
    private static void GpuRender(GraphNodeSnapshot system, GraphNodeDefinition definition, string port = "a")
    {
        var renderer = system.ChildGraph!.Nodes.First(node => GpuRenderGraph.IsRenderer(node.Kind));
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == "RenderOutput");
        var vector = definition.PortType == "FloatX3";
        var (source, node, lanes) = (Node(vector ? "FloatX3" : "Float"), Node(definition), Node("ComposeVector3"));
        graph = graph with
        {
            Nodes = [.. graph.Nodes, source, node, .. vector ? [] : new[] { lanes }],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "position"), new(source.Id, node.Id, port),
                .. vector ? [new(node.Id, output.Id, "position", "value")] : new GraphConnectionSnapshot[] { new(node.Id, lanes.Id, "x", "value"), new(lanes.Id, output.Id, "position", "value") }]
        };
        GpuRenderGraph.Compile(renderer with { ChildGraph = graph }, GpuParticleEditorService.ReadState(system));
    }

    private static GraphNodeSnapshot Node(string kind) => Node(GraphNodeDefinition.All.Single(item => item.QualifiedName == "LiberaFx." + kind));
    private static GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] numbers) =>
        Node(kind) with { Parameters = [.. numbers.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))] };
    private static GraphNodeSnapshot Node(GraphNodeDefinition definition) =>
        new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);

    internal static Guid Definition(string folder, string name, string type, int inputs, bool runtime = false, string? id = null, string gpu = "gpuRender")
    {
        var typeId = id is null ? Guid.NewGuid() : Guid.Parse(id);
        Directory.CreateDirectory(folder);
        var zero = type == "Float" ? "0" : "[0, 0, 0]";
        var ports = new[] { "a", "b", "c" }.Take(inputs).ToArray();
        File.WriteAllText(Path.Combine(folder, name + ".json"), $$"""
            { "schemaVersion": 1, "typeId": "{{typeId:D}}", "namespace": "Studio", "kind": "{{name}}", "name": "{{name}} node", "group": "Studio", "portType": "{{type}}", "portCategory": "Parameter",
              "places": { "default": "usable", "{{gpu}}": "usable" },{{(runtime ? " \"runtime\": { \"kind\": \"custom\", \"abiVersion\": 1, \"execution\": \"parameter\" }," : "")}}
              "inputPorts": [{{string.Join(", ", ports.Select(port => $$"""{ "id": "{{port}}", "name": "{{port}}", "portType": "{{type}}", "category": "Parameter" }"""))}}],
              "outputPorts": [{ "id": "value", "name": "Value", "portType": "{{type}}", "category": "Parameter" }],
              "parameters": [{{string.Join(", ", ports.Select(port => $$"""{ "id": "{{port}}", "name": "{{port}}", "type": "{{(type == "Float" ? "float" : "vector3")}}", "defaultValue": {{zero}} }"""))}}] }
            """);
        return typeId;
    }

    private static void Load(string folder)
    {
        GraphNodeDefinition.LoadDirectory(folder, out var warnings);
        Require(warnings.Count == 0, string.Join(Environment.NewLine, warnings));
    }

    private static void Pack(string folder, string operators, string more = "") =>
        File.WriteAllText(Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "fx")).FullName, NodePackFile.FileName),
            $$"""{ "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.0.0", {{more}} "operators": [{{operators}}] }""");

    private static string Text(float[][] values) => string.Join(" | ", values.Select(value => string.Join(", ", value.Select(lane => lane.ToString("R")))));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
