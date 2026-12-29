namespace LiberaFx.Converter.Gpu;

/// <summary>When a lowering handler runs; the converter's own steps stay between the stages (GpuCompiler.Lower).</summary>
internal enum GpuLoweringStage
{
    /// <summary>First: the operators that take a Matrix (GpuMatrixLowering), then the emitter shapes.</summary>
    Early,
    /// <summary>After the Spawn shape, before constraints and the Orientation default.</summary>
    Normal,
    /// <summary>Last.</summary>
    Late
}

/// <summary>
/// #321: replaces the nodes of some operators by nodes of other operators, before packets. A handler keeps nothing
/// between calls. It names operators and wires them; it never computes a value.
/// </summary>
internal interface IGpuLoweringHandler
{
    /// <summary>All nodes of the handler's operators in one kernel, in the kernel's order, with unconnected inputs filled.</summary>
    void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes);
}

/// <summary>The kernel a lowering handler writes into: every node but the ones it replaces.</summary>
internal sealed class GpuKernelBuilder
{
    private readonly string _prefix;
    private readonly KernelGraph _kernel;
    private readonly HashSet<string> _used;
    private Dictionary<string, string[]>? _matrixRows;
    private Dictionary<string, string>? _replacements;
    private int _next;
    /// <summary>The ids of <see cref="Nodes"/>.</summary>
    private readonly HashSet<string> _present;
    private readonly int _kept;
    public List<GpuNode> Nodes { get; }
    public string KernelId => _kernel.Id;

    /// <param name="prefix">Starts each generated id. Instructions are ordered by node id, so the prefix and the order of
    /// the calls decide the converted bytes.</param>
    public GpuKernelBuilder(KernelGraph kernel, string prefix, IEnumerable<GpuNode>? nodes = null)
    {
        _prefix = prefix;
        _kernel = kernel;
        _used = kernel.Nodes.Select(node => node.Id).Concat(kernel.Writes.Select(write => write.Id)).ToHashSet(StringComparer.Ordinal);
        Nodes = (nodes ?? kernel.Nodes).ToList();
        _present = Nodes.Select(node => node.Id).ToHashSet(StringComparer.Ordinal);
        _kept = Nodes.Count;
    }

    public string Id()
    {
        string value;
        do value = $"{_prefix}{_next++}";
        while (!_used.Add(value));
        return value;
    }

    public string Add(GpuNode node)
    {
        if (!_present.Add(node.Id)) throw Mistake(node, "adds a second node with this id");
        Nodes.Add(node);
        return node.Id;
    }

    /// <summary>Another node takes a replaced node's place under its own id: every reader of the old id reads the new one.</summary>
    public void Replace(string id, string by) => (_replacements ??= new(StringComparer.Ordinal)).Add(id, by);

    /// <summary>What stands for the replaced nodes that no node of their own id replaces.</summary>
    public IReadOnlyDictionary<string, string>? Replacements => _replacements;

    /// <summary>The kernel with what the handler made. Refuses a wire to nothing, and a replaced node that nothing stands for.</summary>
    public KernelGraph Build(IReadOnlyList<GpuNode>? replaced = null)
    {
        for (var i = _kept; i < Nodes.Count; i++)
            foreach (var input in Nodes[i].Inputs)
                if (!Stands(input)) throw Mistake(Nodes[i], $"wires an input to '{input}', which is not a node of the kernel");
        foreach (var node in replaced ?? [])
            if (!Stands(node.Id)) throw Mistake(node, "leaves it without a replacement");
        if (_replacements is not { } by) return _kernel with { Nodes = Nodes };
        return _kernel with
        {
            Nodes = Nodes.Select(node => node.Inputs.Any(by.ContainsKey)
                ? node with { Inputs = node.Inputs.Select(id => by.GetValueOrDefault(id, id)).ToList() } : node).ToList(),
            Writes = _kernel.Writes.Select(write => by.TryGetValue(write.Value, out var value) ? write with { Value = value } : write).ToList()
        };
    }

    private bool Stands(string id) =>
        _present.Contains(id) || _replacements is { } by && by.TryGetValue(id, out var other) && _present.Contains(other);

    /// <summary>A handler's own mistake, not the author's: names the operator, so that its pack can be found.</summary>
    private GpuValidationException Mistake(GpuNode node, string what) =>
        new([new("Lowering", $"The lowering that starts its ids with '{_prefix}' {what} ({node.Op}).", _kernel.Id, node.Id)]);

    /// <summary>Adds a node. The last one of a replaced node takes over its id, so its readers need no rewiring.</summary>
    public string Add(GpuOp op, GpuType type, string[] inputs, string? id = null, int? component = null) =>
        Add(new GpuNode { Id = id ?? Id(), Op = op, Type = type, Inputs = inputs.ToList(), ComponentIndex = component });

    public string Constant(GpuType type, params double[] value) =>
        Add(new GpuNode { Id = Id(), Op = GpuOp.Constant, Type = type, Value = value.ToList() });
    public string Constant(double value, string? id = null) =>
        Add(new GpuNode { Id = id ?? Id(), Op = GpuOp.Constant, Type = GpuType.Float, Value = [value] });

    public string Uniform(string name, GpuType type) =>
        Add(new GpuNode { Id = Id(), Op = GpuOp.ReadUniform, Type = type, Uniform = name });
    /// <summary>The kernel's own read of a uniform, if it has one.</summary>
    public string? FindUniform(string name) => Nodes.FirstOrDefault(node => node.Op == GpuOp.ReadUniform && node.Uniform == name)?.Id;

    /// <summary>
    /// #182: the four Float4 rows of a Matrix value: row uniforms, constants, or the rows of a reroute's source. Each
    /// Matrix makes its rows once.
    /// </summary>
    public string[] MatrixRows(string id)
    {
        _matrixRows ??= new(StringComparer.Ordinal);
        if (_matrixRows.TryGetValue(id, out var known)) return known;
        if (_kernel.Nodes.FirstOrDefault(node => node.Id == id) is not { Type: GpuType.Matrix } node)
            throw new GpuValidationException([new("MatrixInput", "A Matrix input reads a value that is not a Matrix.", _kernel.Id, id)]);
        var rows = node.Op switch
        {
            GpuOp.ReadUniform when node.Uniform is { } uniform && ParticleAbi.MatrixRows.TryGetValue(uniform, out var names) =>
                names.Select(name => Add(new GpuNode { Id = Id(), Op = GpuOp.ReadUniform, Type = GpuType.Float4, Uniform = name,
                    SourceSpan = node.SourceSpan, Owner = node.Owner })).ToArray(),
            GpuOp.Constant when node.Value.Count == 16 => Enumerable.Range(0, 4).Select(row => Add(new GpuNode
            {
                Id = Id(), Op = GpuOp.Constant, Type = GpuType.Float4, Value = node.Value.Skip(row * 4).Take(4).ToList(),
                SourceSpan = node.SourceSpan, Owner = node.Owner
            })).ToArray(),
            GpuOp.Reroute when node.Inputs.Count == 1 => MatrixRows(node.Inputs[0]),
            _ => throw new GpuValidationException([new("MatrixInput",
                "A GPU Matrix comes from an emitter matrix input, a reroute or an unconnected (identity) input.", _kernel.Id, id)])
        };
        return _matrixRows[id] = rows;
    }

    /// <summary>The type of a value of the kernel as it was, or of a node made since.</summary>
    public GpuType Type(string id) => (_kernel.Nodes.FirstOrDefault(node => node.Id == id) ?? Nodes.First(node => node.Id == id)).Type;

    public string Float(GpuOp op, params string[] inputs) => Add(op, GpuType.Float, inputs);
    public string Vector(GpuOp op, params string[] inputs) => Add(op, GpuType.Float3, inputs);
    public string Less(string a, string b) => Add(GpuOp.LessThan, GpuType.Bool, [a, b]);
    public string Component(string vector, int index) => Add(GpuOp.Component, GpuType.Float, [vector], component: index);
}

/// <summary>
/// #321: the one place that runs the lowering handlers. Within a stage they run in the order the packs registered them
/// (<see cref="GpuNodePacks"/>).
/// </summary>
internal static class GpuLowering
{
    public static GpuProgram Run(GpuProgram program, GpuLoweringStage stage)
    {
        foreach (var registration in GpuNodePacks.Table.Lowerings)
            if (registration.Stage == stage)
                program = Run(program, registration);
        return program;
    }

    /// <summary>The handler of one operator (and of the operators registered with it) alone.</summary>
    public static GpuProgram Run(GpuProgram program, GpuOp op) => Run(program, Of(op));
    public static KernelGraph Run(KernelGraph kernel, GpuOp op) => Run(kernel, Of(op));

    private static GpuLoweringRegistration Of(GpuOp op) => GpuNodePacks.Table.Lowerings.First(registration => registration.Operators.Contains(op));

    private static GpuProgram Run(GpuProgram program, GpuLoweringRegistration registration) =>
        program.Kernels.Any(kernel => Uses(kernel, registration))
            ? program with { Kernels = program.Kernels.Select(kernel => Run(kernel, registration)).ToList() }
            : program;

    private static bool Uses(KernelGraph kernel, GpuLoweringRegistration registration) =>
        kernel.Nodes.Any(node => registration.Operators.Contains(node.Op));

    internal static KernelGraph Run(KernelGraph kernel, GpuLoweringRegistration registration)
    {
        if (!Uses(kernel, registration)) return kernel;
        KernelGraph Lower(KernelGraph own) => Run(own, registration);
        // Unconnected inputs become their inline constants first, as the register compiler would.
        if (kernel.Nodes.Any(node => node.Inputs.Count > 0 && registration.Operators.Contains(node.Op)))
            kernel = GpuCompiler.MaterializeUnconnectedDefaults(kernel);
        var replaced = kernel.Nodes.Where(node => registration.Operators.Contains(node.Op)).ToArray();
        var builder = new GpuKernelBuilder(kernel, registration.IdPrefix, kernel.Nodes.Where(node => !registration.Operators.Contains(node.Op)));
        registration.Handler.Lower(builder, replaced);
        return GpuOwners.Assign(kernel, builder.Build(replaced), registration.IdPrefix, builder.Replacements, Lower);
    }
}
