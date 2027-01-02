using LiberaFx.Services.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

// #108, #193 (docs/site/constraints.md): a GPU rope held by a Constraint Solver, and the cards that give a particle its constraints.
internal static partial class TestGraphs
{
    /// <summary>#193: gives a particle a Constraint card with this graph, at the end of its Connect.</summary>
    private static GraphNodeSnapshot WithConstraintCards(GraphNodeSnapshot particle, GraphSnapshot cards)
    {
        var owner = ParticleConnect.Add(particle, GraphLayers.ParticleConstraintKind, out var container);
        return ParticleConnect.WithGraph(owner, container.Id, cards);
    }

    /// <summary>#469: a GPU particle that runs <paramref name="program"/>, with its Constraints as cards of the Connect, each below the
    /// Topology card <paramref name="topologies"/> has for it (none: it links with a card above).</summary>
    public static GraphNodeSnapshot WithGpuConstraints(GraphNodeSnapshot particle, LiberaFx.Converter.Gpu.GpuProgram program,
        IReadOnlyList<IReadOnlyList<(string Name, int Reach)>> topologies, double maxSegment, int width)
    {
        var state = GpuParticleEditorService.ReadState(particle);
        particle = GpuParticleEditorService.WithState(particle, state with { Program = program with { Constraints = null } });
        foreach (var (settings, index) in (program.Constraints ?? []).Select((item, index) => (item, index)))
        {
            if (topologies[index].Count > 0)
            {
                particle = ParticleConnect.Add(particle, GraphLayers.ParticleTopologyKind, out var card);
                particle = ParticleConnect.WithGraph(particle, card.Id, LinkTopologyGraph(card, topologies[index], maxSegment, width));
            }
            var cards = new GraphBuilder();
            var shapes = settings.Shapes.Select(shape => cards.Add(ParticleConnect.ShapeKind, shape.Shape, ("shape", "string", shape.Shape), ("normal", "vector3", shape.Normal),
                ("offset", "float", shape.Offset), ("center", "vector3", shape.Center), ("radius", "float", shape.Radius), ("halfSize", "vector3", shape.HalfSize),
                ("inside", "bool", shape.Inside))).ToList();
            shapes.Add(cards.Add(ParticleConnect.SolverKind, "Constraint Solver", ("stretchTopology", "string", settings.StretchTopology), ("bendTopology", "string", settings.BendTopology),
                ("tetherTopology", "string", settings.TetherTopology), ("tetherLength", "float", settings.TetherLength),
                ("iterations", "int", settings.Iterations), ("substeps", "int", settings.Substeps), ("compliance", "float", settings.Compliance),
                ("bendCompliance", "float", settings.BendCompliance), ("damping", "float", settings.Damping), ("breakStretch", "float", settings.BreakStretch),
                ("collideRadius", "float", settings.CollideRadius), ("collideFriction", "float", settings.CollideFriction)));
            for (var shape = 1; shape < shapes.Count; shape++) cards.Wire(shapes[shape - 1], shapes[shape], "shapes");
            particle = WithConstraintCards(particle, cards.Graph);
        }
        return particle;
    }

    private static GraphSnapshot LinkTopologyGraph(GraphNodeSnapshot container, IReadOnlyList<(string Name, int Reach)> topologies, double maxSegment, int width)
    {
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new GraphBuilder();
        var roots = new List<Guid>();
        foreach (var (name, reach) in topologies)
        {
            if (reach == 0)
            {
                var chain = maxSegment > 0 ? rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order", ("maxSegment", "float", maxSegment))
                    : rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order");
                var output = rules.Add(TopologyLayer.OutputKind.Value, name, (TopologyLayer.OutputParameter, "string", name));
                rules.Wire(chain, output, TopologyLayer.DrawPort);
                roots.Add(chain);
            }
            else
            {
                var row = rules.AddChild(TopologyLayer.CustomKind.Value, $"{reach} along the row", ClothRule(reach, false, width));
                var column = rules.AddChild(TopologyLayer.CustomKind.Value, $"{reach} down the column", ClothRule(reach, true, width));
                var merge = rules.Add("TopologyMerge", name + " (both)");
                var output = rules.Add(TopologyLayer.OutputKind.Value, name, (TopologyLayer.OutputParameter, "string", name));
                rules.Wire(row, merge, "a");
                rules.Wire(column, merge, "b");
                rules.Wire(merge, output, TopologyLayer.DrawPort);
                roots.Add(row);
                roots.Add(column);
            }
        }
        var ruleGraph = rules.Graph;
        return new GraphSnapshot([source, .. ruleGraph.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [.. roots.Select(target => new GraphConnectionSnapshot(source.Id, target, TopologyLayer.DrawPort)), .. ruleGraph.Connections]);
    }

    // A Custom Topology rule: Link To = the particle `reach` further along the row (-1 past the row's end), or `reach`
    // rows down (past the last row the index is out of range, so it links nothing).
    private static GraphSnapshot ClothRule(int reach, bool down, int width)
    {
        var rule = new GraphBuilder();
        var point = rule.Add("TopologyPoint", "This particle");
        var output = rule.Add(RenderGraphSchema.OutputKind, "Output", (RenderGraphSchema.RendererTypeParameter, "string",
            GraphNodeDefinition.Find(TopologyLayer.CustomKind)!.TypeId.ToString("D")));
        if (down)
        {
            var below = rule.Add("Add", $"Index + {reach} × width", ("b", "float", (double)(reach * width)));
            rule.Wire(point, below, "a", "index");
            rule.Wire(below, output, "linkTo");
        }
        else
        {
            // left = width − reach − column: 1 or more while the partner is in the row. Link To = min(max(left, 0), 1)
            // × (index + reach + 1) − 1, which is index + reach inside the row and −1 past its end.
            var column = rule.Add("Modulo", "Column", ("b", "float", (double)width));
            rule.Wire(point, column, "a", "index");
            var left = rule.Add("Subtract", "Room left in the row", ("a", "float", (double)(width - reach)));
            rule.Wire(column, left, "b", "value");
            var floor = rule.Add("Max", "At least 0", ("b", "float", 0d));
            rule.Wire(left, floor, "a");
            var inside = rule.Add("Min", "1 inside the row", ("b", "float", 1d));
            rule.Wire(floor, inside, "a", "value");
            var next = rule.Add("Add", $"Index + {reach + 1}", ("b", "float", (double)(reach + 1)));
            rule.Wire(point, next, "a", "index");
            var picked = rule.Add("Multiply", "Kept inside the row");
            rule.Wire(inside, picked, "a", "value");
            rule.Wire(next, picked, "b");
            var link = rule.Add("Subtract", $"Index + {reach} or −1", ("b", "float", 1d));
            rule.Wire(picked, link, "a");
            rule.Wire(link, output, "linkTo");
        }
        return rule.Graph;
    }
}
