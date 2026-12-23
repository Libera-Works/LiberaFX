using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #398: the Point Sets of an effect stand where the effect stands. Its root publishes the tagged ones, once, whatever groups
// it has; a Constrain Points card reads its Field at the same place in the root and in a Spawnable Group.
internal static partial class WorldFieldTests
{
    private static readonly string[] GroupContents = ["only Life Time", "CPU particles", "GPU particles"];

    /// <summary>The eight combinations of the issue, played: a tagged Point Set or none, without a group and with groups of
    /// each kind. Another effect counts the same points each time, also in a group of a group and in a placed effect.</summary>
    private static void PointSetScopes()
    {
        var wrong = new List<string>();
        foreach (var tagged in new[] { true, false })
        {
            var alone = Points(PointSetPublisher(tagged, null, 0));
            Require(tagged ? alone > 100 : alone == 0, $"Tagged {tagged}, no group: the other effect collects {alone} points.");
            foreach (var content in GroupContents)
                foreach (var groups in new[] { 1, 3 })
                {
                    var effect = PointSetPublisher(tagged, content, groups);
                    Look(alone, $"Tagged {tagged}, {groups} groups with {content}", effect);
                    Look(alone, $"Tagged {tagged}, {groups} groups with {content}, placed", EffectNodePlayTests.Parent(new(Path.GetFullPath("scopes.lfxproj"), effect, "1", [])));
                }
            var outer = Node("SpawnableGroup") with { ChildGraph = Started([PointSetGroup("CPU particles")]) };
            Look(alone, $"Tagged {tagged}, a group in a group", WithNodes(PointSetPublisher(tagged, null, 0), Started([outer])));
        }
        Require(wrong.Count == 0, string.Join(Environment.NewLine, wrong));

        void Look(double expected, string what, GraphSnapshot graph)
        {
            try
            {
                var seen = Points(graph);
                if (seen != expected) wrong.Add($"{what}: {seen} points, {expected} without a group.");
            }
            catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException) { wrong.Add($"{what}: {exception.Message}"); }
        }
        static double Points(GraphSnapshot publisher)
        {
            var crystal = Crystal();
            using var world = new FieldWorld(RibbonTestGraphs.Direct(crystal), publisher);
            for (var step = 0; step < 4; step++) world.Step(step * .1, step == 0 ? 0 : .1);
            return world.Color(0, Guid.Empty, crystal.Nodes.Single(node => node.Name == "Crystal").Id)[3];
        }
    }

    // CpuMeshSurface's Point Set and `groups` groups that start with the effect.
    private static GraphSnapshot PointSetPublisher(bool tagged, string? content, int groups)
    {
        var sample = ParticleSamples.Create("CpuMeshSurface");
        var graph = sample with
        {
            Nodes = [.. sample.Nodes.Select(node => node.Kind != GraphLayers.AttributeKind ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = [.. node.ChildGraph.Nodes.Select(card => card.Kind.Value == PointSetTable.OutputKind ? card with { Parameters = GraphLayers.WithTags(card.Parameters, tagged ? ["Ki"] : []) } : card)]
                }
            })]
        };
        return groups == 0 ? graph : WithNodes(graph, Started([.. Enumerable.Range(0, groups).Select(_ => PointSetGroup(content!))]));
    }

    private static GraphNodeSnapshot PointSetGroup(string content) => Node("SpawnableGroup") with
    {
        ChildGraph = new([Node("LifeTime", Parameter("seconds", "float", 5d)), .. content switch
        {
            "CPU particles" => [System("In", (_, _, _, _) => { }, (_, _, _, _) => { })],
            "GPU particles" => [GpuKi().Nodes.First(node => node.Kind.Value == "GpuParticle")],
            _ => Array.Empty<GraphNodeSnapshot>()
        }], [])
    };

    // On Start spawns every one of the groups.
    private static GraphSnapshot Started(GraphNodeSnapshot[] groups)
    {
        var start = Node("OnStart");
        var each = Node("Sequence", Parameter("outputs", "int", Math.Max(2, groups.Length)));
        return new([start, each, .. groups], [new(start.Id, each.Id, "signal", "then"), .. groups.Select((group, index) => new GraphConnectionSnapshot(each.Id, group.Id, "spawn", "then_" + index))]);
    }

    private static GraphSnapshot WithNodes(GraphSnapshot graph, GraphSnapshot more) =>
        graph with { Nodes = [.. graph.Nodes, .. more.Nodes], Connections = [.. graph.Connections, .. more.Connections] };

    /// <summary>The rubber band without gravity, pulled by a Field that stands at the world's origin: particles that sit on its
    /// points see it pulled when the effect is there and at rest when it is far away, at the root, in a group, in a group of
    /// a group and in a placed effect.</summary>
    private static void ConstraintFieldScopes()
    {
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        var reader = BandReader();
        var outer = Node("SpawnableGroup") with { Name = "Outer", ChildGraph = Started([Node("SpawnableGroup") with { ChildGraph = new([BandReader()], []) }]) };
        var group = Node("SpawnableGroup") with { ChildGraph = new([BandReader()], []) };
        // The Field stands at the effect's origin. The effect that is played keeps that origin when its owner goes away; a
        // placed effect has its origin where it was placed (#377), as an effect alone that starts at its owner.
        var root = PulledBand(new([reader], []));
        var (near, far) = (Reach(root, 0), Reach(root, 50));
        Require(near > far + .05, $"The Field pulls the band at the origin and not far away ({near:0.###}, {far:0.###}).");
        var started = new[] { false, true }.ToDictionary(local => local, local => Reach(PulledBand(new([reader], []), local), 50, atOwner: true));
        Require(started.Values.All(value => value > far + .05), $"An effect that starts far away has its Field there ({started[false]:0.###}, {started[true]:0.###}).");
        GraphSnapshot Placed(string file, GraphSnapshot effect) => EffectNodePlayTests.Parent(new(Path.GetFullPath(file), effect, "1", []));
        var cases = new (string Name, double Away, GraphSnapshot Graph)[]
        {
            ("a group", far, PulledBand(Started([group]))),
            ("a group in a group", far, PulledBand(Started([outer]))),
            ("a placed effect", started[false], Placed("band.lfxproj", PulledBand(new([reader], [])))),
            ("a group in a placed effect", started[false], Placed("grouped.lfxproj", PulledBand(Started([group])))),
            ("a placed effect with a Local Field", started[true], Placed("local.lfxproj", PulledBand(new([reader], []), local: true))),
            ("a group in a placed effect with a Local Field", started[true], Placed("localgrouped.lfxproj", PulledBand(Started([group]), local: true))),
        };
        var wrong = new List<string>();
        foreach (var (name, expected, graph) in cases)
        {
            try
            {
                var (here, away) = (Reach(graph, 0), Reach(graph, 50));
                if (!(Math.Abs(here - near) <= 1e-3 && Math.Abs(away - expected) <= 1e-3)) // NaN: no particles
                    wrong.Add($"{name}: the band reaches {here:0.####} at the origin and {away:0.####} far away; alone {near:0.####} and {expected:0.####}.");
            }
            catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException) { wrong.Add($"{name}: {exception.GetType().Name} {exception.Message}"); }
        }
        Require(wrong.Count == 0, "A Constraint reads its Field: " + string.Join(Environment.NewLine, wrong));

        // How high the band is, half a second after the start.
        double Reach(GraphSnapshot graph, double x, bool atOwner = false) =>
            EffectNodePlayTests.Points(graph, EffectNodePlayTests.Translation([x, 0, 0]), library, atOwner: atOwner)[0].Select(point => point[1]).DefaultIfEmpty(double.NaN).Max();
    }

    private static GraphSnapshot PulledBand(GraphSnapshot more, bool local = false)
    {
        var sample = ParticleSamples.Create(ParticleSamples.RubberBandName);
        var graph = WithNodes(sample with
        {
            FixedSeed = 1,
            Nodes = [.. sample.Nodes.Select(node => node.Kind != GraphLayers.AttributeKind ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = [.. node.ChildGraph.Nodes.Select(card => card.Kind.Value != PointSetConstraintCompilation.Kind ? card : card with
                    {
                        Parameters = [.. card.Parameters!.Where(item => item.Id is not ("gravity" or "field" or "fieldStrength")), Parameter("gravity", "vector3", new double[3]),
                            Parameter("field", "string", "Pull"), Parameter("fieldStrength", "float", 10d)]
                    })]
                }
            })]
        }, more);
        var pull = Kind("WorldFieldPublishAttractor", "Pull", ("offset", new[] { 0d, 3, 0 }), ("radius", 6d), ("strength", 2d));
        return local ? WithLocal(graph, [], [pull]) : WithField(graph, pull);
    }

    // Particles that stay on the band's points.
    private static GraphNodeSnapshot BandReader() => System("On the band", (_, output, nodes, edges) =>
    {
        var sample = Node("PointSetSample", Parameter("pointSet", "string", ParticleSamples.RubberBandSet), Parameter("domain", "string", "vertex"));
        nodes.Add(sample);
        edges.Add(new(sample.Id, output.Id, "location", "location"));
    }, (stage, output, nodes, edges) =>
    {
        var input = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var read = Node("PointSetRead", Parameter("pointSet", "string", ParticleSamples.RubberBandSet));
        nodes.Add(read);
        edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "position");
        edges.AddRange([new(input.Id, read.Id, "location", "location"), new(read.Id, output.Id, "position", "Position")]);
    }, burst: 1024);
}
