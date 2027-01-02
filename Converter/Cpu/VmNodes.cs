using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>An operand of a node's operation: the pin that wires it and the value that it has without a wire. "" is the pin without a name, null is none.</summary>
internal readonly record struct VmNodeInput(string? Pin, string? Value);

/// <summary>
/// #648: a node as the catalogue of the operations names it (Editor/Assets/Vm/Operations.json, "nodes").
/// </summary>
/// <param name="Forms">The instructions that it can be: one, or one for each type of its matrix. Empty for one whose outputs only say where values stand.</param>
/// <param name="Uses">Of a call: what it reads and writes outside the program.</param>
internal sealed record VmNode(string Kind, Guid TypeId, IrOp Op, VmNodeInput[] Inputs, VmOp[] Forms, IrUse[] Uses)
{
    /// <summary>A node with a runtime of its own: the catalogue only says its uses.</summary>
    public bool IsCall => Forms is [VmOp.CallParameter or VmOp.CallSignal];

    /// <summary>Its instruction for a type of matrix (one without a matrix has one for all); <see cref="VmOp.None"/> when the operation has none.</summary>
    public VmOp Form(VmType matrix)
    {
        foreach (var form in Forms)
        {
            if (!VmOperations.IsTable(form)) return form;
            var info = VmOperations.Table[(int)form];
            var type = info.Inputs.FirstOrDefault(VmOperations.IsMatrix);
            if (type == VmType.None && Forms.Length > 1) type = info.Outputs.FirstOrDefault(VmOperations.IsMatrix);
            if (type == VmType.None || type == matrix) return form;
        }
        return VmOp.None;
    }
}

internal static partial class VmNodes
{
    private static readonly VmNode[] All = Read(); // first: the others are made from it
    private static readonly Dictionary<string, VmNode> ByKind = All.ToDictionary(node => node.Kind, StringComparer.Ordinal);
    private static readonly Dictionary<Guid, VmNode> ByType = All.ToDictionary(node => node.TypeId);
    private static readonly HashSet<string> Matrices =
        [.. All.Where(node => node.Forms.Any(form => VmOperations.IsTable(form) && VmOperations.Table[(int)form] is var info && info.Inputs.Concat(info.Outputs).Any(VmOperations.IsMatrix)))
            .Select(node => node.Kind)];

    public static IReadOnlyList<VmNode> Nodes => All;

    /// <summary>The operation of a node, or null: then it has a runtime of its own, or this target does not know it.</summary>
    public static VmNode? Operation(GraphNodeKind kind) => ByKind.GetValueOrDefault(kind.Value) is { IsCall: false } node ? node : null;

    /// <summary>What the catalogue says of a call, by the type id in the package.</summary>
    public static VmNode? Call(Guid typeId) => ByType.GetValueOrDefault(typeId) is { IsCall: true } node ? node : null;

    /// <summary>A node with an operation on a matrix: it has one type of matrix.</summary>
    public static bool HasMatrix(GraphNodeKind kind) => Matrices.Contains(kind.Value);
}

public static partial class VmOperations
{
    internal static bool IsTable(VmOp op) => op != VmOp.None && (int)op < Table.Length;
    internal static bool IsMatrix(VmType type) => type is VmType.Matrix3x3 or VmType.Matrix3x4 or VmType.Matrix4x4;
}
