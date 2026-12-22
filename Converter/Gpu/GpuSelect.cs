namespace LiberaFx.Converter.Gpu;

/// <summary>#359: the type of a kernel's Select (GpuOp.Choose) follows its wires, as SelectSchema says for the other graphs.</summary>
public static class GpuSelect
{
    /// <summary>
    /// The type of a Select while <paramref name="input"/> gets a wire of <paramref name="source"/>, or loses its wire (null):
    /// the first wire on an input decides, without one a node that something reads keeps its type and any other is a Float.
    /// </summary>
    public static GpuType TypeOf(KernelGraph kernel, GpuNode node, int input, GpuType? source)
    {
        if (input == 0 || node.Inputs.Where((id, index) => index != 0 && index != input && !string.IsNullOrEmpty(id)).Any()) return node.Type;
        var read = kernel.Nodes.Any(other => other.Inputs.Contains(node.Id)) || kernel.Writes.Any(write => write.Value == node.Id);
        return read ? node.Type : source ?? GpuType.Float;
    }

    /// <summary>The node in another type; the numbers of its unwired inputs keep their first component in every lane.</summary>
    public static GpuNode WithType(GpuNode node, GpuType type) => node with
    {
        Type = type,
        InputDefaults = node.InputDefaults?.Select((value, index) => index == 0 || value.Count == 0 ? value
            : Enumerable.Repeat(type == GpuType.Bool ? 0 : value[0], GpuOperationRegistry.Width(type)).ToList()).ToList()
    };
}
