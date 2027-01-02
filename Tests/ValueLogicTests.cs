using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// #359 And, Or, Xor and Not (docs/design/value-logic.md): every combination of 0 to 4 inputs gives the same value on the
/// CPU (Core's Render Graph over the C ABI) and in a GPU kernel (its lowered nodes), and is the one the truth table says;
/// the cards are the same in both places; a comparison is a Bool; and no operator of the GPU list has the function of a
/// CPU node under another name, except the differences written here.
/// </summary>
internal static class ValueLogicTests
{
    private static readonly string[] Names = ["And", "Or", "Xor", "Not"];

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);

    public static void Run()
    {
        VerifyCards();
        VerifyAuthoring();
        VerifyTruthTables();
        VerifyEffectGraph();
        VerifyKernelRules();
        VerifyBothLists();
        Console.WriteLine("And, Or, Xor and Not: cards, authoring, all combinations on CPU and GPU, Compare as Bool and both node lists passed.");
    }

    private static bool Truth(string name, bool?[] inputs)
    {
        var wired = inputs.Where(input => input is not null).Select(input => input!.Value).ToArray();
        return name switch
        {
            "And" => wired.All(value => value),
            "Or" => wired.Any(value => value),
            "Xor" => wired.Count(value => value) % 2 == 1,
            _ => !wired.Any(value => value)
        };
    }

    private static void VerifyCards()
    {
        foreach (var name in Names)
        {
            var node = GraphNodeDefinition.Find(new(name)) ?? throw new InvalidOperationException($"{name} is not defined.");
            var op = Enum.Parse<GpuOp>(name);
            Require(node.PortType == "Bool" && node.Group == "Logic" && node.DescriptionKey is not null, $"{name} is a Bool node of the group Logic.");
            var pins = DynamicPinSchema.Effective(node, null).InputPorts!.Select(port => port.Name).ToArray();
            Require(pins.SequenceEqual(name == "Not" ? ["A"] : ["A", "B"]), $"{name}: pins {string.Join(", ", pins)}");
            var operation = GpuOperationRegistry.Operations[op];
            Require(operation.MinInputs == pins.Length && operation.MaxInputs == (name == "Not" ? 1 : 16) && operation.Grows == (name != "Not"),
                $"{name} takes the same number of inputs in a kernel.");
            Require(operation.MaxInputs == (node.DynamicPins?.Single().MaxCount ?? 1), $"{name} grows to the same number of inputs on CPU and GPU.");
        }
    }

    private static void VerifyAuthoring()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var compare = workspace.CreateNode(Kind("Compare"));
        var number = workspace.CreateNode(Kind("Float"));
        var and = workspace.CreateNode(Kind("And"));
        var not = workspace.CreateNode(Kind("Not"));
        var toFloat = workspace.CreateNode(Kind("BoolToFloat"));
        Require(workspace.TryConnectNodes(compare, and, out _, "in0", "condition") && workspace.TryConnectNodes(and, not, out _, "in0", "value") &&
            workspace.TryConnectNodes(not, toFloat, out _, "a", "value"), "Compare, And, Not and Bool to Scalar connect.");
        Require(!workspace.TryConnectNodes(number, and, out _, "in1"), "A number is not a Bool: And refuses it.");
        Require(!workspace.TryConnectNodes(compare, and, out _, "in1", "event"), "A Signal is not a Bool: And refuses it.");
        for (var count = 3; count <= 16; count++) and.AddDynamicInputCommand.Execute(null);
        Require(and.InputPorts.Count == 16 && and.InputPorts[^1].Name == "P" && !and.CanAddDynamicInput, "\"+\" adds inputs up to 16, named A to P.");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        Require(SavedGraph.Same(workspace.CreateSnapshot(), ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph),
            "The nodes and their inputs survive save and load.");
    }

    // Every way to leave an input unwired or give it False or True, for 1 input (Not) or 2 to 4.
    private static IEnumerable<bool?[]> Combinations(string name)
    {
        for (var count = name == "Not" ? 1 : 2; count <= (name == "Not" ? 1 : 4); count++)
            for (var code = 0; code < (int)Math.Pow(3, count); code++)
                yield return [.. Enumerable.Range(0, count).Select(index => (code / (int)Math.Pow(3, index) % 3) switch { 0 => (bool?)null, 1 => false, _ => true })];
    }

    private static void VerifyTruthTables()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<GraphCreate>("libera_render_graph_create");
            var destroy = Export<GraphDestroy>("libera_render_graph_destroy");
            var evaluate = Export<GraphEvaluate>("libera_render_graph_evaluate");
            foreach (var name in Names)
                foreach (var inputs in Combinations(name))
                {
                    var expected = Truth(name, inputs) ? 1 : 0;
                    var label = $"{name}({string.Join(", ", inputs.Select(input => input?.ToString() ?? "-"))})";
                    var compiled = RenderGraphCompilation.Compile(Renderer("CpuParticleModelDraw", name, inputs));
                    Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, label + " must load.");
                    try
                    {
                        var values = new double[compiled.Stride];
                        var particle = new byte[160];
                        BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
                        Require(evaluate(graph, particle, 1, IntPtr.Zero, 0, values) == 0, label + " must run.");
                        var scale = values[compiled.Outputs.Single(item => item.Id == "scale").Offset];
                        Require(scale == expected, $"CPU {label} is {scale}, not {expected}.");
                    }
                    finally { destroy(graph); }
                    var gpu = Kernel(name, inputs);
                    Require(gpu == expected, $"GPU kernel {label} is {gpu}, not {expected}.");
                }
            // The GPU Render Graph takes the same nodes.
            foreach (var name in Names)
                Require(GpuRenderGraph.Compile(Renderer("GpuParticleModelRenderer", name, [true]), new GpuEditorState()).Base64.Length > 0, name);
        }
        finally { NativeLibrary.Free(library); }
    }

    private static GraphNodeSnapshot Renderer(string type, string name, bool?[] inputs)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        var graph = RenderGraphSchema.CreateDefault(definition.Kind);
        var result = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        List<GraphNodeSnapshot> nodes = [.. graph.Nodes];
        var edges = graph.Connections.Where(edge => edge.TargetNodeId != result.Id || edge.TargetPortId != "scale").ToList();
        var logic = Node(name, name == "Not" ? [] : [("inputCount", "int", Math.Max(2, inputs.Length))]);
        nodes.Add(logic);
        foreach (var (input, index) in inputs.Select((input, index) => (input, index)))
            if (input is { } value)
            {
                var source = Node("Bool", ("value", "bool", value));
                nodes.Add(source);
                edges.Add(new(source.Id, logic.Id, $"in{index}"));
            }
        var toFloat = Node("BoolToFloat");
        var widen = Node("ScalarToVector3");
        nodes.AddRange([toFloat, widen]);
        edges.AddRange([new(logic.Id, toFloat.Id, "a", "value"), new(toFloat.Id, widen.Id, "a"), new(widen.Id, result.Id, "scale")]);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: new(nodes, edges));
    }

    /// <summary>One kernel that writes 1 or 0 to Size.x, lowered and evaluated: only Constant and Select may be left of the logic.</summary>
    private static float Kernel(string name, bool?[] inputs)
    {
        List<GpuNode> nodes =
        [
            .. inputs.Select((input, index) => (input, index)).Where(item => item.input is not null)
                .Select(item => new GpuNode { Id = $"in{item.index}", Op = GpuOp.Constant, Type = GpuType.Bool, Value = [item.input!.Value ? 1 : 0] }),
            new() { Id = "logic", Op = Enum.Parse<GpuOp>(name), Type = GpuType.Bool, Inputs = [.. inputs.Select((input, index) => input is null ? "" : $"in{index}")] },
            new() { Id = "one", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] },
            new() { Id = "zero", Op = GpuOp.Constant, Type = GpuType.Float, Value = [0] },
            new() { Id = "number", Op = GpuOp.Select, Type = GpuType.Float, Inputs = ["logic", "one", "zero"] }
        ];
        var sample = GpuSamples.CreateEmitter();
        var program = sample with
        {
            Kernels = [.. sample.Kernels.Select(kernel => kernel.Stage == KernelStage.Update
                ? new KernelGraph { Id = kernel.Id, Stage = kernel.Stage, Nodes = nodes, Writes = [new("w", "Rotation", "number")] } : kernel)]
        };
        GpuCompiler.Compile(program);
        // The converter gives an unwired input the constant of the operator before it lowers.
        var defaults = GpuOperationRegistry.GetDefaultInputs(Enum.Parse<GpuOp>(name), GpuType.Bool);
        for (var index = 0; index < inputs.Length; index++)
            if (inputs[index] is null)
            {
                nodes.Add(new() { Id = $"in{index}", Op = GpuOp.Constant, Type = GpuType.Bool, Value = [.. defaults[index].DefaultValue] });
                nodes.Single(node => node.Id == "logic").Inputs[index] = $"in{index}";
            }
        var problems = GpuCompiler.Validate(program);
        Require(problems.Count == 0, $"{name}: {string.Join("; ", problems.Select(problem => problem.Message))}");
        var lowered = GpuCompiler.Lower(program).Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
        var byId = lowered.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        float Value(string id) => byId[id] switch
        {
            { Op: GpuOp.Constant } node => (float)node.Value[0],
            { Op: GpuOp.Select } node => Value(node.Inputs[0]) != 0 ? Value(node.Inputs[1]) : Value(node.Inputs[2]),
            var node => throw new InvalidOperationException($"{name} left the operator {node.Op}.")
        };
        return Value(lowered.Writes.Single(write => write.Attribute == "Rotation").Value);
    }

    private static void VerifyEffectGraph()
    {
        var compare = Node("Compare");
        var and = Node("And");
        var toFloat = Node("BoolToFloat");
        var program = VfxProgram.Compile(new([compare, and, toFloat],
            [new(compare.Id, and.Id, "in0", "condition"), new(and.Id, toFloat.Id, "a", "value")]));
        Require(program.TypedInstructions.Any(item => item.NodeId == and.Id), "The value of And keeps the node's id.");
        var add = Node("Add");
        try
        {
            VfxProgram.Compile(new([compare, add], [new(compare.Id, add.Id, "a", "condition")]));
            throw new InvalidOperationException("Compare's Condition is a Bool: a number input takes it only through Bool to Scalar.");
        }
        catch (InvalidDataException) { }
        // #648: a pin without a number of its own needs its wire, also the one of a node that only the compiler makes.
        foreach (var kind in new[] { "BreakVector3", "ScalarToVector3", "MaskVector2", "Vector2ToVector3", "FloatToInt32", "LogicRuntimeSelectFloat", "LogicRuntimeSelectMatrix" })
        {
            var message = "";
            try { VfxProgram.Compile(new([Node(kind)], [])); }
            catch (InvalidDataException error) { message = error.Message; }
            Require(message.Contains("requires an input connection", StringComparison.Ordinal), $"{kind} without its wire is an error: {message}");
        }
    }

    private static void VerifyKernelRules()
    {
        var wrong = new KernelGraph { Id = "k", Stage = KernelStage.Update, Nodes =
        [
            new() { Id = "number", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] },
            new() { Id = "and", Op = GpuOp.And, Type = GpuType.Bool, Inputs = ["number", ""] }
        ] };
        Require(GpuCompiler.Validate(GpuSamples.CreateEmitter() with { Kernels = [wrong] }).Any(problem => problem.NodeId == "and"),
            "And of a kernel takes Bools only.");
        // The text of a kernel has all inputs, also more than the five other functions take.
        var many = string.Join(", ", Enumerable.Range(0, 16).Select(index => $"greaterthan(@Age, {index}.0)"));
        var kernel = GpuDsl.Compile($"@Rotation = select(and({many}), 1.0, 0.0);", "k", KernelStage.Update);
        Require(kernel.Nodes.Single(node => node.Op == GpuOp.And).Inputs.Count == 16, "and(...) takes 16 arguments in kernel text.");
        var text = GpuDsl.Emit(kernel).Text;
        Require(GpuDsl.Emit(GpuDsl.Compile(text, "k", KernelStage.Update)).Text == text, "The text of a kernel with And reads back.");
    }

    internal static GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value))).ToArray());
    }

    internal static GraphNodeKind Kind(string name) => GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == name).Kind;

    internal static void Require(bool condition, string message)
    { if (!condition) throw new InvalidOperationException(message); }

    /// <summary>
    /// #359: one function has one name. The nodes a GPU Render Graph turns into one operator ("renderNodes" in
    /// operators.json) are the same function as that operator; the names may differ only where it is written here.
    /// </summary>
    private static void VerifyBothLists()
    {
        // The CPU node has a definition per width; an author sees one name.
        static string Family(string name) => name.IndexOf("Vector", StringComparison.Ordinal) is var at && at > 0 ? name[..at].TrimEnd() : name;
        var differences = GpuOperationRegistry.RenderNodes()
            .Where(item => GpuOperationRegistry.Operations.ContainsKey(item.Op) && GraphNodeDefinition.Find(new(item.Node)) is { } node && !IsInternal(node))
            .Select(item => (Node: Family(GraphNodeDefinition.Find(new(item.Node))!.Name), Operator: GpuOperationRegistry.Operations[item.Op].DisplayName))
            .Where(item => item.Node != item.Operator).Select(item => $"{item.Node} = {item.Operator}").Distinct().Order(StringComparer.Ordinal).ToArray();
        Require(differences.SequenceEqual(KnownDifferences.Order(StringComparer.Ordinal)),
            "One function has two names on CPU and GPU. Give the new one the name of the old one, or write it in KnownDifferences: " + string.Join("; ", differences.Except(KnownDifferences)) +
            " | no longer different: " + string.Join("; ", KnownDifferences.Except(differences)));
    }

    private static bool IsInternal(GraphNodeDefinition node) => node.IsInternalRuntime || node.TypeName.StartsWith("Matrix", StringComparison.Ordinal);

    // The names that differed before #359, and ATan2, whose one formula on the GPU is the fast one (#361). (Greater Than and Less Than of a kernel are the CPU node Compare; no Render Graph has Compare.)
    private static readonly string[] KnownDifferences =
        ["ATan2 = FAtan2", "Divide = Div", "Fraction = Frac", "Mad = Multiply, then Add", "Modulo = Mod", "Multiply = Mul", "Subtract = Sub"];
}
