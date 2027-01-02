using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #648: what "passes", "births" and "space" decide, asked of every standard node and not read from its file: when an emission is over by itself
/// (<see cref="EmissionEnds"/>) and which particles are where they belong without the Emitter Matrix (<see cref="EmitterMatrixHints"/>).
/// </summary>
internal static class LifeWordTests
{
    private static IEnumerable<GraphNodeDefinition> Standard => GraphNodeDefinition.Core.Where(node => !node.IsInternalRuntime);
    private static void Same(string what, IEnumerable<string> found, string expected)
    {
        var said = string.Join(" ", found.Order(StringComparer.Ordinal));
        if (said != expected) throw new InvalidOperationException($"{what}:\n  {said}\nand not\n  {expected}");
    }

    /// <summary>On Start goes through the node to a Burst: is the emission over?</summary>
    public static void Passes() => Same("Nodes that only pass a Signal on", Standard.SelectMany(PassedBy),
        "Branch.signal>whenFalse Branch.signal>whenTrue Delay.signal>then EmissionBurst.signal>signal QualityBranch.signal>whenFalse QualityBranch.signal>whenTrue Sequence.signal>then_0 Sequence.signal>then_1 " +
        "SignalAnd.a>signal SignalAnd.b>signal SignalCaptureVector4.signal>signal SignalOr.a>signal SignalOr.b>signal");

    private static IEnumerable<string> PassedBy(GraphNodeDefinition kind) =>
        from input in kind.InputPorts ?? [] where input.Category == GraphPortCategory.Signal
        from output in kind.OutputPorts ?? [] where output.Category == GraphPortCategory.Signal
        where Ends(stage =>
        {
            var (start, node, burst) = (FinishFixtures.Node("OnStart"), New(kind), FinishFixtures.Node("EmissionBurst"));
            return ([start, node, burst], [new(start.Id, node.Id, input.Id, "then"), new(node.Id, burst.Id, "signal", output.Id), new(burst.Id, stage, null, "value")]);
        })
        select $"{kind.TypeName}.{input.Id}>{output.Id}";

    /// <summary>The node alone gives the number of births: is the emission over? Each value that is a choice is tried too.</summary>
    public static void Births() => Same("Births that are over by themselves", Standard.SelectMany(BornBy),
        "Add BurstPerEvent EmissionBurst Float Multiply PointSetCount.domain=events");

    private static IEnumerable<string> BornBy(GraphNodeDefinition kind)
    {
        if (kind.PortCategory != GraphPortCategory.Parameter || kind.Sink()) yield break;
        bool With(params NodeParameterSnapshot[] values)
        {
            return Ends(stage =>
            {
                var node = New(kind) with { Parameters = values };
                return ([node], [new(node.Id, stage, null, kind.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null)]);
            });
        }
        if (With()) yield return kind.TypeName;
        else
            foreach (var value in kind.Parameters)
                foreach (var choice in value.Editor?.Choices ?? [])
                    if (With(new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(choice.Value)))) yield return $"{kind.TypeName}.{value.Id}={choice.Value}";
    }

    private static bool Sink(this GraphNodeDefinition kind) => kind.OutputPorts is { Count: 0 };
    private static GraphNodeSnapshot New(GraphNodeDefinition kind) => new(Guid.NewGuid(), kind.Kind, kind.Name, 0, 0, kind.PortType, kind.PortCategory);

    /// <summary>Whether a particle with this Emission is over by itself. The function gets the output of the stage.</summary>
    private static bool Ends(Func<Guid, (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges)> emission)
    {
        var system = FinishFixtures.Node("CpuParticle");
        var stage = ParticleEmission.Create(system.Id, 0, 0);
        var output = stage.ChildGraph!.Nodes.Single(node => node.Kind.Value == "GroupOutputFloat");
        var (nodes, edges) = emission(output.Id);
        system = system with { ChildGraph = new([stage with { ChildGraph = new([.. nodes, output], edges) }], []) };
        return EmissionEnds.Of(new([system], [])).Count == 0;
    }

    /// <summary>Which nodes and outputs of a stage, and which Point Sets, leave the unread Emitter Matrix without a hint.</summary>
    public static void Space()
    {
        var still = WaitForSignalTests.System(3, false);
        var owner = FinishFixtures.Node(OwnerMatrixLowering.KindName);
        bool Quiet(GraphNodeSnapshot system, params GraphNodeSnapshot[] more)
        {
            var graph = new GraphSnapshot([owner, system, .. more], [new(owner.Id, system.Id, "emitterMatrix", "value")]);
            return !EmitterMatrixHints.Of(graph, () => graph).Any();
        }
        Same("Nodes that stand for themselves", Standard.Where(kind => Quiet(EmitterMatrixHintTests.InSpawn(still, New(kind)))).Select(kind => kind.TypeName),
            "CollideBox CollideField CollidePlane CollideSphere CpuParticleWorldField EmitFromShape PointSetCurveFollow");
        // A card of the Attribute Graph only is never in a stage: the line after this one asks for its Point Set.
        Same("Outputs that have a place", Standard.Where(kind => kind.Places.Usable.Any(place => place != NodePlace.Attribute)).Where(kind => !Quiet(EmitterMatrixHintTests.InSpawn(still, New(kind)))).SelectMany(kind =>
                (kind.OutputPorts?.Select(port => port.Id) ?? [(string?)null]).Where(port => Quiet(EmitterMatrixHintTests.InSpawn(still, New(kind), port, toPosition: true)))
                .Select(port => port is null ? kind.TypeName : $"{kind.TypeName}.{port}")),
            "CpuParticleEmitterInput.matrix CpuParticleInputVector3 CpuParticleInputVector4 EmitterContext.matrix EmitterContext.previousMatrix");
        Same("Point Sets in the world", Standard.Where(kind => Quiet(FromSet(still, kind, out var attributes), attributes)).Select(kind => kind.TypeName),
            "PointSetEvents PointSetExternalPoints PointSetParticles");
    }

    private static GraphNodeSnapshot FromSet(GraphNodeSnapshot still, GraphNodeDefinition kind, out GraphNodeSnapshot attributes)
    {
        var (points, set) = (New(kind), FinishFixtures.Node(PointSetTable.OutputKind, FinishFixtures.Parameter("name", "string", "Places")));
        attributes = FinishFixtures.Node(GraphLayers.AttributeLayerKind) with { ChildGraph = new([points, set], [new(points.Id, set.Id, "points", kind.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null)]) };
        return EmitterMatrixHintTests.InSpawn(still, FinishFixtures.Node("PointSetSample", FinishFixtures.Parameter("pointSet", "string", "Places")), null, toPosition: true);
    }
}
