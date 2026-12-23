namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Removes the values that no write and no operation with an effect needs (#395, docs/design/one-vm-source.md section 3.2). A GPU
/// operation cannot fail, so an unread one can always go, also a read of an attribute, a Field or a texture. It runs after the
/// checks (a wrong node is reported, read or not) and before anything is derived from the nodes: the metadata, the resource
/// lists and the packs a packet names then agree with the packet.
/// </summary>
internal static class GpuUnreadValues
{
    /// <summary>An operation that does more than give a value. Everything else, a project's shader operator too, is only its result.</summary>
    public static bool HasEffect(GpuOp op) => op == GpuOp.EmitEvent;

    public static GpuProgram Remove(GpuProgram program) => program with { Kernels = program.Kernels.Select(Remove).ToList() };

    public static KernelGraph Remove(KernelGraph kernel)
    {
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var read = new HashSet<string>(StringComparer.Ordinal);
        var open = new Stack<string>(kernel.Writes.Select(write => write.Value).Concat(kernel.Nodes.Where(node => HasEffect(node.Op)).Select(node => node.Id)));
        while (open.TryPop(out var id))
            if (id != "" && read.Add(id)) // "": an input without a wire, which has a default
                foreach (var input in nodes[id].Inputs) open.Push(input);
        return read.Count == kernel.Nodes.Count ? kernel : kernel with { Nodes = kernel.Nodes.Where(node => read.Contains(node.Id)).ToList() };
    }
}
