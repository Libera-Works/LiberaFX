namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #360 (docs/design/graph-group-inputs.md, part A): a Graph Group in a kernel. The card names a Graph Group node in the GPU Particle's
/// graph and the pin of each of its inputs; each output pin that is used is a node of its own (Group Output), so a wire of a kernel
/// still names one node with one type. The nodes of the group replace the cards before a program is compiled (GpuKernelGroups).
/// </summary>
public static class GpuGroupCards
{
    public static bool Is(GpuOp op) => op is GpuOp.Group or GpuOp.GroupOutput;
    public static bool HasAny(KernelGraph kernel) => kernel.Nodes.Any(node => Is(node.Op));
    public static bool HasAny(GpuProgram program) => program.Kernels.Any(HasAny);

    /// <summary>The Graph Group node a card shows, or null.</summary>
    public static Guid? GroupOf(GpuNode node) => node.Op == GpuOp.Group && Guid.TryParse(node.Attribute, out var id) ? id : null;

    /// <summary>The cards of a kernel with their Graph Group node.</summary>
    public static IEnumerable<(GpuNode Card, Guid Group)> Cards(KernelGraph kernel) =>
        kernel.Nodes.Select(node => (node, GroupOf(node))).Where(item => item.Item2 is not null).Select(item => (item.node, item.Item2!.Value));

    internal static void Validate(KernelGraph kernel, List<GpuDiagnostic> diagnostics)
    {
        if (kernel.Nodes?.Any(node => node is not null && Is(node.Op)) != true) return;
        var nodes = kernel.Nodes.Where(node => node is not null).ToArray();
        void Error(GpuNode node, string message) => diagnostics.Add(new("Group", message, kernel.Id, node.Id, null, node.SourceSpan));
        var groups = new HashSet<Guid>();
        var cards = nodes.Where(node => node.Op == GpuOp.Group).ToDictionary(node => node.Id, StringComparer.Ordinal);
        foreach (var card in cards.Values)
        {
            if (GroupOf(card) is not { } group) Error(card, "A Graph Group card names no group.");
            else if (!groups.Add(group)) Error(card, "Two cards show the same Graph Group. Each use of a group is a group of its own.");
            if ((card.GroupPins?.Count ?? 0) != (card.Inputs?.Count ?? 0) || card.GroupPins?.Distinct(StringComparer.Ordinal).Count() != card.GroupPins?.Count)
                Error(card, "Each input of a Graph Group card names one pin of the group.");
        }
        foreach (var node in nodes)
        {
            if (node.GroupPins is not null && node.Op != GpuOp.Group) Error(node, "Only a Graph Group card has pins of a group.");
            if (node.Op == GpuOp.GroupOutput && (string.IsNullOrEmpty(node.Attribute) || node.Inputs?.Count != 1 || !cards.ContainsKey(node.Inputs[0])))
                Error(node, "A Group Output names a pin of a Graph Group card.");
            else if (node.Op != GpuOp.GroupOutput && node.Inputs?.Any(cards.ContainsKey) == true) Error(node, "A wire from a Graph Group names one of its output pins.");
        }
        foreach (var write in kernel.Writes?.Where(write => write?.Value is not null && cards.ContainsKey(write.Value)) ?? [])
            diagnostics.Add(new("Group", "A wire from a Graph Group names one of its output pins.", kernel.Id, write.Id, "value", write.SourceSpan));
    }

    /// <summary>The settings of the two. A card that is still there when a program is compiled is an error.</summary>
    internal sealed class Handler : IGpuLoweringHandler, IGpuOperatorChecks
    {
        public GpuNodePayload Payload(GpuOp op) => new(Attribute: true);
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes) => throw new GpuValidationException([new("Group",
            "A Graph Group in a kernel is replaced by its nodes from the document of the effect; this program was compiled without it.", null, nodes[0].Id)]);
    }
}
