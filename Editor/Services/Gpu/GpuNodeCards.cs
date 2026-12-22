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
        _ => null
    };

    public static string? Name(GpuOp op) => Node(op) is { } node ? LocalizationService.Shared.GetNodeLabel(node.DisplayNameKey, node.Name) : null;

    public static string? Description(GpuOp op) => Node(op) is { } node ? LocalizationService.Shared.GetOrDefault(node.DescriptionKey, node.Name) : null;

    /// <summary>What a search finds the node by, in every language; the words of the node list of the other graphs.</summary>
    public static string SearchTerms(GpuOp op) => Node(op) is { } node
        ? string.Join(" ", node.Keywords.Prepend(LocalizationService.Shared.GetNodeSearchTerms(node.DisplayNameKey, node.Name))) : "";

    public static string? InputName(GpuOp op, int input) => Node(op) is not { } node ? null :
        node.DynamicPins?.FirstOrDefault(group => !group.IsOutput) is { } group ? DynamicPinSchema.PinName(group, input - (node.InputPorts?.Count ?? 0)) :
        node.InputPorts?.ElementAtOrDefault(input)?.Name;
}
