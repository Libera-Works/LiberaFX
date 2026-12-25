namespace LiberaFx.Models.Graph;

/// <summary>
/// #391 (docs/design/target-renderers.md §12): which cards show the texture of a fluid, themselves or through the material on their pin.
/// Where the fluid is off they are not drawn.
/// </summary>
public static class FluidUse
{
    /// <summary>By card, the fluids whose texture it shows.</summary>
    public static ILookup<Guid, Guid> Of(GraphSnapshot root)
    {
        var shown = Below(root).SelectMany(fluid => RendererNeeds.FluidConsumers(fluid).Select(target => (Target: target, fluid.Id))).ToLookup(item => item.Target, item => item.Id);
        var cards = new List<(Guid Card, Guid Fluid)>();
        if (shown.Count > 0) Visit(root, null, null);
        return cards.Distinct().ToLookup(item => item.Card, item => item.Fluid);

        void Visit(GraphSnapshot graph, GraphNodeSnapshot? owner, GraphSnapshot? around)
        {
            foreach (var node in graph.Nodes)
            {
                if (RendererInputs.IsCard(node.Kind))
                {
                    cards.AddRange(shown[node.Id].Select(fluid => (node.Id, fluid)));
                    if (owner is not null && Material(graph, node, owner, around!) is { } material) cards.AddRange(shown[material.Id].Select(fluid => (node.Id, fluid)));
                }
                if (node.ChildGraph is { } child) Visit(child, node, graph);
            }
        }
    }

    // The card's Material pin leads to an input of its particle, and that to a node beside the particle.
    private static GraphNodeSnapshot? Material(GraphSnapshot graph, GraphNodeSnapshot card, GraphNodeSnapshot owner, GraphSnapshot around) =>
        RendererInputs.OuterPin(graph, card.Id, RendererInputs.MaterialPort) is { } pin &&
        around.Connections.FirstOrDefault(edge => edge.TargetNodeId == owner.Id && edge.TargetPortId == pin) is { } wire ? Reroutes.Source(around, wire) : null;

    private static IEnumerable<GraphNodeSnapshot> Below(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        (Services.Gpu.GpuParticleEditorService.IsFluid(node.Kind) ? [node] : Array.Empty<GraphNodeSnapshot>()).Concat(node.ChildGraph is { } child ? Below(child) : []));
}
