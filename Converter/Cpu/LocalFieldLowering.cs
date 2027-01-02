using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The one place where the Field graphs (the World Field graph and each scope's Local Field graph, #120, #183) are split for
/// compilation. They hold three kinds of nodes:
/// <list type="bullet">
/// <item>Field kinds (Primitive, Procedural, Composite, SDF, Derived, Particle Field). They become rows of the effect's
/// one Field table (<see cref="WorldFieldTable"/>); the container is removed after that.</item>
/// <item>Field providers that run as GPU work of their scope (Fluid 2D, Fluid 3D) or are lowered into the GPU particles
/// that read them (Flow Map Field), with the matrix nodes that place them (Owner Matrix, Transform, Compose, Multiply).</item>
/// <item>Nodes that give a number of a card (docs/design/field-inputs.md): math, time, Game Inputs, names of the graph around.</item>
/// </list>
/// This pass moves the providers, and every node that feeds them or a number, with the wires between them, into the graph that
/// owns the Field graph, keeping node ids. There each wired number gets a node of its own with an id made from the card's
/// (<see cref="WorldFieldTable.NumberNode"/>), which Core reads. A name that the Field graph declares itself wins over the same name outside. A fluid is also a Field (#455): it leaves a row node with its id, and the
/// wires from its Field output stay on that. The wire into its pin Pushed by becomes a parameter of the fluid
/// (<see cref="FluidPushes"/>). Everything after it (GPU programs, Flow Map lowering, Owner Matrix routing)
/// sees the providers where a scope's GPU work lives, and the Field table reads only Field kinds.
/// </summary>
public static class LocalFieldLowering
{
    /// <summary>Returns the graph unchanged when no Field graph holds a provider, a wired number or a reroute.</summary>
    public static GraphSnapshot Hoist(GraphSnapshot root) => Scope(root);

    /// <summary>The wires into the pins of cards that take a number.</summary>
    private static bool IsNumber(GraphConnectionSnapshot edge, IReadOnlyDictionary<Guid, string> kinds) =>
        kinds.TryGetValue(edge.TargetNodeId, out var kind) && WorldFieldTable.IsNumberPin(kind, edge.TargetPortId);

    private static bool IsSplit(GraphSnapshot fields)
    {
        if (fields.Nodes.Any(node => LocalFieldScopes.IsProvider(node.Kind) || RerouteLowering.IsAnyRerouteKind(node.Kind.Value))) return true;
        var kinds = fields.Nodes.ToDictionary(node => node.Id, node => node.Kind.Value);
        return fields.Connections.Any(edge => IsNumber(edge, kinds));
    }

    /// <summary>The Game Inputs in the Field graphs of an effect that is placed in another one go to its root, where they become pins of its
    /// node. The Field graph reads them by a name that nobody else has.</summary>
    public static GraphSnapshot LiftInputs(GraphSnapshot graph)
    {
        var outer = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.ChildGraph is not { } child) return node;
            if (node.Kind != GraphLayers.LocalFieldKind && node.Kind != GraphLayers.FieldKind)
                return InnerGameIoLowering.IsPlace(node.Kind) && LiftInputs(child) is var lifted && !ReferenceEquals(lifted, child) ? node with { ChildGraph = lifted } : node;
            var inputs = child.Nodes.Where(item => InnerGameIoLowering.IsCard(item.Kind)).Select(item => item.Id).ToHashSet();
            if (inputs.Count == 0) return node;
            return node with
            {
                ChildGraph = child with
                {
                    Nodes = child.Nodes.Select(item =>
                    {
                        if (!inputs.Contains(item.Id)) return item;
                        var name = ("name", "string", (object)$"{item.Name} {item.Id:N}");
                        var declared = CpuEmitterMatrixLowering.Node("NamedRerouteDeclaration", CpuEmitterMatrixLowering.Id(item.Id, "field-input"), name);
                        outer.Add(item);
                        outer.Add(declared);
                        edges.Add(new(item.Id, declared.Id, "in", "value"));
                        return CpuEmitterMatrixLowering.Node("NamedRerouteUsage", CpuEmitterMatrixLowering.Id(item.Id, "field-input-use"), name) with { X = item.X, Y = item.Y };
                    }).ToArray(),
                    Connections = child.Connections.Select(edge => inputs.Contains(edge.SourceNodeId)
                        ? edge with { SourceNodeId = CpuEmitterMatrixLowering.Id(edge.SourceNodeId, "field-input-use"), SourcePortId = "out" } : edge).ToArray()
                }
            };
        }).ToArray();
        return nodes.SequenceEqual(graph.Nodes) ? graph : graph with { Nodes = [.. nodes, .. outer], Connections = [.. graph.Connections, .. edges] };
    }

    private static GraphSnapshot Scope(GraphSnapshot graph)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            if ((node.Kind == GraphLayers.LocalFieldKind || node.Kind == GraphLayers.FieldKind) && node.ChildGraph is { } authored && IsSplit(authored))
            {
                var local = RerouteLowering.Lower(FlowMapFluid.Lower(authored), keepOuterNames: true);
                var kinds = local.Nodes.ToDictionary(item => item.Id, item => item.Kind.Value);
                var numbers = local.Connections.Where(edge => IsNumber(edge, kinds)).ToArray();
                var wired = numbers.ToLookup(edge => edge.TargetNodeId, edge => edge.TargetPortId!);
                var moved = Moved(local, kinds);
                var fluids = local.Nodes.Where(item => WorldFieldTable.IsFluid(item.Kind.Value)).Select(item => item.Id).ToHashSet();
                string Name(Guid id) => local.Nodes.FirstOrDefault(item => item.Id == id)?.Name ?? "?";
                foreach (var edge in local.Connections.Where(edge => !FluidPushes.IsPin(edge, fluids) && !IsNumber(edge, kinds) && moved.Contains(edge.SourceNodeId) != moved.Contains(edge.TargetNodeId) &&
                             !(fluids.Contains(edge.SourceNodeId) && edge.SourcePortId == WorldFieldTable.FluidPort)))
                    throw new InvalidDataException(
                        $"The wire from '{Name(edge.SourceNodeId)}' ({edge.SourcePortId}) to '{Name(edge.TargetNodeId)}' ({edge.TargetPortId}) in the Local Field graph joins a Field and a node that gives a value. Only the Field output of a fluid connects to a Field; a value connects to a pin that takes a number.");
                nodes.Add(node with
                {
                    ChildGraph = local with
                    {
                        Nodes = local.Nodes.Where(item => !moved.Contains(item.Id) || fluids.Contains(item.Id))
                            .Select(item => fluids.Contains(item.Id) ? FluidRow(item) : item)
                            .Select(item => wired.Contains(item.Id) ? WorldFieldTable.WithWired(item, wired[item.Id].ToArray()) : item).ToArray(),
                        Connections = local.Connections.Where(edge => !moved.Contains(edge.TargetNodeId) && !IsNumber(edge, kinds)).ToArray()
                    }
                });
                nodes.AddRange(local.Nodes.Where(item => moved.Contains(item.Id)).Select(item =>
                    local.Connections.Where(edge => edge.TargetNodeId == item.Id && FluidPushes.IsPin(edge, fluids))
                        .Aggregate(item, (fluid, edge) => FluidPushes.WithWire(fluid, edge.TargetPortId!, edge.SourceNodeId))));
                edges.AddRange(local.Connections.Where(edge => moved.Contains(edge.TargetNodeId) && !FluidPushes.IsPin(edge, fluids) && !IsNumber(edge, kinds)));
                foreach (var edge in numbers)
                {
                    var type = GraphNodeDefinition.ByKind[new(kinds[edge.TargetNodeId])].GetInputPortType(edge.TargetPortId)!;
                    var end = CpuEmitterMatrixLowering.Node(type, WorldFieldTable.NumberNode(edge.TargetNodeId, edge.TargetPortId!));
                    nodes.Add(end);
                    edges.Add(edge with { TargetNodeId = end.Id, TargetPortId = null });
                }
                changed = true;
                continue;
            }
            // Local Field graphs sit in the root and in Spawnable Groups only (GraphLayers.Validate); a Spawnable Group
            // can sit inside a Graph Group.
            if ((node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup) && node.ChildGraph is { } child && Scope(child) is var lowered && !ReferenceEquals(lowered, child))
            {
                nodes.Add(node with { ChildGraph = lowered });
                changed = true;
                continue;
            }
            nodes.Add(node);
        }
        return changed ? graph with { Nodes = nodes, Connections = edges } : graph;
    }

    private static GraphNodeSnapshot FluidRow(GraphNodeSnapshot fluid) =>
        new(fluid.Id, new(WorldFieldTable.FluidRowKind), fluid.Name, fluid.X, fluid.Y, "Field", fluid.PortCategory, Parameters:
            (fluid.Parameters ?? []).Where(parameter => parameter.Id == WorldFieldTable.FluidStrengthParameter).ToArray());

    // The providers and every node that places them or gives a number. The Field that pushes a fluid stays. A name of the graph around goes
    // with them even when nothing uses it: here nobody declares it.
    private static HashSet<Guid> Moved(GraphSnapshot local, IReadOnlyDictionary<Guid, string> kinds)
    {
        var moved = local.Nodes.Where(item => LocalFieldScopes.IsProvider(item.Kind) || item.Kind.Value == "NamedRerouteUsage").Select(item => item.Id)
            .Concat(local.Connections.Where(edge => IsNumber(edge, kinds)).Select(edge => edge.SourceNodeId)).ToHashSet();
        var fluids = local.Nodes.Where(item => WorldFieldTable.IsFluid(item.Kind.Value)).Select(item => item.Id).ToHashSet();
        var incoming = local.Connections.Where(edge => !FluidPushes.IsPin(edge, fluids)).ToLookup(edge => edge.TargetNodeId);
        var pending = new Stack<Guid>(moved);
        while (pending.TryPop(out var id))
            foreach (var edge in incoming[id])
                if (moved.Add(edge.SourceNodeId)) pending.Push(edge.SourceNodeId);
        return moved;
    }
}
