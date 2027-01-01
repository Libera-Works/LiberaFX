using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

public static class ParticleEmissionLowering
{
    // Keep GPU authoring scopes intact until the final host program is compiled.
    public static GraphSnapshot Lower(GraphSnapshot graph, bool gpu) => Lower(graph, gpu, null);

    // A Graph Group's content keeps its boundary nodes: they are resolved when the parent expands the group.
    // continuing: null for a scope; for the content of its Graph Groups the particles of the scope whose emission may go on.
    private static GraphSnapshot Lower(GraphSnapshot graph, bool gpu, IReadOnlySet<Guid>? continuing)
    {
        var groupContents = continuing is not null;
        continuing ??= EmissionEnds.Of(graph).Select(item => item.ParticleId).ToHashSet();
        var nodes = new List<GraphNodeSnapshot>();
        var contexts = new Dictionary<Guid, Guid[]>();
        var edges = graph.Connections.ToList();
        foreach (var original in graph.Nodes)
        {
            var node = original;
            if (ParticleEmission.IsContainer(node.Kind) && GpuParticleEditorService.IsGpu(node.Kind) == gpu &&
                (!gpu || !GpuParticleEditorService.ReadState(node).IsFluid) &&
                ParticleEmission.Stage(node.ChildGraph) is { ChildGraph: { } authored } stage)
            {
                var emission = EmissionTimingLowering.Lower(authored); // #346
                stage = stage with { ChildGraph = emission };
                IEnumerable<Guid> Contexts(GraphSnapshot scope) => scope.Nodes.SelectMany(n =>
                    TemporalValueSchema.IsContext(n.Kind) ? new[] { n.Id } :
                    n.Kind == GraphNodeKind.GraphGroup && n.ChildGraph is { } child ? Contexts(child) : []);
                contexts[node.Id] = Contexts(emission).ToArray();
                var groupDef = GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!;
                nodes.Add(stage with { Kind = groupDef.Kind, PortType = groupDef.PortType, PortCategory = groupDef.PortCategory });
                var output = emission.Nodes.Single(n => GroupBoundarySchema.IsOutput(n.Kind));
                for (var i = 0; i < edges.Count; ++i)
                {
                    var e = edges[i];
                    var input = emission.Nodes.FirstOrDefault(n => GroupBoundarySchema.IsInput(n.Kind) && ParticleEmission.PortId(n.Id) == e.TargetPortId);
                    if (e.TargetNodeId == node.Id && input is not null)
                        edges[i] = e with { TargetNodeId = stage.Id, TargetPortId = GroupBoundarySchema.InputPortId(input.Id) };
                }
                node = node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Where(n => n.Id != stage.Id).ToArray() } };
                var canContinue = continuing.Contains(original.Id);
                node = node with { Parameters = [.. node.Parameters ?? [],
                    new("liberafxEmissionCanContinue", "bool", JsonSerializer.SerializeToElement(canContinue))] };
                if (gpu)
                {
                    var one = ParticleEmission.Node("Float", ParticleEmission.DerivedId(stage.Id, "one"), 0, 0, ("value", 1));
                    nodes.Add(one);
                    // Store the resolved boundary IDs until GPU binding lowering, after authoring validation.
                    node = node with { Parameters = [.. node.Parameters ?? [],
                        new("liberafxEmissionTotal", "string", JsonSerializer.SerializeToElement(output.Id.ToString("D"))),
                        new("liberafxEmissionOne", "string", JsonSerializer.SerializeToElement(one.Id.ToString("D")))] };
                }
                else
                {
                    edges.Add(new(stage.Id, node.Id, "emitted", GroupBoundarySchema.OutputPortId(output.Id)));
                    node = node with { Parameters = [.. node.Parameters?.Where(p => p.Id is not "rate" and not "burst") ?? [],
                        new("rate", "float", JsonSerializer.SerializeToElement(0d)), new("burst", "int", JsonSerializer.SerializeToElement(0))] };
                }
            }
            // A nested Spawnable Group is its own scope: its CPU particles are lowered (and removed) when
            // that scope compiles, so the CPU pass must not leave their internal emission wires in it.
            else if (!ParticleEmission.IsContainer(node.Kind) && node.ChildGraph is { } nested &&
                     (gpu || node.Kind != GraphNodeKind.SpawnableGroup))
                node = node with { ChildGraph = Lower(nested, gpu, node.Kind == GraphNodeKind.GraphGroup ? continuing : null) };
            nodes.Add(node);
        }
        // Group contents stay unexpanded: the parent's GroupBoundaryLowering expands the group (and the
        // groups inside it) and needs the boundary nodes to map the group's ports.
        var flat = groupContents
            ? graph with { Nodes = nodes, Connections = edges }
            : GroupBoundaryLowering.Lower(graph with { Nodes = nodes, Connections = edges });
        flat = EmitterContextLowering.Lower(flat, contexts);
        if (groupContents) return flat; // The parent scope, which flattens this group, owns the lifecycle entry.
        // Emission Start shares its scope's lifecycle entry, preserving one OnStart per scope.
        var starts = flat.Nodes.Where(n => n.Kind.Value == "EmissionStart").ToArray();
        if (starts.Length == 0) return flat;
        var lifecycle = flat.Nodes.SingleOrDefault(n => n.Kind.Value == "OnStart") ??
            ParticleEmission.Node("OnStart", ParticleEmission.DerivedId(starts.OrderBy(n => n.Id).First().Id, "lifecycle"), 0, 0);
        var signalDef = GraphNodeDefinition.Find(GraphNodeKind.Signal)!;
        var lowered = flat with
        {
            Nodes = flat.Nodes.Select(n => n.Kind.Value == "EmissionStart" ? n with
                { Kind = signalDef.Kind, PortType = signalDef.PortType, PortCategory = signalDef.PortCategory } : n)
                .Concat(flat.Nodes.Any(n => n.Id == lifecycle.Id) ? [] : new[] { lifecycle }).ToArray(),
            Connections = flat.Connections.Select(e => starts.Any(n => n.Id == e.SourceNodeId)
                ? e with { SourcePortId = null } : e).Concat(starts.Select(n => new GraphConnectionSnapshot(lifecycle.Id, n.Id, null, "then"))).ToArray()
        };
        var destinations = lowered.Connections.Where(e => e.SourceNodeId == lifecycle.Id).ToArray();
        if (destinations.Length <= 1) return lowered;
        var resultNodes = lowered.Nodes.ToList();
        var resultEdges = lowered.Connections.Where(e => e.SourceNodeId != lifecycle.Id).ToList();
        var sourceId = lifecycle.Id;
        var sourcePort = "then";
        for (var i = 0; i < destinations.Length - 1; ++i)
        {
            // The CPU and GPU passes may both fan out from one OnStart: key the id by its destination.
            var sequence = ParticleEmission.Node("Sequence", ParticleEmission.DerivedId(lifecycle.Id,
                $"fanout:{destinations[i].TargetNodeId:N}:{destinations[i].TargetPortId}"), 0, 0);
            resultNodes.Add(sequence);
            resultEdges.Add(new(sourceId, sequence.Id, "signal", sourcePort));
            resultEdges.Add(destinations[i] with { SourceNodeId = sequence.Id, SourcePortId = "then_0" });
            sourceId = sequence.Id;
            sourcePort = "then_1";
        }
        resultEdges.Add(destinations[^1] with { SourceNodeId = sourceId, SourcePortId = sourcePort });
        return lowered with { Nodes = resultNodes, Connections = resultEdges };
    }
}
