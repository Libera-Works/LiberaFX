namespace LiberaFx.Converter.Gpu;

/// <summary>#320: a node pack adds code for its operators (docs/design/node-pack-contract.md). An operator without any is a plain instruction.</summary>
internal interface IGpuNodePack
{
    /// <summary>Called once. Must not use an operator's descriptor: a conversion without GPU operators never builds them.</summary>
    void Register(IGpuPackRegistry registry);
}

/// <summary>Where a pack puts its handlers. One operator has at most one of each kind, and a pack names only its own operators.</summary>
internal interface IGpuPackRegistry
{
    /// <param name="idPrefix">Starts the id of each node the handler makes. It decides the order of the instructions.</param>
    /// <param name="operators">Operators whose nodes share generated ids or values are one registration.</param>
    void Lower(GpuLoweringStage stage, string idPrefix, IGpuLoweringHandler handler, params GpuOp[] operators);
    void Encode(IGpuInstructionHandler handler, params GpuOp[] operators);
}

internal sealed record GpuLoweringRegistration(GpuLoweringStage Stage, string IdPrefix, IGpuLoweringHandler Handler, IReadOnlyList<GpuOp> Operators);

/// <summary>The handlers of all packs by operator. A mistake of a pack is an error here, at start, and not in an effect.</summary>
internal sealed class GpuPackTable
{
    private readonly List<GpuLoweringRegistration> _lowerings = [];
    private readonly Dictionary<GpuOp, IGpuInstructionHandler> _instructions = [];
    private readonly Dictionary<GpuOp, IGpuOperatorChecks> _checks = [];

    /// <summary>In the order of the registrations.</summary>
    public IReadOnlyList<GpuLoweringRegistration> Lowerings => _lowerings;
    public IGpuInstructionHandler? Instruction(GpuOp op) => _instructions.GetValueOrDefault(op);
    public IGpuOperatorChecks? Checks(GpuOp op) => _checks.GetValueOrDefault(op);

    /// <param name="owns">Whether an operator is the pack's own.</param>
    public void Add(string packId, IGpuNodePack pack, Func<GpuOp, bool> owns) => pack.Register(new Registry(this, packId, owns));

    private sealed class Registry(GpuPackTable table, string packId, Func<GpuOp, bool> owns) : IGpuPackRegistry
    {
        public void Lower(GpuLoweringStage stage, string idPrefix, IGpuLoweringHandler handler, params GpuOp[] operators)
        {
            foreach (var op in operators)
                Own(op, handler, table._lowerings.Any(registration => registration.Operators.Contains(op)), "lowering");
            table._lowerings.Add(new(stage, idPrefix, handler, operators));
        }

        public void Encode(IGpuInstructionHandler handler, params GpuOp[] operators)
        {
            foreach (var op in operators)
            {
                Own(op, handler, table._instructions.ContainsKey(op), "instruction");
                table._instructions.Add(op, handler);
            }
        }

        private void Own(GpuOp op, object handler, bool taken, string kind)
        {
            if (!owns(op)) throw new InvalidOperationException($"Node pack '{packId}' registers {op}, which is not its operator.");
            if (taken) throw new InvalidOperationException($"Node pack '{packId}' registers a second {kind} handler for {op}.");
            if (handler is IGpuOperatorChecks checks && !table._checks.TryAdd(op, checks))
                throw new InvalidOperationException($"Node pack '{packId}': two handlers check {op}.");
        }
    }
}

/// <summary>The packs of this process: the built-in one.</summary>
internal static class GpuNodePacks
{
    public static GpuPackTable Table { get; } = Create();

    private static GpuPackTable Create()
    {
        var table = new GpuPackTable();
        table.Add("libera.nodes.gpu", new LiberaGpuPack(), Enum.IsDefined);
        return table;
    }
}

/// <summary>The code of the built-in GPU operators. It uses nothing that another pack could not.</summary>
internal sealed class LiberaGpuPack : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry)
    {
        registry.Lower(GpuLoweringStage.Early, "__gpuMatrix_", new GpuMatrixLowering.Handler(),
            GpuOp.DecomposeTransform, GpuOp.TransformPoint, GpuOp.TransformDirection);
        registry.Lower(GpuLoweringStage.Normal, GpuGoalLowering.IdPrefix, new GpuGoalLowering.Handler(),
            GpuOp.Spring, GpuOp.Arrive, GpuOp.ArriveProgress, GpuOp.ArriveColor);
        registry.Lower(GpuLoweringStage.Normal, "__gpuCollide_", new GpuCollideLowering.Handler(), GpuOp.CollideShape);
        registry.Lower(GpuLoweringStage.Late, "__gpuScalability_", new GpuScalabilityLowering.Handler(), GpuOp.Scalability);
        registry.Lower(GpuLoweringStage.Late, "__gpuLogic_", new GpuLogicLowering(), GpuOp.And, GpuOp.Or, GpuOp.Xor, GpuOp.Not, GpuOp.Choose);
        registry.Lower(GpuLoweringStage.Early, GpuVariables.IdPrefix, new GpuVariables.Handler(), GpuOp.Variable, GpuOp.ReadVariable, GpuOp.SetVariable);
        registry.Lower(GpuLoweringStage.Early, "__gpuGroup_", new GpuGroupCards.Handler(), GpuOp.Group, GpuOp.GroupOutput);
        GpuInstructionHandlers.Register(registry);
    }
}
