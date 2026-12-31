using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #359: the operators of a kernel that are the same card as a node of the other graphs. Their name, search words, pin names
/// and description come from the node's definition, so an author finds and reads one node in both places.
/// </summary>
public static class GpuNodeCards
{
    /// <summary>The node an operator shares its card with, or null.</summary>
    public static GraphNodeDefinition? Node(GpuOp op) => op switch
    {
        GpuOp.And or GpuOp.Or or GpuOp.Xor or GpuOp.Not => GraphNodeDefinition.Find(new GraphNodeKind(op.ToString())),
        GpuOp.Choose => GraphNodeDefinition.Find(new GraphNodeKind(SelectSchema.Kind)),
        GpuOp.Variable or GpuOp.ReadVariable or GpuOp.SetVariable => GraphNodeDefinition.Find(new GraphNodeKind(op.ToString())),
        _ => null
    };

    /// <summary>Whether the node list has it. Not Select: Choose is the Select an author places, and takes a condition too. Spawn has no variables.</summary>
    public static bool IsListed(GpuOp op, KernelStage? stage = null) => op is not (GpuOp.Select or GpuOp.Group or GpuOp.GroupOutput or GpuOp.ReadAttributeById or GpuOp.ReadParticleFound) && !(stage == KernelStage.Spawn && GpuVariables.Is(op));

    public static string? Name(GpuOp op) => Node(op) is { } node ? LocalizationService.Shared.GetNodeLabel(node.DisplayNameKey, node.Name) : null;

    public static string? Description(GpuOp op) => op == GpuOp.SetVariable ? LocalizationService.Shared.Get("Variable.Description.SetVariableGpu") : Node(op) is { } node ? LocalizationService.Shared.GetOrDefault(node.DescriptionKey, node.Name) : null;

    /// <summary>What a search finds the node by, in every language; the words of the node list of the other graphs.</summary>
    public static string SearchTerms(GpuOp op) => Node(op) is { } node
        ? string.Join(" ", node.Keywords.Prepend(LocalizationService.Shared.GetNodeSearchTerms(node.DisplayNameKey, node.Name))) : "";

    /// <summary>What a search finds an input of the program by (Finish State): its name in the program and its label in every language.</summary>
    public static string UniformSearchTerms(string key) => LocalizationService.Shared.GetNodeSearchTerms("Gpu.Uniform." + key, key);

    /// <param name="byBool">A Bool is wired to the first input (Select).</param>
    public static string? InputName(GpuOp op, int input, bool byBool = false) => Node(op) is not { } node ? null :
        op == GpuOp.SetVariable && input == 0 ? LocalizationService.Shared.Get("Variable.Port.Condition") :
        op == GpuOp.Choose && (input == 0 || byBool && input < 3)
            ? LocalizationService.Shared.Get(input switch { 0 => "ValueLogic.Port.Choose", 1 => "ValueLogic.Port.False", _ => "ValueLogic.Port.True" }) :
        node.DynamicPins?.FirstOrDefault(group => !group.IsOutput) is { } group ? DynamicPinSchema.PinName(group, input - (node.InputPorts?.Count ?? 0)) :
        node.InputPorts?.ElementAtOrDefault(input)?.Name;
}
