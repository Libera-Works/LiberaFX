namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #323: an operator of a project's pack is a formula over its inputs (docs/design/node-pack-contract.md, section 1.1), read by the parser of
/// the kernel text (<see cref="GpuDsl"/>). Here it is checked when the pack is read, and put in place of the operator's nodes.
/// </summary>
internal static class NodePackFormula
{
    public const int MaximumInputs = 5;
    /// <summary>What one formula can grow to, with the operators it calls. Two calls in each of many operators double it every time.</summary>
    public const int MaximumNodes = 256;
    /// <summary>Operators that only call each other add no node, but their work doubles too.</summary>
    public const int MaximumSteps = 4096;
    public const int MaximumLength = 4096;

    /// <summary>Names that mean something else in a formula.</summary>
    public static bool IsReservedInput(string id) => id is "true" or "false" or "let";
    public static bool IsFunction(string id) => id is "float2" or "float3" or "float4" or "matrix" or "param" ||
        GpuOperationRegistry.Operations.Values.Any(operation => operation.DslName == id);

    /// <summary>The result type that a policy fixes; the others follow from the inputs.</summary>
    public static GpuType? ResultType(TypePolicy policy) => policy switch
    {
        TypePolicy.Length or TypePolicy.Dot or TypePolicy.Distance => GpuType.Float,
        TypePolicy.Cross => GpuType.Float3,
        TypePolicy.ScalarComparison => GpuType.Bool,
        _ => null
    };

    /// <summary>Whether the inputs alone decide the value: no setting, resource, particle or time.</summary>
    public static bool FollowsInputs(GpuOperationDescriptor operation) => operation.Op != GpuOp.FCurve && operation.Policy is
        TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast or TypePolicy.FloatUnary or TypePolicy.NumericUnary or TypePolicy.VectorUnary or
        TypePolicy.Length or TypePolicy.Compose or TypePolicy.Select or TypePolicy.Random or TypePolicy.RandomInteger or TypePolicy.Dot or TypePolicy.Cross or TypePolicy.Distance or
        TypePolicy.Remap or TypePolicy.GradientNoise or TypePolicy.FractalNoise or TypePolicy.ScalarComparison or TypePolicy.Logic or TypePolicy.Choose;

    /// <summary>The types an operator can have. Throws InvalidDataException when its inputs do not fit its policy.</summary>
    public static GpuType[] CheckTypes(NodePackOperator item, string where)
    {
        var types = Enum.GetValues<GpuType>().Where(type => type is not (GpuType.Quaternion or GpuType.Matrix)).ToArray();
        return types.Any(type => GpuOperationRegistry.TypesMatch(item.Descriptor, type,
                [.. GpuOperationRegistry.GetDefaultInputs(item.Descriptor, type).Select(input => input.DefaultType)])) ? types
            : throw new InvalidDataException($"{where}: the types of the inputs do not fit \"typePolicy\" {item.Descriptor.Policy}.");
    }

    /// <summary>Tries the formula with every combination of types the operator's policy allows. Throws InvalidDataException.</summary>
    public static void Check(NodePackOperator item, IReadOnlyDictionary<string, NodePackOperator> pack, string where)
    {
        var types = CheckTypes(item, where);
        var tried = 0;
        var failed = new List<(GpuDiagnostic Problem, string With)>();
        for (var count = item.Descriptor.MinInputs; count <= item.Descriptor.MaxInputs; count++)
            foreach (var result in types)
                foreach (var inputs in Combinations(Candidates(item.Descriptor.Policy, types, result), count))
                    if (GpuOperationRegistry.TypesMatch(item.Descriptor, result, inputs))
                    {
                        tried++;
                        if (Try(item, pack, where, result, inputs) is { } problem) failed.Add(problem);
                        else if (failed.Count > 0) break;
                    }
        if (failed.Count == 0) return;
        // The types are worth naming only when they decide: a misspelled name is wrong with all of them.
        var always = tried == failed.Count && failed.TrueForAll(other => other.Problem == failed[0].Problem);
        throw new InvalidDataException(Message(where, item.Graph, failed[0].Problem, always ? "" : failed[0].With));
    }

    private static (GpuDiagnostic Problem, string With)? Try(NodePackOperator item, IReadOnlyDictionary<string, NodePackOperator> pack, string where, GpuType result, GpuType[] inputs)
    {
        var values = inputs.Select((type, index) => new GpuNode
        {
            Id = $"input_{index}", Op = GpuOp.Constant, Type = type, Value = [.. new double[GpuOperationRegistry.Components(type)]]
        }).ToArray();
        var with = $" (with {string.Join(", ", inputs.Select((type, index) => $"{item.Descriptor.Inputs[index].Id} = {type}"))})";
        try
        {
            var next = 0;
            var (nodes, last) = GpuDsl.LowerFormula(item, pack, values, result, () => $"node_{next++}");
            if (last.Type != result)
            {
                var hint = item.Descriptor.Policy == TypePolicy.ArithmeticBroadcast ? " FloatBroadcast leaves Int and UInt out." : "";
                throw new InvalidDataException($"{where}: the formula gives {last.Type}, but \"typePolicy\" {item.Descriptor.Policy} says {result}{with}.{hint}");
            }
            var program = new GpuProgram
            {
                Id = "__formula_program", Flow = [new() { Id = "__formula_flow", Kind = FlowKind.Update, Kernel = "__formula" }],
                Kernels = [new() { Id = "__formula", Stage = KernelStage.Update, Nodes = [.. values, .. nodes] }]
            };
            if (GpuCompiler.Validate(program) is { Count: > 0 } problems) throw new GpuValidationException([problems[0]]);
            if (item.Cpu == NodePackCpu.Graph && NodePackCpu.Carries(result) && inputs.All(NodePackCpu.Carries)) NodePackCpu.Require(values, nodes);
            return null;
        }
        catch (GpuValidationException error)
        {
            // Float literals do not mix with integers: say with which types it happened, unless no type could help.
            var hint = item.Descriptor.Policy == TypePolicy.ArithmeticBroadcast && inputs.Any(type => type is GpuType.Int or GpuType.UInt)
                ? " Numbers are Float; FloatBroadcast leaves Int and UInt out." : "";
            return (error.Diagnostics[0], with + "." + hint);
        }
    }

    /// <summary>The types worth trying: five inputs of seven types would be 16,807 combinations, of which nearly none fits.</summary>
    private static GpuType[] Candidates(TypePolicy policy, GpuType[] all, GpuType result) => policy switch
    {
        TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast => result == GpuType.Float ? [result] : [GpuType.Float, result],
        TypePolicy.Compose or TypePolicy.ScalarComparison => [GpuType.Float],
        _ => all
    };

    private static IEnumerable<GpuType[]> Combinations(GpuType[] types, int count)
    {
        var total = (int)Math.Pow(types.Length, count);
        for (var number = 0; number < total; number++)
        {
            var result = new GpuType[count];
            for (int index = 0, rest = number; index < count; index++, rest /= types.Length) result[index] = types[rest % types.Length];
            yield return result;
        }
    }

    /// <summary>The place inside the formula, the line it is on and a mark under it.</summary>
    public static string Message(string where, string text, GpuDiagnostic problem, string after = "")
    {
        var start = Math.Clamp(problem.Span?.Start ?? 0, 0, text.Length);
        var lineStart = start == 0 ? 0 : text.LastIndexOf('\n', start - 1) + 1;
        var lineEnd = text.IndexOf('\n', start);
        var line = text[lineStart..(lineEnd < 0 ? text.Length : lineEnd)].TrimEnd('\r');
        int number = text[..lineStart].Count(c => c == '\n') + 1, column = start - lineStart;
        // A long line: the part around the place.
        var from = Math.Max(0, column - 60);
        var part = line.Length - from > 120 ? line.Substring(from, 120) : line[from..];
        var mark = new string([.. part.Take(column - from).Select(c => c == '\t' ? '\t' : ' ')]);
        return $"{where}, graph, line {number}, column {column + 1}: {problem.Message.TrimEnd('.')}{(after.Length > 0 ? after : problem.Message.EndsWith('?') ? "" : ".")}\n  {part}\n  {mark}^";
    }

    /// <summary>Replaces the nodes of the project's operators by what their DLL or their formula makes, before every other step of the converter.</summary>
    public static GpuProgram Expand(GpuProgram program) =>
        GpuOperatorNames.AnyFromPacks ? program with { Kernels = [.. Expand(program.Kernels, program.Attributes)] } : program;

    /// <summary>#328: the same for the kernel of a Render Graph.</summary>
    public static KernelGraph Expand(KernelGraph kernel, IReadOnlyList<AttributeDeclaration> attributes) => GpuOperatorNames.AnyFromPacks ? Expand([kernel], attributes)[0] : kernel;

    private static IReadOnlyList<KernelGraph> Expand(IReadOnlyList<KernelGraph> kernels, IReadOnlyList<AttributeDeclaration> attributes)
    {
        kernels = NodePackCode.Expand(kernels, attributes, Used(kernels));
        // Looked up again: a handler may have added nodes of its pack's formulas.
        foreach (var op in Used(kernels).Where(op => op.Operator is { Lsl: null, Handler: false }).OrderBy(item => item.Operator.Descriptor.FullName, StringComparer.Ordinal).ToArray())
        {
            var registration = new GpuLoweringRegistration(GpuLoweringStage.Early, Prefix(op.Operator.Descriptor.FullName), new Handler(op), [op.Operator.Descriptor.Op]);
            kernels = kernels.Select(kernel => GpuLowering.Run(kernel, registration)).ToList();
        }
        return kernels;
    }

    private static IEnumerable<UsableOperator> Used(IReadOnlyList<KernelGraph> kernels) => kernels.SelectMany(kernel => kernel.Nodes).Select(node => node.Op).Distinct()
        .Select(ProjectNodePacks.Operator).OfType<UsableOperator>();

    // The order of the ids is the order of the instructions: the name alone decides it, so another pack changes no effect's bytes.
    // An id has at most 128 characters.
    internal static string Prefix(string fullName) =>
        fullName.Length <= 100 ? $"__pack_{fullName}_" : $"__pack_{fullName[..80]}_{GpuHash.Of(fullName)[..16]}_";

    private sealed class Handler(UsableOperator op) : IGpuLoweringHandler
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
        {
            var results = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (var node in nodes)
            {
                // Only id and type of a wire's source are used. Another node of this operator is replaced below.
                var inputs = node.Inputs.Select(id => kernel.Nodes.FirstOrDefault(source => source.Id == id) ?? nodes.First(source => source.Id == id)).ToArray();
                try
                {
                    var (added, last) = GpuDsl.LowerFormula(op.Operator, op.Pack, inputs, node.Type, kernel.Id);
                    if (last.Type != node.Type) throw new GpuValidationException([new("Formula", $"The formula gives {last.Type}, but the node is {node.Type}.")]);
                    foreach (var item in added) kernel.Add(item with { SourceSpan = node.SourceSpan });
                    if (kernel.Nodes.Count > new GpuLimits().MaxNodesPerKernel)
                        throw new GpuValidationException([new("Limit", "The kernel has too many nodes with the formula of this operator in it.")]);
                    results[node.Id] = last.Id;
                }
                catch (GpuValidationException error)
                { throw new GpuValidationException([new(error.Diagnostics[0].Code, $"{op.Operator.Descriptor.FullName}: {error.Diagnostics[0].Message}", kernel.KernelId, node.Id)]); }
            }
            // A formula can be one input as it is, and that input another replaced node.
            foreach (var id in results.Keys)
            {
                var by = results[id];
                while (results.TryGetValue(by, out var next)) by = next;
                kernel.Replace(id, by);
            }
        }
    }
}
