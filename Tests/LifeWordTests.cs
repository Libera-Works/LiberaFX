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

    /// <summary>A node of a project with the word is asked as a standard one; without it, a Signal starts there.</summary>
    public static void ProjectPasses()
    {
        const string go = "{ \"id\": \"go\", \"name\": \"Go\", \"portType\": \"Signal\", \"category\": \"Signal\" }, { \"id\": \"stop\", \"name\": \"Stop\", \"portType\": \"Signal\", \"category\": \"Signal\" }";
        static string Out(string id, string word) => $"{{ \"id\": \"{id}\", \"name\": \"{id}\", \"portType\": \"Signal\", \"category\": \"Signal\"{word} }}";
        Same("Nodes of a project that only pass a Signal on", Project(("PassesNone", "", go, Out("then", ""), ""),
            ("PassesOne", "", go, Out("then", ", \"passes\": [\"go\"]") + ", " + Out("own", ""), "")).SelectMany(PassedBy), "PassesOne.go>then");
    }

    /// <summary>Definitions as a project has them, in files: name, words, inputs, outputs, and what follows.</summary>
    private static IReadOnlyList<GraphNodeDefinition> Project(params (string Name, string Words, string Inputs, string Outputs, string More)[] nodes)
    {
        var folder = Directory.CreateTempSubdirectory("liberafx-life-words-").FullName;
        try
        {
            foreach (var (name, words, inputs, outputs, more) in nodes)
                File.WriteAllText(Path.Combine(folder, name + ".json"), $$"""
                    { "schemaVersion": 1, "typeId": "{{Guid.NewGuid():D}}", "namespace": "LifeWords", "kind": "{{name}}", "name": "{{name}}", "group": "Words",
                      "portType": "Float", "portCategory": "Parameter", {{words}} "inputPorts": [{{inputs}}]{{(outputs.Length == 0 ? "" : $", \"outputPorts\": [{outputs}]")}}{{more}} }
                    """);
            var loaded = GraphNodeDefinition.LoadDirectory(folder, out var warnings);
            if (loaded.Count != nodes.Length || warnings.Count != 0) throw new InvalidOperationException("Nodes of a project: " + string.Join("; ", warnings));
            return loaded;
        }
        finally { Directory.Delete(folder, true); }
    }

    private static IEnumerable<string> PassedBy(GraphNodeDefinition kind) =>
        from input in kind.InputPorts ?? [] where input.Category == GraphPortCategory.Signal
        from output in kind.OutputPorts ?? [] where output.Category == GraphPortCategory.Signal
        where Ends(stage =>
        {
            var (start, node, burst) = (FinishFixtures.Node("OnStart"), New(kind), FinishFixtures.Node("EmissionBurst"));
            return ([start, node, burst], [new(start.Id, node.Id, input.Id, "then"), new(node.Id, burst.Id, "signal", output.Id), new(burst.Id, stage, null, "value")]);
        })
        select $"{kind.TypeName}.{input.Id}>{output.Id}";

    /// <summary>The same for the births of a project's nodes.</summary>
    public static void ProjectBirths()
    {
        const string choice = ", \"parameters\": [{ \"id\": \"how\", \"name\": \"How\", \"type\": \"string\", \"defaultValue\": \"rate\", \"editor\": { \"kind\": \"choices\", \"choices\": [{ \"value\": \"rate\", \"name\": \"Rate\" }, { \"value\": \"once\", \"name\": \"Once\" }] } }]";
        const string signal = "{ \"id\": \"go\", \"name\": \"Go\", \"portType\": \"Signal\", \"category\": \"Signal\" }", value = "{ \"id\": \"value\", \"name\": \"Value\" }";
        var nodes = Project(("BirthsNone", "", "", value, ""), ("BirthsEndless", "\"births\": \"endless\",", "", value, ""), ("BirthsFinite", "\"births\": \"finite\",", "", value, ""),
            ("BirthsWhen", "\"births\": \"finite\", \"birthsWhen\": { \"parameter\": \"how\", \"equals\": \"once\" },", "", value, choice), ("BirthsOnSignal", "\"births\": \"onSignal\",", signal, value, ""));
        Same("Births of a project that are over", nodes.SelectMany(BornBy), "BirthsFinite BirthsOnSignal BirthsWhen.how=once");
        var burst = nodes.Single(node => node.TypeName == "BirthsOnSignal");
        bool After(string sender, string output) => Ends(stage =>
        {
            var (from, node) = (FinishFixtures.Node(sender), New(burst));
            return ([from, node], [new(from.Id, node.Id, "go", output), new(node.Id, stage, null, "value")]);
        });
        if (!After("OnStart", "then") || After("LoopClock", "signal")) throw new InvalidOperationException("A burst of a project is over with its last Signal.");
    }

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
        Same("Nodes that stand for themselves", Standing(Standard), "CollideBox CollideField CollidePlane CollideSphere CpuParticleWorldField EmitFromShape PointSetCurveFollow");
        // A card of the Attribute Graph only is never in a stage: the line after this one asks for its Point Set.
        Same("Outputs that have a place", Placing(Standard.Where(kind => kind.Places.Usable.Any(place => place != NodePlace.Attribute))), "CpuParticleEmitterInput.matrix CpuParticleInputVector3 CpuParticleInputVector4 EmitterContext.matrix EmitterContext.previousMatrix");
        Same("Point Sets in the world", Sets(Standard.Where(kind => kind.Places.IsUsable(NodePlace.Attribute))), "PointSetEvents PointSetExternalPoints PointSetParticles");

        // The same for the nodes of a project.
        const string value = "{ \"id\": \"value\", \"name\": \"Value\" }", matrix = "{ \"id\": \"matrix\", \"name\": \"Matrix\" }";
        const string follow = ", \"parameters\": [{ \"id\": \"follow\", \"name\": \"Follow\", \"type\": \"bool\", \"defaultValue\": FOLLOW }]";
        static string Out(string id, string space) => $"{{ \"id\": \"{id}\", \"name\": \"{id}\", \"space\": \"{space}\" }}";
        const string when = "\"space\": \"emitter\", \"spaceWhen\": { \"parameter\": \"follow\", \"equals\": true },";
        var nodes = Project(("SpaceNone", "", "", value, ""), ("SpaceEffect", "\"space\": \"effect\",", "", value, ""), ("SpaceEmitter", "\"space\": \"emitter\",", "", value, ""),
            ("SpaceWhen", when, "", value, follow.Replace("FOLLOW", "true")), ("SpaceWhenNot", when, "", value, follow.Replace("FOLLOW", "false")),
            ("SpaceUnlessWired", "\"space\": \"emitter\", \"spaceUnlessWired\": \"matrix\",", matrix, value, ""),
            ("SpaceWorldOnly", "\"space\": \"world\",", "", "", ""), ("SpaceOutputs", "", "", $"{Out("placed", "world")}, {Out("moved", "emitter")}, {value}", ""));
        Same("Nodes of a project that stand for themselves", Standing(nodes), "SpaceEffect SpaceEmitter SpaceUnlessWired SpaceWhen");
        Same("Outputs of a project that have a place", Placing(nodes), "SpaceOutputs.moved SpaceOutputs.placed SpaceWorldOnly");
        Same("Point Sets of a project in the world", Sets(nodes), "SpaceOutputs SpaceWorldOnly");
        var wired = EmitterMatrixHintTests.InSpawn(EmitterMatrixHintTests.InSpawn(still, New(nodes.Single(node => node.TypeName == "SpaceUnlessWired"))), FinishFixtures.Node("MatrixCompose"));
        wired = wired with { ChildGraph = wired.ChildGraph! with { Nodes = [.. wired.ChildGraph.Nodes.Select(stage => stage.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind == nodes.Single(kind => kind.TypeName == "SpaceUnlessWired").Kind) is not { } card ? stage
            : stage with { ChildGraph = stage.ChildGraph with { Connections = [.. stage.ChildGraph.Connections, new(stage.ChildGraph.Nodes.Single(node => node.Kind.Value == "MatrixCompose").Id, card.Id, "matrix", "value")] } })] } };
        if (Quiet(wired)) throw new InvalidOperationException("A matrix of its own takes the place of the Emitter Matrix.");

        IEnumerable<string> Standing(IEnumerable<GraphNodeDefinition> kinds) => kinds.Where(kind => Quiet(EmitterMatrixHintTests.InSpawn(still, New(kind)))).Select(kind => kind.TypeName);
        IEnumerable<string> Placing(IEnumerable<GraphNodeDefinition> kinds) => kinds.Where(kind => !Quiet(EmitterMatrixHintTests.InSpawn(still, New(kind)))).SelectMany(kind =>
            (kind.OutputPorts?.Select(port => port.Id) ?? [(string?)null]).Where(port => Quiet(EmitterMatrixHintTests.InSpawn(still, New(kind), port, toPosition: true)))
            .Select(port => port is null ? kind.TypeName : $"{kind.TypeName}.{port}"));
        IEnumerable<string> Sets(IEnumerable<GraphNodeDefinition> kinds) => kinds.Where(kind => Quiet(FromSet(still, kind, out var attributes), attributes)).Select(kind => kind.TypeName);
        bool Quiet(GraphNodeSnapshot system, params GraphNodeSnapshot[] more)
        {
            var graph = new GraphSnapshot([owner, system, .. more], [new(owner.Id, system.Id, "emitterMatrix", "value")]);
            return !EmitterMatrixHints.Of(graph, () => graph).Any();
        }
    }

    private static GraphNodeSnapshot FromSet(GraphNodeSnapshot still, GraphNodeDefinition kind, out GraphNodeSnapshot attributes)
    {
        var (points, set) = (New(kind), FinishFixtures.Node(PointSetTable.OutputKind, FinishFixtures.Parameter("name", "string", "Places")));
        attributes = FinishFixtures.Node(GraphLayers.AttributeLayerKind) with { ChildGraph = new([points, set], [new(points.Id, set.Id, "points", kind.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null)]) };
        return EmitterMatrixHintTests.InSpawn(still, FinishFixtures.Node("PointSetSample", FinishFixtures.Parameter("pointSet", "string", "Places")), null, toPosition: true);
    }
}
