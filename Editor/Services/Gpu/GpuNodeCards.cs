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
        _ => null
    };

    /// <summary>Not in the node list: Choose is the Select an author places, and takes a condition too.</summary>
    public static bool IsListed(GpuOp op) => op != GpuOp.Select;

    /// <summary>
    /// #359: the type of a Select while <paramref name="input"/> gets a wire of <paramref name="source"/>, or loses its wire (null):
    /// the first wire on an input decides, without one a node that something reads keeps its type and any other is a Float.
    /// </summary>
    public static GpuType SelectType(KernelGraph kernel, GpuNode node, int input, GpuType? source)
    {
        if (input == 0 || node.Inputs.Where((id, index) => index != 0 && index != input && !string.IsNullOrEmpty(id)).Any()) return node.Type;
        var read = kernel.Nodes.Any(other => other.Inputs.Contains(node.Id)) || kernel.Writes.Any(write => write.Value == node.Id);
        return read ? node.Type : source ?? GpuType.Float;
    }

    /// <summary>The node in another type; the numbers of its unwired inputs keep their first component in every lane.</summary>
    public static GpuNode WithSelectType(GpuNode node, GpuType type) => node with
    {
        Type = type,
        InputDefaults = node.InputDefaults?.Select((value, index) => index == 0 || value.Count == 0 ? value
            : Enumerable.Repeat(type == GpuType.Bool ? 0 : value[0], GpuOperationRegistry.Width(type)).ToList()).ToList()
    };

    public static string? Name(GpuOp op) => Node(op) is { } node ? LocalizationService.Shared.GetNodeLabel(node.DisplayNameKey, node.Name) : null;

    public static string? Description(GpuOp op) => Node(op) is { } node ? LocalizationService.Shared.GetOrDefault(node.DescriptionKey, node.Name) : null;

    /// <summary>What a search finds the node by, in every language; the words of the node list of the other graphs.</summary>
    public static string SearchTerms(GpuOp op) => Node(op) is { } node
        ? string.Join(" ", node.Keywords.Prepend(LocalizationService.Shared.GetNodeSearchTerms(node.DisplayNameKey, node.Name))) : "";

    /// <param name="byBool">A Bool is wired to the first input (Select).</param>
    public static string? InputName(GpuOp op, int input, bool byBool = false) => Node(op) is not { } node ? null :
        op == GpuOp.Choose && (input == 0 || byBool && input < 3)
            ? LocalizationService.Shared.Get(input switch { 0 => "ValueLogic.Port.Choose", 1 => "ValueLogic.Port.False", _ => "ValueLogic.Port.True" }) :
        node.DynamicPins?.FirstOrDefault(group => !group.IsOutput) is { } group ? DynamicPinSchema.PinName(group, input - (node.InputPorts?.Count ?? 0)) :
        node.InputPorts?.ElementAtOrDefault(input)?.Name;
}
