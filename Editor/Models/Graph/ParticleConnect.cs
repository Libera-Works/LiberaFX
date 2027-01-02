using System.Text.Json;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// A particle's stage Connect (#469, docs/design/constraint-domain.md §13): one hidden container (ParticleConnectLayer) in the
/// particle's child graph. It holds the containers of the cards, Topology (ParticleTopologyLayer) and Constraint
/// (ParticleConstraintLayer), any number; their order in it is the order of the stage, top to bottom. A Constraint links with
/// the ◆ of the Topology cards above it.
/// </summary>
public static class ParticleConnect
{
    /// <summary>The ◆ names of a Topology card whose graph compilation has moved to the root (TopologyLayer.HoistParticleTopologies).</summary>
    private const string HoistedParameter = "liberafxTopologies";
    public const string SolverKind = "CpuParticleConstraintSolver";
    public const string ShapeKind = "CpuParticleConstraintShape";
    /// <summary>The solver's choices of a ◆: what holds its length, what resists folding, and what goes no farther apart. Constrain Points has the same.</summary>
    public static readonly string[] LinkParameters = ["stretchTopology", "bendTopology", "tetherTopology"];

    public enum Problem { None, NoTopology, Below, NotHere, NoPairs, NotChosen }

    public static bool IsCard(GraphNodeKind kind) => kind == GraphLayers.ParticleTopologyKind || kind == GraphLayers.ParticleConstraintKind;

    public static GraphNodeSnapshot? Stage(GraphNodeSnapshot particle) =>
        particle.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind == GraphLayers.ParticleConnectKind);

    /// <summary>Whether <paramref name="graph"/> is the graph of the stage itself.</summary>
    public static bool IsStageGraph(GraphSnapshot graph) => graph.Nodes.Count > 0 && graph.Nodes.All(node => IsCard(node.Kind));

    /// <summary>The cards from top to bottom.</summary>
    public static IReadOnlyList<GraphNodeSnapshot> Cards(GraphNodeSnapshot particle) =>
        Stage(particle)?.ChildGraph?.Nodes.Where(node => IsCard(node.Kind)).ToArray() ?? [];

    public static IEnumerable<GraphNodeSnapshot> Topologies(GraphNodeSnapshot particle) =>
        Cards(particle).Where(node => node.Kind == GraphLayers.ParticleTopologyKind);

    public static IEnumerable<GraphNodeSnapshot> Constraints(GraphNodeSnapshot particle) =>
        Cards(particle).Where(node => node.Kind == GraphLayers.ParticleConstraintKind);

    public static bool IsSolver(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == SolverKind;

    /// <summary>The Constraint Solver of a Constraint card, or null while the card is empty.</summary>
    public static GraphNodeSnapshot? Solver(GraphNodeSnapshot constraint) =>
        constraint.ChildGraph?.Nodes.FirstOrDefault(node => IsSolver(node.Kind));

    /// <summary>The ◆ names a Constraint card links with: Stretch, Bend, then Tether.</summary>
    public static IReadOnlyList<string> Links(GraphNodeSnapshot constraint) => Solver(constraint) is { } solver
        ? LinkParameters.Select(id => TopologyLayer.Text(solver, id)).Where(name => name.Length > 0).ToArray() : [];

    /// <summary>The ◆ names of a Topology card.</summary>
    public static IReadOnlyList<string> Names(GraphNodeSnapshot topology) =>
        topology.Parameters?.FirstOrDefault(parameter => parameter.Id == HoistedParameter)?.Value is { ValueKind: JsonValueKind.Array } hoisted
            ? hoisted.EnumerateArray().Select(item => item.GetString()!).ToArray()
            : (topology.ChildGraph?.Nodes ?? []).Where(node => node.Kind == TopologyLayer.OutputKind)
                .Select(node => TopologyLayer.Text(node, TopologyLayer.OutputParameter)).Where(name => name.Length > 0).ToArray();

    /// <summary>The card without its graph; it keeps its place and its ◆ names, which the Constraints below it need.</summary>
    internal static GraphNodeSnapshot Hoisted(GraphNodeSnapshot topology) => topology with
    {
        Parameters = [new NodeParameterSnapshot(HoistedParameter, "strings", JsonSerializer.SerializeToElement(Names(topology)))],
        ChildGraph = new GraphSnapshot([], [])
    };

    /// <summary>Puts <paramref name="cards"/> into the stage, which appears with its first card and goes with its last one.</summary>
    public static GraphNodeSnapshot WithCards(GraphNodeSnapshot particle, IReadOnlyList<GraphNodeSnapshot> cards)
    {
        var child = particle.ChildGraph ?? new GraphSnapshot([], []);
        if (Stage(particle) is { } stage)
            return particle with
            {
                ChildGraph = child with
                {
                    Nodes = cards.Count == 0 ? child.Nodes.Where(node => node.Id != stage.Id).ToArray()
                        : child.Nodes.Select(node => node.Id == stage.Id ? stage with { ChildGraph = new GraphSnapshot(cards.ToArray(), []) } : node).ToArray()
                }
            };
        return cards.Count == 0 ? particle
            : particle with { ChildGraph = child with { Nodes = [.. child.Nodes, Container(GraphLayers.ParticleConnectKind, new GraphSnapshot(cards.ToArray(), []))] } };
    }

    /// <summary>The particle with the graph of one of its cards replaced.</summary>
    public static GraphNodeSnapshot WithGraph(GraphNodeSnapshot particle, Guid card, GraphSnapshot graph) =>
        WithCards(particle, Cards(particle).Select(item => item.Id == card ? item with { ChildGraph = graph } : item).ToArray());

    /// <summary>Adds a card at <paramref name="index"/> (at the end by default): a Topology with its Source (this particle), or a
    /// Constraint with one solver that takes the nearest ◆ above that joins pairs.</summary>
    public static GraphNodeSnapshot Add(GraphNodeSnapshot particle, GraphNodeKind kind, out GraphNodeSnapshot card, int index = int.MaxValue)
    {
        var cards = Cards(particle).ToList();
        index = Math.Clamp(index, 0, cards.Count);
        if (kind == GraphLayers.ParticleTopologyKind)
        {
            if (!GraphLayers.IsParticle(particle.Kind)) throw new InvalidOperationException("Only CPU and GPU particles have a Topology Graph.");
            card = Container(kind, new GraphSnapshot([Node(TopologyLayer.SourceKind)], []));
        }
        else
        {
            if (!GraphLayers.IsParticle(particle.Kind)) throw new InvalidOperationException("Only CPU and GPU particles have a Constraint.");
            particle = WithInvMass(particle);
            var above = cards.Take(index).Reverse().SelectMany(item => Names(item).Where(name => JoinsPairs(item, name))).FirstOrDefault();
            var solver = Node(new GraphNodeKind(SolverKind));
            card = Container(kind, new GraphSnapshot([above is null ? solver : WithText(solver, LinkParameters[0], above)], []));
        }
        cards.Insert(index, card);
        return WithCards(particle, cards);
    }

    // The program of a GPU particle with a Constraint declares InvMass, so that Spawn can write it (0 pins a particle).
    private static GraphNodeSnapshot WithInvMass(GraphNodeSnapshot particle)
    {
        const string id = LiberaFx.Converter.Gpu.GpuConstraints.InvMassAttribute;
        if (particle.Kind != GpuParticleEditorService.Kind || GpuParticleEditorService.ReadState(particle) is not { } state ||
            state.Program.Attributes.Any(attribute => attribute.Id == id)) return particle;
        return GpuParticleEditorService.WithState(particle, state with
        {
            Program = state.Program with { Attributes = [.. state.Program.Attributes, new(id, LiberaFx.Converter.Gpu.GpuType.Float)] }
        });
    }

    /// <summary>Moves a card to place <paramref name="index"/> among the others; its id and its graph stay.</summary>
    public static GraphNodeSnapshot Move(GraphNodeSnapshot particle, Guid card, int index)
    {
        var cards = Cards(particle).ToList();
        var from = cards.FindIndex(item => item.Id == card);
        if (from < 0) return particle;
        index = Math.Clamp(index, 0, cards.Count - 1);
        if (index == from) return particle;
        var moved = cards[from];
        cards.RemoveAt(from);
        cards.Insert(index, moved);
        return WithCards(particle, cards);
    }

    public static GraphNodeSnapshot Remove(GraphNodeSnapshot particle, Guid card) =>
        WithCards(particle, Cards(particle).Where(item => item.Id != card).ToArray());

    /// <summary>The ◆ names above a Constraint card, the nearest card first, that join pairs of particles.</summary>
    public static IReadOnlyList<string> Choices(GraphNodeSnapshot particle, Guid constraint) =>
        Cards(particle).TakeWhile(item => item.Id != constraint).Reverse().SelectMany(item => Names(item).Where(name => JoinsPairs(item, name))).ToArray();

    /// <summary>What is wrong with the links of a Constraint card, and the ◆ it is about.</summary>
    public static (Problem Problem, string Topology) Check(GraphNodeSnapshot particle, GraphNodeSnapshot constraint)
    {
        if (Solver(constraint) is not { } solver) return (Problem.None, "");
        var cards = Cards(particle);
        var place = cards.TakeWhile(item => item.Id != constraint.Id).Count();
        var above = cards.Take(place).Where(item => Names(item).Count > 0).ToArray();
        if (TopologyLayer.Text(solver, LinkParameters[0]).Length == 0)
            return (above.Length == 0 ? Problem.NoTopology : Problem.NotChosen, "");
        foreach (var name in Links(constraint))
        {
            if (above.FirstOrDefault(item => Names(item).Contains(name, StringComparer.Ordinal)) is { } card)
            {
                if (!JoinsPairs(card, name)) return (Problem.NoPairs, name);
            }
            else if (cards.Skip(place).Any(item => Names(item).Contains(name, StringComparer.Ordinal))) return (Problem.Below, name);
            else return (above.Length == 0 ? Problem.NoTopology : Problem.NotHere, name);
        }
        return (Problem.None, "");
    }

    /// <summary>The way out of <see cref="Problem.NoTopology"/>: a Topology that joins the particles in birth order, just above, and
    /// the solver's Stretch links set to it. <paramref name="taken"/>: the ◆ names of the effect.</summary>
    public static GraphNodeSnapshot AddTopologyAbove(GraphNodeSnapshot particle, Guid constraint, IReadOnlyCollection<string> taken)
    {
        var name = "Links";
        for (var number = 2; taken.Contains(name); number++) name = $"Links {number}";
        var place = Cards(particle).TakeWhile(item => item.Id != constraint).Count();
        var added = Add(particle, GraphLayers.ParticleTopologyKind, out var card, place);
        var source = card.ChildGraph!.Nodes[0];
        var chain = Node(TopologyLayer.ChainKind) with { Y = 200 };
        var output = WithText(Node(TopologyLayer.OutputKind), TopologyLayer.OutputParameter, name) with { Y = 400 };
        var graph = new GraphSnapshot([source, chain, output],
        [
            new GraphConnectionSnapshot(source.Id, chain.Id, TopologyLayer.DrawPort),
            new GraphConnectionSnapshot(chain.Id, output.Id, TopologyLayer.DrawPort)
        ]);
        return WithCards(added, Cards(added).Select(item => item.Id == card.Id ? item with { ChildGraph = graph }
            : item.Id == constraint && Solver(item) is { } solver
                ? item with { ChildGraph = item.ChildGraph! with { Nodes = item.ChildGraph.Nodes.Select(node => node.Id == solver.Id ? WithText(node, LinkParameters[0], name) : node).ToArray() } }
                : item).ToArray());
    }

    /// <summary>The way out of <see cref="Problem.Below"/>: the Topology of the ◆ moves to just above the Constraint.</summary>
    public static GraphNodeSnapshot MoveTopologyUp(GraphNodeSnapshot particle, Guid constraint)
    {
        var cards = Cards(particle);
        if (cards.FirstOrDefault(item => item.Id == constraint) is not { } card || Check(particle, card) is not (Problem.Below, var name)) return particle;
        var topology = cards.First(item => Names(item).Contains(name, StringComparer.Ordinal));
        return Move(particle, topology.Id, cards.TakeWhile(item => item.Id != constraint).Count());
    }

    /// <summary>Whether ◆ <paramref name="name"/> joins pairs of particles: a Trail joins a particle to its past, a Radial to a centre.</summary>
    private static bool JoinsPairs(GraphNodeSnapshot card, string name)
    {
        if (card.ChildGraph is not { } graph) return true;
        var output = graph.Nodes.FirstOrDefault(node => node.Kind == TopologyLayer.OutputKind && TopologyLayer.Text(node, TopologyLayer.OutputParameter) == name);
        if (output is null) return true;
        var open = new Queue<Guid>([output.Id]);
        var seen = new HashSet<Guid> { output.Id };
        while (open.TryDequeue(out var id))
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == id) is { } node && (node.Kind == TopologyLayer.TrailKind || node.Kind == TopologyLayer.RadialKind)) return false;
            foreach (var edge in graph.Connections)
                if (edge.TargetNodeId == id && seen.Add(edge.SourceNodeId)) open.Enqueue(edge.SourceNodeId);
        }
        return true;
    }

    private static GraphNodeSnapshot Container(GraphNodeKind kind, GraphSnapshot graph) => Node(kind) with { ChildGraph = graph };

    private static GraphNodeSnapshot Node(GraphNodeKind kind)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static GraphNodeSnapshot WithText(GraphNodeSnapshot node, string id, string value) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != id), new NodeParameterSnapshot(id, "string", JsonSerializer.SerializeToElement(value))]
    };
}
