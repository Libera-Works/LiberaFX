using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #552: Curve uniform spreads the particles born in one step. With a rate they stand in a few columns (CpuGlowTrails and CpuTrailLights did, until
// c936d3039b), so the particle, its Spawn stage and the Point Set Sample say so. A burst alone does not, and no bundled sample has the two together.
internal static class CurveUniformHintTests
{
    private const string Pick = "let where = pointSetSample(\"Loop:PICK\", 0); @Position = pointSetRead(\"Position\", where); @Velocity = float3(0, 0, 0); @Lifetime = 1; @Size = float2(1, 1); @Color = float4(1, 1, 1, 1);";
    private const string Still = "@Color.a = 1 - saturate(@Age / @Lifetime);";

    public static void Run()
    {
        var wrong = new List<string>();
        void Check(string name, GraphSnapshot graph, bool expected)
        {
            var found = CurveUniformHints.Of(graph).ToArray();
            if (found.Length != (expected ? 1 : 0)) wrong.Add($"{name}: {found.Length} hint(s), {(expected ? 1 : 0)} expected");
            // The list on the first level says the same, on the card that holds the particle.
            var level = new GraphWorkspaceViewModel(new UndoRedoManager());
            level.InitializeFromSnapshot(graph);
            var shown = Shown(level);
            if (shown.Length != found.Length || found.Length == 1 && (shown[0].Node.Id != found[0].Path[0] || !shown[0].Node.HasDiagnostics))
                wrong.Add($"{name}: the Problems list has {shown.Length} of it: {string.Join("; ", shown.Select(problem => problem.Node.Name))}");
        }

        GraphSnapshot Cpu(string pick, double rate, int burst = 0)
        {
            var root = new ParticleSamples.Builder();
            root.System(false, burst, rate, 1, [1, 1, 1, 1], pointSet: ParticleSamples.CurvePointSet, pointSetDomain: pick, name: "Sparks");
            root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", ParticleSamples.CurveAttributes());
            return ParticleEmission.Complete(root.Graph);
        }
        GraphSnapshot Gpu(string pick, double rate, int burst = 0)
        {
            var root = new ParticleSamples.Builder();
            ParticleSamples.GlowGpuParticle(root, "Sparks", 64, rate, burst, Pick.Replace("PICK", pick), Still);
            root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", ParticleSamples.CurveAttributes());
            return root.Graph;
        }
        foreach (var (kind, make) in new (string, Func<string, double, int, GraphSnapshot>)[] { ("CPU", (pick, rate, burst) => Cpu(pick, rate, burst)), ("GPU", (pick, rate, burst) => Gpu(pick, rate, burst)) })
        {
            Check($"{kind}: Curve uniform with a rate", make("uniform", 120, 0), true);
            Check($"{kind}: with a rate and a burst", make("uniform", 120, 32), true);
            Check($"{kind}: a burst alone", make("uniform", 0, 64), false);
            Check($"{kind}: Surface with a rate", make("surface", 120, 0), false);
            Check($"{kind}: Curve sweep with a rate", make(kind == "GPU" ? "sweep:2" : "sweep", 120, 0), false);
        }

        var cpu = Cpu("uniform", 120);
        var particle = cpu.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        GraphSnapshot WithEmission(Func<GraphSnapshot, GraphSnapshot> change) => cpu with
        {
            Nodes = [.. cpu.Nodes.Select(node => node.Id != particle.Id ? node : node with
            {
                ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(stage => ParticleEmission.IsStage(stage.Kind) ? stage with { ChildGraph = change(stage.ChildGraph!) } : stage)] }
            })]
        };
        Check("a wired rate", WithEmission(emission =>
        {
            var number = FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", 50d));
            var rate = emission.Nodes.Single(node => node.Kind.Value == "EmitterRate");
            return emission with { Nodes = [.. emission.Nodes, number], Connections = [.. emission.Connections, new(number.Id, rate.Id, "rate")] };
        }), true);
        Check("a rate that goes nowhere", WithEmission(emission => emission with
        {
            Connections = [.. emission.Connections.Where(edge => emission.Nodes.Single(node => node.Id == edge.SourceNodeId).Kind.Value != "EmitterRate")]
        }), false);
        foreach (var kind in new[] { GraphNodeKind.GraphGroup, GraphNodeKind.SpawnableGroup })
            Check($"in a {kind.Value}", new([FinishFixtures.Node(kind.Value) with { ChildGraph = new([particle], []) }], []), true);

        // Going down to the sample: each level says it on the card that leads there, and the text names the ways out in both languages.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(cpu);
        var path = CurveUniformHints.Of(cpu).Single().Path;
        for (var depth = 0; depth < path.Count; depth++)
        {
            workspace.NavigateToNode([.. path.Take(depth)], path[depth]);
            if (Shown(workspace) is not [var problem] || problem.Node.Id != path[depth])
                wrong.Add($"level {depth}: {Shown(workspace).Length} problem(s), one on {path[depth]} expected");
        }
        workspace.NavigateToNode([], particle.Id);
        Shown(workspace).FirstOrDefault()?.SelectCommand.Execute(null);
        if (workspace.SelectedNode?.Id != path[^1]) wrong.Add("a click on the problem does not go to the Point Set Sample");
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        try
        {
            foreach (var other in text.Languages)
            {
                text.SelectedLanguage = other;
                var message = text.Get(CurveUniformHints.TextKey, "Sample", "Sparks");
                foreach (var key in new[] { "PointSet.Domain.Uniform", "PointSet.Domain.Surface", "PointSet.Domain.Sweep" })
                    if (!message.Contains(text.Get(key), StringComparison.Ordinal)) wrong.Add($"{other.Id}: the message does not name {text.Get(key)}");
            }
        }
        finally { text.SelectedLanguage = language; }

        foreach (var name in ParticleSamples.Names)
            foreach (var found in CurveUniformHints.Of(ParticleSamples.Create(name)))
                wrong.Add($"{name}: {found.Particle} has a rate and picks its places with Curve uniform");
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join(Environment.NewLine, wrong));
        Console.WriteLine($"Curve uniform hints: passed; {ParticleSamples.Names.Count} samples.");
    }

    private static GraphProblemViewModel[] Shown(GraphWorkspaceViewModel graph) =>
        [.. graph.TypeProblems.Where(problem => problem.Message.Contains(LocalizationService.Shared.Get("PointSet.Domain.Uniform"), StringComparison.Ordinal))];
}
