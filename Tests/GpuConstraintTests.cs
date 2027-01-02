using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Constraint System on GPU particles (#108, #193 stage C, docs/design/constraints.md): the Constraint cards of the
// particle's Connect, the package carries the solver metadata and the link topology draws, and the engine fixtures. Numeric checks of the
// solver live in Converter/Gpu.Tests (ConstraintTests, a managed twin of the GpuConstraint kernels).
public static class GpuConstraintTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        VerifyCards();

        // The package delivers the solver metadata with the custom word offsets, and a link topology draw per branch of
        // the picked topologies (the cloth's Custom Topologies merge two branches each).
        foreach (var (name, program, topologies) in Samples())
        {
            var package = SpawnableGroupPackage.Compile(Graph(program, Guid.NewGuid(), topologies));
            using var payload = JsonDocument.Parse(package.RootGpuPrograms);
            var delivery = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery");
            var metadata = delivery.GetProperty("metadata");
            var stride = metadata.GetProperty("particleStride").GetInt32() / sizeof(float);
            var constraints = metadata.GetProperty("constraints").EnumerateArray().ToArray();
            Require(constraints.Length == program.Constraints!.Count && constraints.Zip(program.Constraints).All(pair => pair.First.GetProperty("iterations").GetInt32() == pair.Second.Iterations &&
                pair.First.GetProperty("restOffset").GetInt32() + 8 <= stride && pair.First.GetProperty("prevOffset").GetInt32() + 3 <= stride &&
                pair.First.GetProperty("linkOffset").GetInt32() + 8 <= stride),
                $"The {name} package carries the constraint metadata inside the particle.");
            var draws = delivery.GetProperty("topologyDraws").EnumerateArray().ToArray();
            int Number(JsonElement draw, string id) => draw.TryGetProperty(id, out var value) ? value.GetInt32() : 0;
            // Every link topology names the Constraint it feeds and is built just after the one above its card.
            for (var constraint = 0; constraint < constraints.Length; constraint++)
            {
                var own = draws.Where(draw => Number(draw, "constraint") == constraint).ToArray();
                var (stretch, bend) = (own.Count(draw => Number(draw, "links") == 1), own.Count(draw => Number(draw, "links") == 2));
                var expected = topologies[constraint].Any(topology => topology.Reach != 0) ? (2, program.Constraints[constraint].BendTopology.Length > 0 ? 2 : 0) : (1, 0);
                Require((stretch, bend) == expected && own.All(draw => draw.GetProperty("publishOnly").GetBoolean() && Number(draw, "group") == constraint),
                    $"The {name} package builds the links of Constraint {constraint} as publish-only draws ({stretch} Stretch, {bend} Bend).");
            }
        }
        RejectsWrongTopologies();
        Console.WriteLine("GPU constraint checks passed.");
    }

    // A Constraint card in the Connect of a GPU particle declares InvMass, fills the program's Constraints when the effect is compiled and
    // leaves the authored program without them.
    private static void VerifyCards()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.Create(graph);
        GpuEditorState State() => GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        GraphNodeSnapshot Particle() => graph.ParticleAt([], node.Id)!;
        var topology = graph.AddConnectCard([], node.Id, GraphLayers.ParticleTopologyKind);
        Require(State().Program.Attributes.All(item => item.Id != GpuConstraints.InvMassAttribute), "A Topology declares nothing.");
        graph.RemoveConnectCard([], node.Id, topology);
        var card = graph.AddConnectCard([], node.Id, GraphLayers.ParticleConstraintKind);
        Require(State().Program is { Constraints: null } program && program.Attributes.Any(item => item.Id == GpuConstraints.InvMassAttribute),
            "Adding a Constraint declares InvMass and nothing else in the program.");
        try { GpuKernelGroups.Expand(Particle()); throw new InvalidOperationException("A Constraint without links must be refused."); }
        catch (InvalidDataException error) when (error.Message.Contains("Put a Topology above it", StringComparison.Ordinal)) { }
        graph.RepairConstraint([], node.Id, card);
        Require(GpuParticleEditorService.ReadState(GpuKernelGroups.Expand(Particle())).Program.Constraints is [{ StretchTopology: "Links", Iterations: 8 }] &&
            State().Program.Constraints is null, "The compiled program takes its Constraints from the cards.");
        Require(SpawnableGroupPackage.Compile(graph.CreateSnapshot()).RootGpuPrograms.Length > 0, "The repaired Constraint compiles.");
        RefusesWiredMatrix(graph, node.Id, card);
        RefusesSameNames(graph.CreateSnapshot(), node.Id);
    }

    // A Constraint Shape whose Matrix is wired works on CPU particles and Point Sets only (#461): the error names the shape. Without the wire
    // the same cards compile.
    private static void RefusesWiredMatrix(GraphWorkspaceViewModel graph, Guid particle, Guid card)
    {
        var plain = graph.CreateSnapshot();
        GraphSnapshot WithShape(bool wired) => plain with
        {
            Nodes = plain.Nodes.Select(node =>
            {
                if (node.Id != particle) return node;
                var cards = ParticleConnect.Cards(node).Single(item => item.Id == card).ChildGraph!;
                GraphNodeSnapshot Node(string kind, string name) => GraphNodeDefinition.Find(new GraphNodeKind(kind)) is { } type
                    ? new(Guid.NewGuid(), type.Kind, name, 0, 0, type.PortType, type.PortCategory) : throw new InvalidOperationException(kind);
                var (shape, matrix) = (Node(ParticleConnect.ShapeKind, "Moving floor"), Node("Transform", "Lift"));
                var solver = ParticleConnect.Solver(ParticleConnect.Cards(node).Single(item => item.Id == card))!;
                return ParticleConnect.WithGraph(node, card, new([.. cards.Nodes, shape, matrix],
                    [.. cards.Connections, new(shape.Id, solver.Id, "shapes"), .. wired ? [new GraphConnectionSnapshot(matrix.Id, shape.Id, "matrix", "value")] : Array.Empty<GraphConnectionSnapshot>()]));
            }).ToArray()
        };
        SpawnableGroupPackage.Compile(WithShape(false));
        try { SpawnableGroupPackage.Compile(WithShape(true)); }
        catch (Exception error) when (error.Message.Contains("'Moving floor'", StringComparison.Ordinal) &&
            error.Message.Contains("CPU particles and Point Sets", StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("A wired Matrix on a GPU particle must be refused with the name of its shape.");
    }

    // Two Topology cards with one ◆ name: the error names it.
    private static void RefusesSameNames(GraphSnapshot graph, Guid particle)
    {
        GraphNodeSnapshot Twice(GraphNodeSnapshot node)
        {
            var links = ParticleConnect.Cards(node).Single(card => card.Kind == GraphLayers.ParticleTopologyKind).ChildGraph!;
            var added = ParticleConnect.Add(node, GraphLayers.ParticleTopologyKind, out var card);
            var ids = links.Nodes.ToDictionary(item => item.Id, _ => Guid.NewGuid());
            var copy = links with
            {
                Nodes = links.Nodes.Select(item => item with { Id = ids[item.Id] }).ToArray(),
                Connections = links.Connections.Select(wire => wire with { SourceNodeId = ids[wire.SourceNodeId], TargetNodeId = ids[wire.TargetNodeId] }).ToArray()
            };
            return ParticleConnect.Move(ParticleConnect.WithGraph(added, card.Id, copy), card.Id, 0);
        }
        try { SpawnableGroupPackage.Compile(graph with { Nodes = graph.Nodes.Select(node => node.Id == particle ? Twice(node) : node).ToArray() }); }
        catch (InvalidDataException error) when (error.Message.Contains("Two Topology Outputs are named 'Links'", StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Two Topologies with one name on a GPU particle must be refused with the name.");
    }

    // A picked name that is not a topology, a topology of another particle, or a Trail is rejected with a message.
    private static void RejectsWrongTopologies()
    {
        void Rejects(GpuProgram program, (string Name, int Reach)[][] topologies, string expected)
        {
            try
            {
                SpawnableGroupPackage.Compile(Graph(program, Guid.NewGuid(), topologies));
            }
            catch (Exception error) when (error.Message.Contains(expected, StringComparison.Ordinal))
            {
                return;
            }
            throw new InvalidOperationException($"A GPU Constraint Solver with wrong links must be rejected ({expected}).");
        }
        var rope = GpuConstraintSamples.CreateRope();
        Rejects(rope, [[("Other", 0)]], "◆ Links is not in this Connect");
        Rejects(rope with { Constraints = [rope.Constraints![0] with { BendTopology = "Missing" }] }, Chain, "◆ Missing is not in this Connect");
        Rejects(rope with { Constraints = [rope.Constraints![0] with { TetherTopology = "Missing" }] }, Chain, "◆ Missing is not in this Connect");
        // #174: a tether is the third kind of link of the package.
        using (var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(Graph(rope with { Constraints = [rope.Constraints![0] with { TetherTopology = "Tethers", TetherLength = 1.5 }] },
            Guid.NewGuid(), [[(GpuConstraintSamples.Links, 0), ("Tethers", 0)]])).RootGpuPrograms))
        {
            var delivery = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery");
            Require(delivery.GetProperty("topologyDraws").EnumerateArray().Select(draw => draw.GetProperty("links").GetInt32()).SequenceEqual([1, 3]) &&
                delivery.GetProperty("metadata").GetProperty("constraints")[0].GetProperty("tetherLength").GetDouble() == 1.5, "The package has the links, the tethers and their length.");
        }
        // Nine topologies: five Constraints, four of them with two. (A particle has room for the words of six Constraints: 512 bytes.)
        var one = new GpuConstraintSettings { StretchTopology = GpuConstraintSamples.Links };
        Rejects(rope with { Constraints = [one, .. Enumerable.Repeat(one with { BendTopology = GpuConstraintSamples.BendLinks }, 4)] },
            [[(GpuConstraintSamples.Links, 0), (GpuConstraintSamples.BendLinks, 0)], .. Enumerable.Repeat(Array.Empty<(string, int)>(), 4)], "builds at most 8 topologies");
    }

    private static readonly (string Name, int Reach)[][] Chain = [[(GpuConstraintSamples.Links, 0)]];

    // The fixtures' Topology Graphs: a Chain that breaks past ChainBreak (rope, break, rules), or the cloth's Custom
    // Topologies (Links: 1 along the row and down; Bend links: 2).
    private static IEnumerable<(string Name, GpuProgram Program, (string Name, int Reach)[][] Topologies)> Samples() =>
    [
        ("gpu-constraint-rope", GpuConstraintSamples.CreateRope(), Chain),
        ("gpu-constraint-cloth", GpuConstraintSamples.CreateCloth(), [[(GpuConstraintSamples.Links, 1), (GpuConstraintSamples.BendLinks, 2)]]),
        ("gpu-constraint-break", GpuConstraintSamples.CreateBreak(), Chain),
        ("gpu-constraint-rules", GpuConstraintSamples.CreateRules(), Chain),
        ("gpu-constraint-ball", GpuConstraintSamples.CreateBall(), Chain),
        ("gpu-constraint-two", GpuConstraintSamples.CreateTwo(), [.. Chain, [(GpuConstraintSamples.SecondLinks, 0)]])
    ];

    /// <summary>
    /// Engine fixtures: <c>gpu-constraint-rope</c> (4 strands of 8, first of each pinned, gravity; a Chain broken
    /// between strands), <c>-cloth</c> (8 x 8 Custom Topology grid with bend, top row pinned), <c>-break</c> (4 pairs:
    /// the pushed end breaks free in step 3), <c>-ball</c> (a rope over a Sphere shape), <c>-two</c> (the same rope with a second Topology
    /// and Constraint, whose floor holds its end) and <c>-rules</c> (a rope with 4 substeps and a lone
    /// particle without links whose Update velocity the solver must not touch), each
    /// with <c>.node.txt</c> (the GPU Particle node id). Tests/Engines/gpu_constraints.py step them at 1/60 s and read back.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new fixture directory.");
        Directory.CreateDirectory(directory);
        foreach (var (name, program, topologies) in Samples())
        {
            var id = Guid.NewGuid();
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Graph(program, id, topologies))));
            File.WriteAllText(Path.Combine(directory, name + ".node.txt"), id.ToString("D"));
        }
        Console.WriteLine("GPU constraint fixtures written to " + directory);
    }

    /// <summary>The timing cases of Tools/Benchmarks/measure-gpu-live.py: 2048 ropes of 8 particles with one Constraint, and with a second
    /// one of the same settings below it.</summary>
    internal static void WriteTimingFixtures(string directory)
    {
        var ropes = GpuConstraintSamples.CreateRope(strands: 2048);
        var twice = ropes with { Constraints = [ropes.Constraints![0], ropes.Constraints[0] with { StretchTopology = GpuConstraintSamples.SecondLinks }] };
        foreach (var (name, program, topologies) in new[] { ("ropes", ropes, Chain), ("ropes-twice", twice, [.. Chain, [(GpuConstraintSamples.SecondLinks, 0)]]) })
            File.WriteAllBytes(Path.Combine(directory, $"gpu-constraint-{name}-16384.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Graph(program, Guid.NewGuid(), topologies))));
    }

    private static GraphNodeSnapshot Node(GpuProgram program, Guid id, (string Name, int Reach)[][] topologies)
    {
        var state = new GpuEditorState();
        state = state with
        {
            Program = program with { Flow = state.Program.Flow }
        };
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var burst = program.InitialBurst ?? 0;
        var width = (int)Math.Round(Math.Sqrt(program.Capacity));
        return TestGraphs.WithGpuConstraints(RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuConstraints", 0, 0,
            definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, burst)], []))), state.Program, topologies, GpuConstraintSamples.ChainBreak, width);
    }

    private static GraphSnapshot Graph(GpuProgram program, Guid id, (string Name, int Reach)[][] topologies) =>
        new([Node(program, id, topologies)], []) { AutoDestroyWhenIdle = false };
}
