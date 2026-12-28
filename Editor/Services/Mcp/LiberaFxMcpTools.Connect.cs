using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// The stage Connect of a CPU or GPU Particle (#469).
public sealed partial class LiberaFxMcpTools
{
    [McpServerTool(Name = "libera_graph_particle_connect", Destructive = false, OpenWorld = false)]
    [McpToolHelp("The stage Connect of a CPU or GPU Particle: its Topology and Constraint cards, which run from top to bottom after Update. A Topology card joins particles and names the result with a ◆; a Constraint card moves the joined particles back into place and links with a ◆ of a Topology ABOVE it; Ribbon renderers draw every ◆ at the final places, so a line needs no second Topology below. Actions: list; add (kind topology or constraint, index = its place, at the end by default; a new Constraint takes the nearest ◆ above); move (cardId, index); remove (cardId); repair (cardId of a Constraint with the problem NoTopology or Below: adds a Topology that joins the particles in birth order above it, or moves its Topology up). Each edit is one undo step. Returns the cards in order with their ◆ names or links and what is wrong. Open a card's graph with libera_graph_enter and its cardId.")]
    [Description("The stage Connect of a CPU or GPU Particle: its Topology (join particles as a ◆) and Constraint (hold a ◆ above it) cards, run from top to bottom after Update. action: list, add (with kind: topology or constraint), move, remove, repair.")]
    public static Task<string> ParticleConnectStage(ActiveGraphProvider activeGraph,
        [Description("list, add, move, remove or repair.")] string action = "list",
        [Description("CPU or GPU Particle node GUID in the current graph; without it, the particle that the open graph belongs to.")] string? nodeId = null,
        [Description("add: topology or constraint.")] string? kind = null,
        [Description("move, remove, repair: the card.")] string? cardId = null,
        [Description("add, move: the place among the cards, from 0.")] int? index = null) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var (parent, particle) = ParticleOf(graph, nodeId);
            Guid Card() => Guid.TryParse(cardId, out var id) && ParticleConnect.Cards(particle).Any(card => card.Id == id) ? id
                : throw new McpException("cardId must be a card of this Connect; action list gives them.");
            try
            {
                switch (action)
                {
                    case "list": break;
                    case "add":
                        graph.Document.AddConnectCard(parent, particle.Id, kind switch
                        {
                            "topology" => GraphLayers.ParticleTopologyKind,
                            "constraint" => GraphLayers.ParticleConstraintKind,
                            _ => throw new McpException("kind must be topology or constraint.")
                        }, index ?? int.MaxValue);
                        break;
                    case "move":
                        graph.Document.MoveConnectCard(parent, particle.Id, Card(), index ?? throw new McpException("move needs index."));
                        break;
                    case "remove": graph.Document.RemoveConnectCard(parent, particle.Id, Card()); break;
                    case "repair": graph.Document.RepairConstraint(parent, particle.Id, Card()); break;
                    default: throw new McpException("action must be list, add, move, remove or repair.");
                }
            }
            catch (Exception error) when (error is InvalidOperationException or InvalidDataException or ArgumentException) { throw new McpException(error.Message); }
            return JsonSerializer.Serialize(new
            {
                particle = particle.Id,
                cards = graph.ConnectCards(particle.Id).Select(item => new
                {
                    cardId = item.Card.Id,
                    kind = item.Card.Kind == GraphLayers.ParticleTopologyKind ? "topology" : "constraint",
                    topologies = item.Card.Kind == GraphLayers.ParticleTopologyKind ? ParticleConnect.Names(item.Card) : null,
                    links = item.Card.Kind == GraphLayers.ParticleConstraintKind ? ParticleConnect.Links(item.Card) : null,
                    problem = item.Problem == ParticleConnect.Problem.None ? null : item.Problem.ToString(),
                    problemTopology = item.Topology is { Length: > 0 } name ? name : null
                })
            }, JsonOptions);
        });

    private static (IReadOnlyList<Guid> Parent, GraphNodeSnapshot Particle) ParticleOf(GraphWorkspaceViewModel graph, string? nodeId)
    {
        if (nodeId is null)
            return graph.CurrentParticle() ?? throw new McpException("Give nodeId, or open a CPU or GPU Particle first: Connect belongs to one particle system.");
        var node = FindNode(graph, nodeId);
        return GraphLayers.IsParticle(node.Definition.Kind) && graph.ParticleAt(graph.GraphPath, node.Id) is { } particle ? (graph.GraphPath.ToArray(), particle)
            : throw new McpException($"'{node.Name}' ({node.Definition.Kind}) is not a CPU or GPU Particle.");
    }

    /// <summary>A card of the Connect of the particle that the open graph belongs to, or null.</summary>
    private static Guid? ConnectCard(GraphWorkspaceViewModel graph, string id) =>
        Guid.TryParse(id, out var card) && graph.CurrentParticle() is { } current && ParticleConnect.Cards(current.Particle).Any(item => item.Id == card) ? card : null;
}
