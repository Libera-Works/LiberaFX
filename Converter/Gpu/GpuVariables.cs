using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #359 variables of an Update kernel (docs/design/variables.md), the same cards as on the CPU: a particle remembers a value from
/// step to step, and only its kernel can read and set it. A variable that is set and read becomes a hidden attribute that Spawn
/// starts; a Set writes "condition ? value : the value so far". Kernels read attributes as they were at the start of the step, so a
/// Read gives that value here as on the CPU. This runs before every other lowering.
/// </summary>
public static class GpuVariables
{
    internal const string IdPrefix = "__gpuVariable_";
    private const string AttributePrefix = "__variable";

    public static bool Is(GpuOp op) => op is GpuOp.Variable or GpuOp.ReadVariable or GpuOp.SetVariable;
    public static bool IsType(GpuType type) => type is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4 or GpuType.Bool;

    /// <summary>Whether nothing may read the node: a Variable and a Set Variable have no output.</summary>
    public static bool HasNoOutput(GpuOp op) => op is GpuOp.Variable or GpuOp.SetVariable;

    /// <summary>Whether a variable needs a place in every particle: something sets it and something reads it.</summary>
    public static bool NeedsMemory(KernelGraph kernel, string? name) =>
        kernel.Nodes.Any(node => node.Op == GpuOp.SetVariable && node.Attribute == name) &&
        kernel.Nodes.Any(node => node.Op == GpuOp.ReadVariable && node.Attribute == name &&
            (kernel.Nodes.Any(reader => reader.Inputs.Contains(node.Id)) || kernel.Writes.Any(write => write.Value == node.Id)));

    internal static void Validate(KernelGraph kernel, GpuProgram program, List<GpuDiagnostic> diagnostics)
    {
        if (kernel.Nodes?.Any(node => node is not null && Is(node.Op)) != true) return;
        var nodes = kernel.Nodes.Where(node => node is not null).ToArray();
        void Error(GpuNode node, string code, string message) => diagnostics.Add(new(code, message, kernel.Id, node.Id, null, node.SourceSpan));
        var declared = new Dictionary<string, GpuNode>(StringComparer.Ordinal);
        var set = new HashSet<string>(StringComparer.Ordinal);
        foreach (var node in nodes.Where(node => Is(node.Op)))
            if (kernel.Stage != KernelStage.Update)
            {
                Error(node, "VariableStage", "A Variable belongs in the Update kernel of a GPU particle: Spawn runs once, so there is no later step to " +
                    "remember for. To pass a value from Spawn to another place, use an attribute.");
                return;
            }
        foreach (var node in nodes.Where(node => node.Op == GpuOp.Variable))
        {
            if (string.IsNullOrWhiteSpace(node.Attribute)) Error(node, "VariableName", "A Variable needs a name.");
            else if (!declared.TryAdd(node.Attribute, node))
                Error(node, "VariableName", $"Two Variable cards of one kernel are named '{node.Attribute}'. Give one another name.");
            if (node.Value?.Count != GpuOperationRegistry.Width(node.Type) || node.Value.Any(value => !float.IsFinite((float)value)) ||
                node.Type == GpuType.Bool && node.Value[0] is not (0 or 1))
                Error(node, "VariableInitial", $"The initial value of the variable '{node.Attribute}' does not fit its type.");
        }
        foreach (var node in nodes.Where(node => node.Op is GpuOp.ReadVariable or GpuOp.SetVariable))
        {
            var card = GpuOperationRegistry.Operations[node.Op].DisplayName;
            if (string.IsNullOrWhiteSpace(node.Attribute))
                Error(node, "VariableName", $"'{card}' names no variable. Choose one of the Variable cards of its kernel.");
            else if (!declared.TryGetValue(node.Attribute, out var variable))
                Error(node, "UndefinedVariable", program.Kernels.Any(other => other?.Nodes?.Any(item => item is { Op: GpuOp.Variable } && item.Attribute == node.Attribute) == true)
                    ? $"The variable '{node.Attribute}' belongs to another kernel. To read a value in another place, use an attribute."
                    : $"There is no variable '{node.Attribute}' in this kernel. Add a Variable card with that name.");
            else if (variable.Type != node.Type)
                Error(node, "VariableType", $"The variable '{node.Attribute}' is {variable.Type}, but '{card}' was made for {node.Type}. Choose the variable again.");
            else if (node.Op == GpuOp.SetVariable && !set.Add(node.Attribute))
                Error(node, "VariableSetTwice", $"Two Set Variable of this kernel set '{node.Attribute}'. A kernel has no order in which one of them would be " +
                    "the later one: choose the value with a Select and set it once.");
        }
        var silent = nodes.Where(node => HasNoOutput(node.Op)).Select(node => node.Id).ToHashSet(StringComparer.Ordinal);
        foreach (var node in nodes.Where(node => node.Inputs?.Any(silent.Contains) == true))
            Error(node, "VariableOutput", "A Variable and a Set Variable have no output. Read the value with Read Variable.");
        foreach (var write in kernel.Writes?.Where(write => write is not null && write.Value is not null && silent.Contains(write.Value)) ?? [])
            diagnostics.Add(new("VariableOutput", "A Variable and a Set Variable have no output. Read the value with Read Variable.", kernel.Id, write.Id, "value", write.SourceSpan));
    }

    internal static GpuProgram Lower(GpuProgram program)
    {
        if (!program.Kernels.Any(kernel => kernel.Nodes.Any(node => Is(node.Op)))) return program;
        var attributes = program.Attributes.ToList();
        var starts = new List<(AttributeDeclaration Attribute, GpuNode Variable)>();
        var kernels = program.Kernels.Select(kernel => kernel.Nodes.Any(node => Is(node.Op))
            ? Lower(GpuCompiler.MaterializeUnconnectedDefaults(kernel), attributes, starts) : kernel).ToList();
        // A new particle's named attributes are 0 already.
        starts.RemoveAll(start => start.Variable.Value.All(value => value == 0));
        if (starts.Count > 0)
        {
            var spawn = program.Flow.FirstOrDefault(step => step.Kind == FlowKind.Spawn)?.Kernel;
            var index = kernels.FindIndex(kernel => kernel.Id == spawn);
            if (index < 0)
                throw new GpuValidationException([new("VariableInitial", "A Variable gets its initial value when a particle is born, and this GPU Particle has no " +
                    "Spawn step.", program.Kernels.First(kernel => kernel.Nodes.Contains(starts[0].Variable)).Id, starts[0].Variable.Id)]);
            var builder = new GpuKernelBuilder(kernels[index], IdPrefix);
            var writes = starts.Select(start => new AttributeWrite($"{IdPrefix}start_{start.Attribute.Id}", start.Attribute.Id,
                builder.Add(new GpuNode { Id = builder.Id(), Op = GpuOp.Constant, Type = start.Variable.Type, Value = [.. start.Variable.Value], Owner = start.Variable.Owner }))
                { Owner = start.Variable.Owner }).ToArray();
            var built = builder.Build();
            kernels[index] = built with { Writes = [.. built.Writes, .. writes] };
        }
        return program with { Attributes = attributes, Kernels = kernels };
    }

    private static KernelGraph Lower(KernelGraph kernel, List<AttributeDeclaration> attributes, List<(AttributeDeclaration, GpuNode)> starts)
    {
        var builder = new GpuKernelBuilder(kernel, IdPrefix, kernel.Nodes.Where(node => !Is(node.Op)));
        var writes = kernel.Writes.ToList();
        foreach (var variable in kernel.Nodes.Where(node => node.Op == GpuOp.Variable).OrderBy(node => node.Attribute, StringComparer.Ordinal))
        {
            var reads = kernel.Nodes.Where(node => node.Op == GpuOp.ReadVariable && node.Attribute == variable.Attribute).ToArray();
            // One that starts at 0 needs no instruction in Spawn; any other one gets its two there.
            if (variable.Owner is { } card) card.Lowered = reads.Length > 0 ? IrNodeState.Constant : IrNodeState.Unread;
            if (!NeedsMemory(kernel, variable.Attribute))
            {
                foreach (var unread in kernel.Nodes.Where(node => node.Op == GpuOp.SetVariable && node.Attribute == variable.Attribute))
                    if (unread.Owner is { } nobody) nobody.Lowered = IrNodeState.Unread;
                foreach (var read in reads)
                    builder.Add(new GpuNode { Id = read.Id, Op = GpuOp.Constant, Type = read.Type, Value = variable.Value, SourceSpan = read.SourceSpan });
                continue;
            }
            var number = 0;
            while (attributes.Any(item => item.Id == AttributePrefix + number)) number++;
            var attribute = new AttributeDeclaration(AttributePrefix + number, variable.Type);
            attributes.Add(attribute);
            starts.Add((attribute, variable));
            foreach (var read in reads)
                builder.Add(new GpuNode { Id = read.Id, Op = GpuOp.ReadAttribute, Type = read.Type, Attribute = attribute.Id, SourceSpan = read.SourceSpan });
            var set = kernel.Nodes.Single(node => node.Op == GpuOp.SetVariable && node.Attribute == variable.Attribute);
            var always = kernel.Nodes.FirstOrDefault(node => node.Id == set.Inputs[0]) is { Op: GpuOp.Constant, Value: [1] };
            writes.Add(new(set.Id, attribute.Id, always ? set.Inputs[1] :
                builder.Add(new GpuNode { Id = builder.Id(), Op = GpuOp.Select, Type = set.Type, Inputs = [set.Inputs[0], set.Inputs[1], reads[0].Id], Owner = set.Owner }),
                set.SourceSpan) { Owner = set.Owner });
        }
        return builder.Build() with { Writes = writes };
    }

    /// <summary>The settings of the three. Their nodes are gone before the handlers run (<see cref="GpuVariables.Lower(GpuProgram)"/>).</summary>
    internal sealed class Handler : IGpuLoweringHandler, IGpuOperatorChecks
    {
        public GpuNodePayload Payload(GpuOp op) => new(Values: op == GpuOp.Variable ? -1 : 0, Attribute: true);
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes) { }
    }
}
