namespace LiberaFx.Converter.Gpu;

/// <summary>#328: a node of the project that is one operator of a pack, which <paramref name="File"/> says.</summary>
public sealed class PackNodeLink
{
    private readonly UsableOperator _operator;
    internal PackNodeLink(UsableOperator item, NodePackNode node, string file) => (_operator, Node, File) = (item, node, file);

    public NodePackOperator Operator => _operator.Operator;
    public NodePackNode Node { get; }
    public string File { get; }
    public string Name => Operator.Descriptor.FullName;
    /// <summary>The CPU plays the operator's formula.</summary>
    public bool IsFormulaOnCpu => Operator.Cpu == NodePackCpu.Graph;

    /// <summary>The type the operator gives for these inputs; null when it does not take them.</summary>
    public GpuType? Result(IReadOnlyList<GpuType> inputs) =>
        GpuOperationRegistry.TryInferType(Operator.Descriptor, inputs, out var type) ? type : null;

    /// <summary>The formula over <paramref name="inputs"/> (their id and type), as nodes in the order they are needed, and its result.</summary>
    public (IReadOnlyList<GpuNode> Nodes, GpuNode Result) Formula(IReadOnlyList<GpuNode> inputs, GpuType result, Func<string> nextId)
    {
        var (nodes, last) = GpuDsl.LowerFormula(Operator, _operator.Pack, inputs, result, nextId);
        if (IsFormulaOnCpu) NodePackCpu.Require(inputs, nodes);
        return (nodes, last);
    }
}

/// <summary>
/// #328: the CPU version of a pack's operator (docs/design/node-pack-contract.md, section 1.2). <c>"cpu"</c> is <see cref="Graph"/>, the
/// type id of a custom node in C++, or missing: only the GPU has the operator. This side reads the field and says which formulas the CPU can
/// play; PackNodeLowering makes the nodes.
/// </summary>
internal static class NodePackCpu
{
    /// <summary>The operator's own formula, made of LIBERA FX's nodes.</summary>
    public const string Graph = "graph";
    /// <summary>A node carries numbers as float: above this, not every whole number is one.</summary>
    public const double LargestWhole = 16777216;

    /// <summary>The values a node of a CPU graph can hand to an operator.</summary>
    public static bool Carries(GpuType type) => type is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4;

    /// <summary>Checks the fields as they are written. <paramref name="notFormula"/>: what the operator is instead of a formula. Throws InvalidDataException.</summary>
    public static void Require(string? cpu, string? notFormula, IReadOnlyList<NodePackNode> nodes, string where)
    {
        if (cpu is null) return;
        if (cpu != Graph && !Guid.TryParseExact(cpu, "D", out _))
            throw new InvalidDataException($"{where}: \"cpu\" '{cpu}' is neither \"{Graph}\" nor the \"typeId\" of a custom node.");
        if (cpu == Graph && notFormula is not null)
            throw new InvalidDataException($"{where}: \"cpu\": \"{Graph}\" plays the formula, but this operator {notFormula}. Write its C++ version as a custom node and give that node's \"typeId\", or leave \"cpu\" out: only the GPU has it then.");
        if (cpu != Graph && nodes.Count == 0)
            throw new InvalidDataException($"{where}: \"cpu\" needs \"renderNodes\": the C++ version is a custom node, so the operator needs that node's definition file and names it there.");
    }

    /// <summary>
    /// Refuses a formula (the nodes made for <paramref name="inputs"/>) that LIBERA FX's own nodes cannot compute with the GPU's value.
    /// Throws GpuValidationException.
    /// </summary>
    public static void Require(IReadOnlyList<GpuNode> inputs, IReadOnlyList<GpuNode> nodes)
    {
        // An input is never a number written in the formula.
        var byId = inputs.Select(input => input with { Op = GpuOp.Reroute }).Concat(nodes).ToDictionary(node => node.Id, StringComparer.Ordinal);
        foreach (var node in nodes)
            if (Problem(node, [.. node.Inputs.Select(id => byId[id])]) is { } problem)
                throw new GpuValidationException([new("Formula", $"\"cpu\": \"{Graph}\": {problem}", Span: node.SourceSpan)]);
    }

    private static string? Problem(GpuNode node, GpuNode[] inputs)
    {
        if (node.Op == GpuOp.Constant)
            return node.Value.Any(value => Math.Abs(value) > (node.Type is GpuType.Int or GpuType.UInt ? LargestWhole : float.MaxValue))
                ? $"a node of a CPU graph cannot hold the number exactly (whole numbers go to {LargestWhole})." : null;
        var name = GpuOperationRegistry.Operations[node.Op].DslName;
        if (node.Op is GpuOp.GradientNoise3D or GpuOp.Fbm or GpuOp.Turbulence or GpuOp.CurlNoise)
            return inputs.Skip(1).Any(input => input.Type is GpuType.Int or GpuType.UInt && input.Op != GpuOp.Constant)
                ? $"the seed and the octaves of '{name}' must be numbers written in the formula." : null;
        if (node.Op == GpuOp.Ease)
            return inputs[1].Op == GpuOp.Constant ? null : "the type of 'ease' must be a number written in the formula.";
        if (node.Type is GpuType.Int or GpuType.UInt || inputs.Any(input => input.Type is GpuType.Int or GpuType.UInt))
            return $"'{name}' works with whole numbers (Int, UInt) here, and the CPU's nodes have none. Write the numbers without i and u.";
        return node.Op is GpuOp.Add or GpuOp.Sub or GpuOp.Mul or GpuOp.Div or GpuOp.Min or GpuOp.Max or GpuOp.Clamp or GpuOp.Sin or GpuOp.Cos or
            GpuOp.Normalize or GpuOp.Length or GpuOp.Compose or GpuOp.Select or GpuOp.Component or GpuOp.Abs or GpuOp.Floor or GpuOp.Ceil or
            GpuOp.Round or GpuOp.Frac or GpuOp.Mod or GpuOp.Sign or GpuOp.Pow or GpuOp.Sqrt or GpuOp.Exp or GpuOp.Log or GpuOp.Lerp or
            GpuOp.Smoothstep or GpuOp.EaseSpeeds or GpuOp.Mad or GpuOp.Remap or GpuOp.Dot or GpuOp.Cross or GpuOp.Distance or GpuOp.Saturate or GpuOp.GreaterThan or
            GpuOp.LessThan or GpuOp.FSin or GpuOp.FCos or GpuOp.FTan or GpuOp.FExp or GpuOp.FLog or GpuOp.FAtan2 or GpuOp.FPow ? null
            : $"the CPU's nodes have no '{name}'.";
    }
}
