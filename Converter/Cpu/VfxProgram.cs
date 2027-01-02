using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>A node of the program, in the order of its evaluation.</summary>
/// <param name="Op">Its instruction; <see cref="VmOp.None"/> when its outputs only say where values stand.</param>
/// <param name="Input">Of a curve: the node that gives the time, or -1. An operation of the table and a call have theirs in <see cref="VfxTableInstruction"/> and <see cref="VfxCustomInstruction"/>.</param>
public readonly record struct VfxTypedInstruction(Guid NodeId, VmOp Op, int Input = -1, int InputPort = 0, int BranchGuardId = -1);

public readonly record struct VfxNodeValueTypes(GraphValueType OutputType, GraphValueType[] InputTypes);

public readonly record struct VfxEnumValueInstruction(Guid NodeId, Guid TypeId, int InputIndex, int DefaultValue);
public readonly record struct VfxEnumCaseTarget(int Value, int SourceIndex, double[] DefaultValue);
public readonly record struct VfxEnumSelectInstruction(Guid NodeId, Guid TypeId, int SelectorIndex,
    int OutputWidth, VfxEnumCaseTarget[] Cases, int DefaultSourceIndex, double[] Fallback);
public readonly record struct VfxBranchGuard(int SelectorIndex, Guid EnumTypeId, int[] CaseValues,
    int[] DefaultExcludedValues, bool IncludesDefault, int ParentGuardId);
public readonly record struct VfxLogicalInstruction(Guid NodeId, Guid TypeId, int AbiVersion,
    uint Configuration, int NumericInputCount, int SignalInputCount, int OutputWidth, int SignalBranchCount);
public readonly record struct VfxLogicalSignalRoute(int SourceIndex, int SourceBranch,
    int TargetIndex, int TargetInputSlot);

public readonly record struct VfxCustomInput(
    int SourceIndex, int SourceWidth, int SourceComponent, bool IsColor, double[] Defaults);

public readonly record struct VfxCustomInstruction(
    Guid NodeId, VmOp Op, int OutputWidth, bool OutputIsColor, Guid TypeId, int AbiVersion,
    int BranchCount, VfxCustomInput[] Inputs, int[] BranchTargets, int[][] BranchAdditionalTargets,
    VfxCustomOutput[]? Outputs = null);

/// <summary>#144 custom ABI v2: one typed output of a custom parameter node (up to 8).</summary>
public readonly record struct VfxCustomOutput(GraphValueType Type, bool IsColor);

/// <summary>
/// #144: one input of a typed table operation. <see cref="SourceIndex"/> is a node index (or -1 for the
/// constant), <see cref="SourcePort"/> the source's numeric output index; <see cref="Defaults"/> fills the
/// constant (PMAP slot <see cref="Slot"/>, -1 for an input that is always a wire), as many lanes as the type has words.
/// <see cref="Flags"/> are those of the slot in the package: 1 a color, 4 an enum, 8 lanes by their numbers.
/// </summary>
public readonly record struct VfxTableInput(int Slot, VmType Type, int SourceIndex, int SourcePort, double[] Defaults,
    byte Flags = 0);

/// <summary>
/// #144: one numeric output of a table node. An operation output is a field of the result at
/// <see cref="Field"/> words. An alias (no operation) points at input <see cref="AliasInput"/> plus
/// <see cref="Field"/> words, or at a constant (<see cref="Constant"/>).
/// </summary>
public readonly record struct VfxTableOutput(VmType Type, int Field, int AliasInput = -1, double[]? Constant = null, byte Flags = 0);

/// <summary>#144: a node compiled to one VM table operation (<see cref="VmOp.None"/>: outputs are aliases only).</summary>
public readonly record struct VfxTableInstruction(Guid NodeId, VmOp Op, VfxTableInput[] Inputs, VfxTableOutput[] Outputs);

// #270: a curve evaluates its Keys exactly, or, when Lut is set, reads that table (and Keys is empty).
public readonly record struct VfxCurveInstruction(Guid NodeId, FCurveKey[] Keys, LiberaFx.Converter.Gpu.GpuCurveTable? Lut = null);

public sealed partial class VfxProgram
{
    private const int MaxInstructions = 10000;
    private const int CurveKeySize = 40;
    private const int MaxCurveKeysTotal = 100000;
    private const int MaxSignalRoutes = 1000000;
    private const int GameIoHeaderSize = 8;
    private const int GameIoPortRecordSize = 72;
    private const int EnumBranchHeaderSize = 16;
    private const int LogicalEventHeaderSize = 16;
    private sealed class BranchGuardBuilder(Guid selectorNodeId, Guid enumTypeId)
    {
        public Guid SelectorNodeId { get; } = selectorNodeId;
        public Guid EnumTypeId { get; } = enumTypeId;
        public HashSet<int> CaseValues { get; } = [];
        public HashSet<int> DefaultExcludedValues { get; } = [];
        public bool IncludesDefault { get; set; }
    }
    private readonly VfxTypedInstruction[] _typedInstructions;
    private readonly VfxCustomInstruction[] _customInstructions;
    private readonly VfxEnumValueInstruction[] _enumValueInstructions;
    private readonly VfxEnumSelectInstruction[] _enumSelectInstructions;
    private readonly VfxBranchGuard[] _branchGuards;
    private readonly VfxLogicalInstruction[] _logicalInstructions;
    private readonly VfxLogicalSignalRoute[] _logicalSignalRoutes;
    private readonly VfxNodeValueTypes[] _valueTypes;
    private readonly VfxCurveInstruction[] _curveInstructions;
    private readonly VfxTableInstruction[] _tableInstructions;
    private readonly GameIoPort[] _gameIoPorts;
    private HashSet<Guid> _readByHost = [];

    public IReadOnlyList<VfxTypedInstruction> TypedInstructions { get; }
    public IReadOnlyList<VfxCustomInstruction> CustomInstructions { get; }
    public IReadOnlyList<VfxEnumValueInstruction> EnumValueInstructions { get; }
    public IReadOnlyList<VfxEnumSelectInstruction> EnumSelectInstructions { get; }
    public IReadOnlyList<VfxBranchGuard> BranchGuards { get; }
    public IReadOnlyList<VfxLogicalInstruction> LogicalInstructions { get; }
    public IReadOnlyList<VfxLogicalSignalRoute> LogicalSignalRoutes { get; }
    public IReadOnlyList<VfxNodeValueTypes> ValueTypes { get; }
    public IReadOnlyList<VfxCurveInstruction> CurveInstructions { get; }
    public IReadOnlyList<VfxTableInstruction> TableInstructions { get; }
    public IReadOnlyList<GameIoPort> GameIoPorts { get; }

    /// <summary>The operation that a node of the program is.</summary>
    public VfxTableInstruction Table(Guid node) => _tableInstructions.Single(item => item.NodeId == node);
    private VfxProgram(VfxTypedInstruction[] typedInstructions,
        VfxCustomInstruction[] customInstructions, VfxCurveInstruction[] curveInstructions,
        IReadOnlyList<GameIoPort>? gameIoPorts = null,
        VfxEnumValueInstruction[]? enumValueInstructions = null,
        VfxEnumSelectInstruction[]? enumSelectInstructions = null,
        VfxBranchGuard[]? branchGuards = null,
        VfxLogicalInstruction[]? logicalInstructions = null,
        VfxLogicalSignalRoute[]? logicalSignalRoutes = null,
        VfxNodeValueTypes[]? valueTypes = null,
        VfxTableInstruction[]? tableInstructions = null)
    {
        _tableInstructions = tableInstructions ?? [];
        TableInstructions = Array.AsReadOnly(_tableInstructions);
        _typedInstructions = typedInstructions;
        _customInstructions = customInstructions;
        _enumValueInstructions = enumValueInstructions ?? [];
        _enumSelectInstructions = enumSelectInstructions ?? [];
        _branchGuards = branchGuards ?? [];
        _logicalInstructions = logicalInstructions ?? [];
        _logicalSignalRoutes = logicalSignalRoutes ?? [];
        _valueTypes = valueTypes ?? [];
        _curveInstructions = curveInstructions;
        _gameIoPorts = gameIoPorts?.ToArray() ?? [];
        TypedInstructions = Array.AsReadOnly(typedInstructions);
        CustomInstructions = Array.AsReadOnly(customInstructions);
        EnumValueInstructions = Array.AsReadOnly(_enumValueInstructions);
        EnumSelectInstructions = Array.AsReadOnly(_enumSelectInstructions);
        BranchGuards = Array.AsReadOnly(_branchGuards);
        LogicalInstructions = Array.AsReadOnly(_logicalInstructions);
        LogicalSignalRoutes = Array.AsReadOnly(_logicalSignalRoutes);
        ValueTypes = Array.AsReadOnly(_valueTypes);
        CurveInstructions = Array.AsReadOnly(curveInstructions);
        GameIoPorts = Array.AsReadOnly(_gameIoPorts);
    }
}
