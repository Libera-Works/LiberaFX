using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #393: which emissions of a scope are over by themselves. An emission is over once no Signal comes to its bursts any more, so it
/// matters what feeds them: On Start and Emission Start fire once, and Delay, Sequence and the like only pass Signals on, however
/// long they wait. Core waits for a Delay as for any waiting Signal, so its time may be wired. Everything else may go on: a rate, a
/// Signal of the game, a Loop Clock, a Signal of a group or of particles, a wired factor.
/// The converter and the editor ask this one place, for an edited graph and for a lowered one.
/// </summary>
public static class EmissionEnds
{
    /// <summary>A CPU or GPU particle whose emission may go on, and the node that is the reason (the particle itself for a rate).</summary>
    public sealed record Continuing(Guid ParticleId, GraphNodeSnapshot Reason);

    // The compiler's own cards that pass any Signal on. Every other node says it at its outputs ("passes"); where none does, the Signal starts.
    private static readonly HashSet<string> Through = ["Signal", "Reroute", "NamedRerouteDeclaration", "NamedRerouteUsage", "GroupInputSignal", "GroupOutputSignal"];

    public static IReadOnlyList<Continuing> Of(GraphSnapshot scope)
    {
        if (!HasParticles(scope)) return [];
        var graph = new Flat(scope);
        return graph.Particles.Select(particle => graph.Reason(particle) is { } reason ? new Continuing(particle.Id, reason) : null)
            .OfType<Continuing>().ToArray();
    }

    private static bool HasParticles(GraphSnapshot scope) => scope.Nodes.Any(node => ParticleEmission.IsContainer(node.Kind) ||
        node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child && HasParticles(child));

    /// <summary>One scope with its Graph Groups and Emission stages in one list, and wires that go through their boundaries.</summary>
    private sealed class Flat
    {
        private readonly Dictionary<Guid, GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _edges = [];
        private readonly HashSet<Guid> _stageInputs = [];
        private readonly ILookup<Guid, GraphConnectionSnapshot> _inputs;
        public List<GraphNodeSnapshot> Particles { get; } = [];

        public Flat(GraphSnapshot scope)
        {
            Add(scope);
            _inputs = _edges.ToLookup(edge => edge.TargetNodeId);
        }

        private void Add(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                _nodes[node.Id] = node;
                if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child) Add(child);
                if (!ParticleEmission.IsContainer(node.Kind)) continue;
                Particles.Add(node);
                if (ParticleEmission.Stage(node.ChildGraph)?.ChildGraph is not { } emission) continue;
                foreach (var input in ParticleEmission.Inputs(node.ChildGraph)) _stageInputs.Add(input.Id);
                Add(emission);
            }
            var own = graph.Nodes.ToDictionary(node => node.Id);
            foreach (var edge in graph.Connections)
            {
                if (!own.TryGetValue(edge.SourceNodeId, out var source) || !own.TryGetValue(edge.TargetNodeId, out var target)) continue;
                var from = Boundary(source, edge.SourcePortId, output: true);
                var to = Boundary(target, edge.TargetPortId, output: false);
                _edges.Add(new(from ?? source.Id, to ?? target.Id, to is null ? edge.TargetPortId : null, from is null ? edge.SourcePortId : null));
            }
            // An edited graph still has its named reroutes: a use is fed by the declaration of its name.
            foreach (var use in graph.Nodes.Where(node => node.Kind.Value == "NamedRerouteUsage"))
                if (Text(use, "name")?.Trim() is { Length: > 0 } name && graph.Nodes.FirstOrDefault(node =>
                        node.Kind.Value == "NamedRerouteDeclaration" && Text(node, "name")?.Trim() == name) is { } declaration)
                    _edges.Add(new(declaration.Id, use.Id));
        }

        private static Guid? Boundary(GraphNodeSnapshot node, string? port, bool output)
        {
            if (port is null) return null;
            if (node.Kind == GraphNodeKind.GraphGroup)
                return node.ChildGraph?.Nodes.FirstOrDefault(item => output
                    ? GroupBoundarySchema.IsOutput(item.Kind) && GroupBoundarySchema.OutputPortId(item.Id) == port
                    : GroupBoundarySchema.IsInput(item.Kind) && GroupBoundarySchema.InputPortId(item.Id) == port)?.Id;
            return !output && ParticleEmission.IsContainer(node.Kind)
                ? ParticleEmission.Inputs(node.ChildGraph).FirstOrDefault(item => ParticleEmission.PortId(item.Id) == port)?.Id : null;
        }

        /// <summary>Why the emission of this particle may go on; null: it is over with its last burst or event.</summary>
        public GraphNodeSnapshot? Reason(GraphNodeSnapshot particle)
        {
            if (ParticleEmission.TryStaticDefaults(particle.ChildGraph, out var rate, out _)) return rate == 0 ? null : particle;
            if (ParticleEmission.Stage(particle.ChildGraph)?.ChildGraph is not { } emission || emission.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "GroupOutputFloat").ToArray() is not [var output] ||
                !_inputs[output.Id].Any()) return particle;
            return Total(output, []);

            // The total only grows by bursts and events: sums and products of them with constants.
            GraphNodeSnapshot? Total(GraphNodeSnapshot node, HashSet<Guid> path)
            {
                var edges = _inputs[node.Id].ToArray();
                switch (EmissionBirths.Of(node))
                {
                    case EmissionBirths.Finite: return null;
                    case EmissionBirths.OnSignal: return Signal(node, null, []); // how many is read when the Signal comes, so it may be wired
                }
                switch (CpuParticleSchema.Name(node.Kind))
                {
                    case "Float" when edges.Length == 0:
                    case "EmitterRate" when edges.Length == 0 && Number(node, "rate") is 0 || Number(node, BurstTiming.Duration) > 0: return null;
                    case "GroupOutputFloat" or "Add" or "Multiply":
                        if (!path.Add(node.Id)) return particle;
                        var reason = edges.Select(edge => _nodes.TryGetValue(edge.SourceNodeId, out var source) ? Total(source, path) : particle)
                            .FirstOrDefault(item => item is not null);
                        path.Remove(node.Id);
                        return reason;
                    default: return particle;
                }
            }
        }

        // Null: a finite number of Signals comes out of this node.
        private GraphNodeSnapshot? Signal(GraphNodeSnapshot node, string? output, HashSet<Guid> path)
        {
            var kind = CpuParticleSchema.Name(node.Kind);
            if (kind is "OnStart" or "EmissionStart") return null;
            var ports = Through.Contains(kind) ? null : SignalPasses.Of(node.Kind, output);
            // A burst of a project that passes no Signal on comes with each Signal too.
            if (ports is { Count: 0 } && EmissionBirths.Of(node) == EmissionBirths.OnSignal)
                ports = [.. (GraphNodeDefinition.Find(node.Kind)!.InputPorts ?? []).Where(port => port.Category == GraphPortCategory.Signal).Select(port => port.Id)];
            if (ports is { Count: 0 } || !path.Add(node.Id)) return node;
            var edges = _inputs[node.Id].Where(edge => ports is null || edge.TargetPortId is null || ports.Contains(edge.TargetPortId)).ToArray();
            // Nothing is wired to it: a burst never comes. A lowered Signal of the game looks like a Signal without a wire.
            var reason = edges.Length == 0 && EmissionBirths.Of(node) != EmissionBirths.OnSignal && !_stageInputs.Contains(node.Id) ? node
                : edges.Select(edge => _nodes.TryGetValue(edge.SourceNodeId, out var source) ? Signal(source, edge.SourcePortId, path) : node)
                    .FirstOrDefault(item => item is not null);
            path.Remove(node.Id);
            return reason;
        }

        private static double? Number(GraphNodeSnapshot node, string id) =>
            node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;
        private static string? Text(GraphNodeSnapshot node, string id) =>
            node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
    }
}
