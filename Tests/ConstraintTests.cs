using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// Constraint domain for CPU particles (#108, #193; docs/design/constraint-domain.md): the Constraint Solver's compile
// rules (links from a ◆ topology of the particle) and channel layout, then compiled packages run in the native CPU
// runtime (rope length, pin, break, Constraint Shapes, Tension, determinism, the two samples). Core/tests/Constraints/ConstraintTests.cpp runs the fixtures written by
// `--constraint-fixtures <dir>` in ctest.
public static partial class ConstraintTests
{
    // The first system's custom channel count in a CPU payload (see ParticleGoalTests).
    private const int FirstCustomCountOffset = 8 + 16 + 4 + 4 + 4 + 8 + 4 + 8 + 16 + 4;
    internal const string RopeTopology = "Rope test links";
    internal const int RopeParticles = 8;
    internal const double RopeSpacing = .25;

    public static void Run()
    {
        VerifyChannelLayout();
        VerifyCompileErrors();
        VerifyConstraintGraph();
        VerifyRuntime();
        VerifyBrokenLinks();
        VerifyShapeMatrix();
        Console.WriteLine("Constraint Solver checks passed.");
    }

    /// <summary>Fixtures for liberafx_constraint_tests: constraint-rope and constraint-break (.lfxp + .id).</summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated temporary directory.");
        Directory.CreateDirectory(directory);
        Write(directory, "constraint-rope", Rope());
        Write(directory, "constraint-break", Rope(breakStretch: 1.5, spread: 24));
    }

    private static void Write(string directory, string name, GraphSnapshot graph)
    {
        File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllBytes(Path.Combine(directory, name + ".id"), SystemId(graph));
    }

    private static byte[] SystemId(GraphSnapshot graph) =>
        graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);

    private static uint CustomCount(GraphSnapshot graph)
    {
        var payload = SpawnableGroupPackage.Compile(graph).CpuPrograms;
        Require(payload.Length > FirstCustomCountOffset + 4, "A CPU payload is written.");
        return BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(FirstCustomCountOffset));
    }

    // PrevPosition 3 + InvMass 1 + Tension 1 after the user's channels.
    private static void VerifyChannelLayout()
    {
        Require(CustomCount(Rope()) == 5, "The solver reserves five custom channels.");
        Require(CustomCount(WithRestScale(Rope(), .5)) == 6, "RestScale takes one more channel, only when it is used.");
        var withCustom = EditStage(Rope(), "CpuParticleSpawn", stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            var value = Node("Float", ("value", "float", .5));
            return stage with
            {
                Nodes = [.. stage.Nodes, value],
                Connections = [.. stage.Connections, new(value.Id, output.Id, ParticleAttributeFixtures.Pin("Value 2"), null)]
            };
        });
        Require(CustomCount(ParticleAttributeFixtures.With(withCustom, ParticleAttributeFixtures.Floats(3))) == 8, "The solver's channels follow the user's custom attributes (3 + 5).");
        Require(CustomCount(CpuParticleCompilationTests.Fixture()) == 0, "A particle without a solver reserves nothing.");
    }

    private static void VerifyCompileErrors()
    {
        Reject(EditSolver(Rope(), ("stretchTopology", "string", "")), "needs its links");
        Reject(EditSolver(Rope(), ("stretchTopology", "string", "Nowhere")), "there is no topology");
        var group = Node("SpawnableGroup") with { ChildGraph = Rope() };
        Reject(new GraphSnapshot([group], []), "not supported inside a Spawnable Group yet");
        Reject(EditSolver(Rope(), ("bendTopology", "string", RopeTopology)), "both Stretch and Bend");
        Reject(Rope(rule: TopologyLayer.TrailKind), "joins no particle pairs");
        Reject(WithShapes(Rope(), Shape("plane", ("normal", "vector3", new[] { 0d, 0, 0 }))), "Normal must not be zero");
        Reject(WithShapes(Rope(), Shape("sphere", ("radius", "float", -1d))), "Radius must be 0 or more");
        Reject(WithShapes(Rope(), Shape("cone")), "Shape must be plane, sphere or box");
        // Eight shapes compile; the ninth is refused with the limit and its card.
        var full = Enumerable.Range(0, 9).Select(index => Shape("plane") with { Name = $"Floor {index + 1}" }).ToArray();
        SpawnableGroupPackage.Compile(WithShapes(Rope(), full[..8]));
        Reject(WithShapes(Rope(), full), "'Floor 9': a Constraint has at most 8 shapes");
        Reject(EditSolver(Rope(), ("collideRadius", "float", -1d)), "Collide radius");
        Reject(EditSolver(Rope(), ("collideFriction", "float", 1.5)), "Collide friction");
        // The cards live in the particle's Constraint graph only; a shape needs a solver below it and a wire down to it.
        foreach (var stageName in new[] { "CpuParticleSpawn", "CpuParticleUpdate" })
            foreach (var card in new[] { Shape("plane"), Node(CpuParticleCompilation.ConstraintSolverKind) })
                Reject(EditStage(Rope(), stageName, stage => stage with { Nodes = [.. stage.Nodes, card] }), "It belongs in the Constraint graph of its CPU particle");
        Reject(EditCards(Rope(), cards => cards with { Nodes = [.. cards.Nodes, Shape("plane") with { Name = "Loose" }] }), "Connect 'Loose'");
        Reject(EditCards(Rope(), cards => cards with { Nodes = [.. cards.Nodes, Node("Float")] }), "is not usable in a particle's Constraint graph");
        Reject(EditCards(WithShapes(Rope(), Shape("plane")), cards => new([.. cards.Nodes.Where(node => node.Kind.Value != CpuParticleCompilation.ConstraintSolverKind)], [])),
            "belongs to a Constraint Solver");
        Reject(EditSolver(Rope(), ("iterations", "int", 0)), "Iterations");
        Reject(EditSolver(Rope(), ("substeps", "int", 9)), "Substeps");
        Reject(EditSolver(Rope(), ("damping", "float", 1.5)), "Damping");
        Reject(EditSolver(Rope(), ("compliance", "float", -1d)), "Compliance");
        Reject(EditSolver(Rope(), ("breakStretch", "float", .5)), "Break Stretch");
        // A project from before the Constraint graph says what to make again.
        var saved = EditStage(Rope(), "CpuParticleUpdate", stage => stage with { Nodes = [.. stage.Nodes,
            Node(CpuParticleCompilation.ConstraintSolverKind) with { PortType = "Signal", PortCategory = GraphPortCategory.Signal }] });
        try { GraphValidator.ValidateDocument(saved); Require(false, "A solver saved in Update is not read."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("make the constraint again in the particle's Constraint graph", StringComparison.Ordinal), error.Message); }
        // Two solvers in one system.
        Reject(EditCards(Rope(), cards => cards with { Nodes = [.. cards.Nodes, Node(CpuParticleCompilation.ConstraintSolverKind)] }), "one Constraint Solver");
        // An empty Constraint graph is no Constraint.
        var plain = CpuParticleCompilationTests.Fixture();
        var opened = plain with { Nodes = plain.Nodes.Select(node => CpuParticleSchema.IsContainer(node.Kind) ? GraphLayers.EnsureParticleConstraint(node, out _) : node).ToArray() };
        Require(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(plain)).SequenceEqual(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(opened))),
            "A Constraint graph without a solver leaves the package as it is without the graph.");
        // InvMass with no solver.
        Reject(EditCards(Rope(), _ => new([], [])), "InvMass, RestScale and Tension belong to the Constraint Solver");
    }

    // The particle's Constraint graph in the editor: created when it is opened, a top-to-bottom flow that holds only its own
    // cards, one undo step, also by MCP.
    private static void VerifyConstraintGraph()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(WithoutLayer(Rope()));
        var particle = workspace.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Definition.Kind)).Id;
        Require(workspace.ParticleConstraint(particle) is (null, 0), "Without the graph there is no solver.");
        Require(workspace.EnterParticleConstraint([], particle) && workspace.IsConstraintLayer && workspace.IsLayerFlow &&
            !workspace.IsParticleTopologyGraph && workspace.CurrentPlace == NodePlace.Constraint && workspace.Nodes.Count == 0, "The Constraint graph opens as an empty card flow.");
        Require(workspace.AvailableNodeDefinitions.Where(item => item.Layers.SequenceEqual(["constraint"])).Select(item => item.TypeName).Order(StringComparer.Ordinal)
            .SequenceEqual(["CpuParticleConstraintShape", "CpuParticleConstraintSolver"]), "Only the Constraint Shape and the Constraint Solver belong to it.");
        RequireThrows(() => workspace.CreateNode(new GraphNodeKind("Float")), "Math does not go into the Constraint graph.");
        var shape = workspace.CreateNode(new GraphNodeKind("CpuParticleConstraintShape"));
        var solver = workspace.CreateNode(new GraphNodeKind(CpuParticleCompilation.ConstraintSolverKind));
        Require(workspace.TryConnectNodes(shape, solver, out var error, targetPortId: "shapes"), "A shape connects down to the solver: " + error);
        Require(workspace.ParticleConstraint(particle) is ({ } found, 1) && found.Id == solver.Id, "The flow card reads the solver and the shapes.");
        workspace.NavigateToGraph(0);
        Require(workspace.EnterGraph(workspace.Nodes.Single(node => node.Id == particle)) &&
            workspace.Nodes.All(node => !GraphLayers.IsHidden(node.Definition.Kind)), "The particle's own level does not show the container as a node.");
        RequireThrows(() => workspace.CreateNode(new GraphNodeKind(CpuParticleCompilation.ConstraintSolverKind)), "A solver does not go beside the stages.");
        Require(workspace.EnterCurrentParticleConstraint() && workspace.IsConstraintLayer && workspace.Nodes.Count == 2, "MCP opens it from inside the particle.");
    }

    private static void RequireThrows(Action action, string message)
    {
        try { action(); }
        catch (Exception error) when (error is InvalidOperationException or InvalidDataException or ArgumentException) { return; }
        throw new InvalidOperationException(message);
    }

    // ---- native runtime ----

    private static void VerifyRuntime()
    {
        using var native = new Native();
        // The rope hangs and swings: every link stays near its rest length, the pin never moves.
        var rope = Rope();
        var frames = native.Run(rope, 120);
        var last = frames[^1];
        Require(last.Count == RopeParticles, "All rope particles are alive.");
        for (var frame = 0; frame < frames.Count; frame++)
        {
            var positions = frames[frame];
            Require(positions[1].All(value => value == 0), $"The pinned particle stays at the origin (frame {frame}).");
            for (ulong particle = 1; particle < RopeParticles; particle++)
            {
                var length = Distance(positions[particle], positions[particle + 1]);
                Require(Math.Abs(length - RopeSpacing) < RopeSpacing * .05,
                    $"Link {particle}-{particle + 1} stays within 5% of its rest length (frame {frame}: {length:F4}).");
            }
        }
        Require(last[RopeParticles][1] < -RopeSpacing * 2, "The rope swings down under gravity.");
        // Determinism: two runs agree bit for bit.
        var again = native.Run(rope, 120)[^1];
        foreach (var (key, value) in last)
            Require(value.SequenceEqual(again[key]), "Two runs of the same rope agree exactly.");
        // Break: particles launched apart at increasing speed snap their links at 1.5 x rest and then fly free;
        // with no break stretch the same launch is held together.
        var broken = native.Run(Rope(breakStretch: 1.5, spread: 24), 30)[^1];
        Require(Distance(broken[RopeParticles - 1], broken[RopeParticles]) > RopeSpacing * 3, "Links past Break Stretch break for good.");
        // The links arrive one frame after the burst (the topology of the previous frame), so the rest length is captured
        // after the first frame's Update: RopeSpacing + 12 m/s / 60.
        var held = native.Run(Rope(spread: 12), 30)[^1];
        Require(Distance(held[RopeParticles - 1], held[RopeParticles]) < (RopeSpacing + 12 / 60.0) * 1.5, "Without Break Stretch the launch is held together.");
        // RestScale: 0.5 on every particle holds the rope at half its links' length; a negative value counts as 0; a
        // value written in Update only starts at 1 (the default), so it ends the same; 1 changes nothing.
        double Link(GraphSnapshot graph) => native.Run(graph, 120)[^1] is var end ? Distance(end[RopeParticles - 1], end[RopeParticles]) : 0;
        Require(Math.Abs(Link(WithRestScale(Rope(), .5)) - RopeSpacing * .5) < RopeSpacing * .05, "RestScale 0.5 halves the links.");
        Require(Math.Abs(Link(WithRestScale(Rope(), .5, "CpuParticleUpdate")) - RopeSpacing * .5) < RopeSpacing * .05, "RestScale written in Update halves the links.");
        var zero = native.Run(WithRestScale(Rope(), 0), 60)[^1];
        var negative = native.Run(WithRestScale(Rope(), -2), 60)[^1];
        Require(zero.All(item => item.Value.SequenceEqual(negative[item.Key])), "A negative RestScale counts as 0.");
        var one = native.Run(WithRestScale(Rope(), 1), 60)[^1];
        Require(native.Run(Rope(), 60)[^1].All(item => item.Value.SequenceEqual(one[item.Key])), "RestScale 1 is the default.");
        // Constraint Shapes inside the iterations: the swinging rope never passes below the plane 0.4 m down.
        var floor = native.Run(WithShapes(Rope(), Shape("plane", ("offset", "float", -.4))), 120);
        Require(floor.All(frame => frame.Values.All(position => position[1] >= -.4 - 1e-4)), "A Plane shape keeps the linked particles above it.");
        Require(floor[^1].Values.Any(position => position[1] < -.39), "The rope rests on the plane.");
        // A ball and a box in its way, with a Collide radius: all but the pin stay that far out of both.
        double[] ball = [.2, -.45, 0], box = [0, -.8, 0], half = [.5, .1, .5];
        var blocked = native.Run(WithShapes(EditSolver(Rope(), ("collideRadius", "float", .05), ("collideFriction", "float", .4)),
            Shape("sphere", ("center", "vector3", ball), ("radius", "float", .2)), Shape("box", ("center", "vector3", box), ("halfSize", "vector3", half))), 120);
        Require(blocked.Skip(1).All(frame => frame.Values.All(position => BoxGap(position, box, half) > .05 - 1e-4)), "The rope stays out of the box.");
        Require(blocked[^1].Values.All(position => Distance(position, ball) > .25 - 5e-3), "The rope stays out of the ball.");
        // Inside: a room the rope cannot leave.
        var room = native.Run(WithShapes(Rope(), Shape("box", ("center", "vector3", new[] { 0d, 0, 0 }), ("halfSize", "vector3", new[] { 2d, .3, 2 }), ("inside", "bool", true))), 120);
        Require(room.All(frame => frame.Values.All(position => position[1] >= -.3 - 1e-4)) && room[^1].Values.Any(position => position[1] < -.29), "The rope stays in the room and rests on its floor.");
        // The cloth of the sample falls on its ball and its floor, stays out of both and comes to rest over the ball.
        var draped = native.Run(ParticleSamples.Create(ParticleSamples.ClothOnBallName), 240);
        double[] under = [0, .5, 0];
        Require(draped.Skip(1).All(frame => frame.Values.All(position => position[1] > .02 - 1e-4)), "The loose cloth stays above the floor.");
        Require(draped[^1].Count == 784 && draped[^1].Values.All(position => Distance(position, under) > .4375 + .02 - 5e-3), "The loose cloth stays out of the ball.");
        Require(draped[^1].Values.Count(position => Distance(position, under) < .4375 + .02 + 5e-3) > 200 &&
            draped[^1].Values.Any(position => position[1] < .03), "The loose cloth lies on the ball and reaches the floor.");
        // The samples run: finite positions, and their pins hold.
        foreach (var (name, count, pinned) in new[] { ("CpuConstraintRope", 24, 1), ("CpuConstraintCloth", 140, 14) })
        {
            var sample = ParticleSamples.Create(name);
            var sampleFrames = native.Run(sample, 90);
            var first = sampleFrames[0];
            var end = sampleFrames[^1];
            Require(end.Count == count && end.Values.All(value => value.All(double.IsFinite)), $"{name} keeps {count} finite particles.");
            for (ulong particle = 1; particle <= (ulong)pinned; particle++)
                Require(Distance(first[particle], end[particle]) < 1e-9, $"{name} keeps its pinned particle {particle} in place.");
            var moved = end.Keys.Where(key => key > (ulong)pinned).Max(key => Distance(first[key], end[key]));
            Require(moved > .1, $"{name} moves its free particles.");
            // The topology's links hold: neighbours along a row (the rope is one row) and down a column stay near .12 m.
            var width = name == "CpuConstraintRope" ? 24 : 14;
            for (var k = 0; k < count; k++)
                foreach (var other in new[] { k % width + 1 < width ? k + 1 : -1, k + width < count ? k + width : -1 })
                    if (other >= 0)
                        Require(Math.Abs(Distance(end[(ulong)k + 1], end[(ulong)other + 1]) - .12) < .12 * .25,
                            $"{name}: the link {k}-{other} holds its length ({Distance(end[(ulong)k + 1], end[(ulong)other + 1]):F3} m).");
        }
    }

    private static double Distance(double[] a, double[] b) =>
        Math.Sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        /// <summary>Steps the graph at 60 FPS and returns each frame's positions by particle id. <paramref name="owner"/>: the
        /// owner's place at a frame (3 rows of 4).</summary>
        public List<Dictionary<ulong, double[]>> Run(GraphSnapshot graph, int frames, Func<int, double[]>? owner = null)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            var id = SystemId(graph);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            var result = new List<Dictionary<ulong, double[]>>();
            try
            {
                if (owner is not null) Check(Export<SetOwner>("libera_spawnable_host_set_owner_matrix")(host, owner(0)), "owner");
                Check(advance(host, 0, 0), "first advance");
                for (var frame = 1; frame <= frames; frame++)
                {
                    if (owner is not null) Check(Export<SetOwner>("libera_spawnable_host_set_owner_matrix")(host, owner(frame)), "owner");
                    Check(advance(host, frame / 60.0, 1 / 60.0), "advance " + frame);
                    Check(count(host, id, out var alive));
                    var positions = new Dictionary<ulong, double[]>();
                    for (uint index = 0; index < alive; index++)
                    {
                        Check(particle(host, id, index, memory));
                        positions[(ulong)Marshal.ReadInt64(memory)] = Enumerable.Range(0, 3)
                            .Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                    }
                    result.Add(positions);
                }
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            return result;
        }

        /// <summary>Steps the graph at 60 FPS; each frame's points of Point Set `set` (12 floats: position, normal, color, UV0).</summary>
        public List<float[]> Points(GraphSnapshot graph, uint set, int frames)
        {
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var freeze = Export<Freeze>("libera_spawnable_host_point_set_freeze");
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var result = new List<float[]>();
            try
            {
                for (var frame = 0; frame <= frames; frame++)
                {
                    Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0), "advance " + frame);
                    _ = freeze(host, set, null, 0, out var floats, null, 0, out var count, out _);
                    var points = new float[floats];
                    Check(freeze(host, set, points, floats, out _, new uint[count], count, out _, out _), "freeze");
                    result.Add(points);
                }
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
            return result;
        }

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step = "") => Require(status == 0, $"Native CPU particle operation {step} failed: {status}");
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] rows);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Freeze(ulong host, uint index, float[]? points, ulong capacity, out ulong floats, uint[]? indices, ulong indexCapacity, out ulong count, out uint primitive);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    }

    // #193 (constraint-domain.md §11.1): Event Points of a system's broken links. The rope whose particles fly apart
    // snaps its links; each is one point, in the middle of its ends, along the link.
    private static void VerifyBrokenLinks()
    {
        var snapping = Rope(breakStretch: 1.5, spread: 24);
        var graph = WithEvents(snapping, SystemName(snapping), PointSetTable.BrokenEventsValue);
        var table = PointSetTable.Extract(graph);
        var set = table.Find("Snaps")!;
        Require(set is { Events: PointSetTable.BrokenEvents, BrokenOf: -1 } && set.ParticleSystem == SystemName(snapping) &&
                table.ColumnAttribute("PointA", "test") == PointAttributeColumns.FirstColumn + set.EndColumns.A &&
                table.ColumnAttribute("PointB", "test") == PointAttributeColumns.FirstColumn + set.EndColumns.B && set.EndColumns.A != set.EndColumns.B,
            "The Event Points read the rope's broken links and give PointA and PointB.");

        using var native = new Native();
        var frames = native.Points(graph, (uint)table.IndexOf("Snaps"), 30);
        var links = new HashSet<int>();
        foreach (var points in frames)
            for (var at = 0; at < points.Length; at += 12)
            {
                Require(Math.Abs(Math.Sqrt(points[at + 3] * points[at + 3] + points[at + 4] * points[at + 4]) - 1) < 1e-5 && points[at + 3] > 0 && points[at + 5] == 0,
                    $"The normal is the link's direction, from its first particle to its second ({points[at + 3]}, {points[at + 4]}, {points[at + 5]}).");
                Require(points[at + 10] > .5f && points[at + 11] is >= 0 and < 1, $"UV0 is the stretch past Break Stretch and a random number ({points[at + 10]}, {points[at + 11]}).");
                Require(links.Add((int)Math.Round(points[at + 11] * 1e6)), "One event a link (the random number is the link's).");
            }
        Require(links.Count is > 0 and < RopeParticles, $"The rope's links break, each once ({links.Count}).");
        var again = native.Points(graph, (uint)table.IndexOf("Snaps"), 30);
        Require(frames.Zip(again).All(pair => pair.First.SequenceEqual(pair.Second)), "Two runs give the same events.");
        // Listening does not move the particles.
        var alone = native.Run(snapping, 30)[^1];
        var heard = native.Run(graph, 30)[^1];
        Require(alone.All(item => item.Value.SequenceEqual(heard[item.Key])), "The rope breaks the same with and without the Event Points.");
        // The deaths of a rope that does not die: the old kinds do not hold broken links.
        var deaths = WithEvents(snapping, SystemName(snapping), "all");
        Require(native.Points(deaths, (uint)PointSetTable.Extract(deaths).IndexOf("Snaps"), 30).All(points => points.Length == 0), "Deaths and Emit Event hold no broken link.");

        // The ribbon over the same links ends where they broke (choice 3); Topology Points of them too. A rope that cannot
        // break is written as before.
        var sample = ParticleSamples.Create("CpuConstraintRope");
        static bool Tears(GraphSnapshot effect) => System.Text.Encoding.UTF8.GetString(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(effect))).Contains("\"tear\":1");
        Require(!Tears(sample) && Tears(EditSolver(sample, ("breakStretch", "float", 1.5))), "The rope's ribbon reads its broken links once they can break.");
        GraphSnapshot Lines(GraphSnapshot rope)
        {
            var listening = WithEvents(rope, SystemName(rope), "death");
            return listening with
            {
                Nodes = listening.Nodes.Select(node => node.Kind != GraphLayers.AttributeKind ? node : node with
                {
                    ChildGraph = node.ChildGraph! with
                    {
                        Nodes = node.ChildGraph.Nodes.Select(card => card.Kind.Value != PointSetTable.EventsKind ? card
                            : Node(PointSetTable.TopologyKind, ("topology", "string", RopeTopology)) with { Id = card.Id }).ToArray()
                    }
                }).ToArray()
            };
        }
        var lines = Lines(snapping);
        Require(PointSetTable.Extract(lines).Find("Snaps")!.TopologyRoute is { Torn: true } && PointSetTable.Extract(Lines(Rope())).Find("Snaps")!.TopologyRoute is { Torn: false },
            "Topology Points of the rope's links are torn once they can break.");
        var drawn = native.Points(lines, (uint)PointSetTable.Extract(lines).IndexOf("Snaps"), 30).Select(points => points.Length / 12).ToArray();
        Require(drawn[0] == RopeParticles && drawn[^1] < RopeParticles, $"The lines end at the broken links ({string.Join(",", drawn)}).");

        Reject(WithEvents(Rope(), SystemName(Rope()), PointSetTable.BrokenEventsValue), "never breaks a link");
        Reject(WithEvents(snapping, "", PointSetTable.BrokenEventsValue), "choose the particle system or the Point Set");
        Reject(WithEvents(snapping, "Nowhere", PointSetTable.BrokenEventsValue), "not a particle system or a Point Set of this effect");
        Reject(WithEvents(snapping, "Snaps", PointSetTable.BrokenEventsValue), "has no Constraint");
        var plain = CpuParticleCompilationTests.Fixture();
        Reject(WithEvents(plain, SystemName(plain), PointSetTable.BrokenEventsValue), "has no Constraint");
    }

    private static string SystemName(GraphSnapshot graph) => graph.Nodes.First(node => CpuParticleSchema.IsContainer(node.Kind)).Name;

    private static GraphSnapshot WithEvents(GraphSnapshot graph, string source, string kind)
    {
        var events = Node(PointSetTable.EventsKind, ("system", "string", source), ("events", "string", kind));
        var output = Node(PointSetTable.OutputKind, ("name", "string", "Snaps"));
        var definition = GraphNodeDefinition.Find(GraphLayers.AttributeKind)!;
        var layer = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            ChildGraph: new GraphSnapshot([events, output], [new(events.Id, output.Id, "model", "points")]));
        return graph with { Nodes = [.. graph.Nodes, layer] };
    }

    // ---- graphs ----

    /// <summary>
    /// A rope of <see cref="RopeParticles"/> burst particles in a line along +X, <see cref="RopeSpacing"/> apart,
    /// the first pinned (InvMass = min(index, 1)); gravity scaled by InvMass; a Chain solver after the Update output.
    /// <paramref name="spread"/> launches particle k at k × spread m/s along +X.
    /// </summary>
    internal static GraphSnapshot Rope(double breakStretch = 0, double spread = 0, GraphNodeKind? rule = null)
    {
        var entry = Node("CpuParticleStageEvent");
        var input = Node("CpuParticleAttributesInput");
        var output = Node("CpuParticleAttributesOutput");
        var index = Node("Subtract", ("b", "float", 1d));
        var x = Node("Multiply", ("b", "float", RopeSpacing));
        var place = Node("ComposeVector4", ("g", "float", 0d), ("b", "float", 0d));
        var point = Node("Vector4ToVector3");
        var pin = Node("Min", ("b", "float", 1d));
        var speed = Node("Multiply", ("b", "float", spread));
        var launch = Node("ComposeVector4", ("g", "float", 0d), ("b", "float", 0d));
        var velocity = Node("Vector4ToVector3");
        var life = Node("Float", ("value", "float", 100d));
        var spawn = new GraphSnapshot([entry, input, output, index, x, place, point, pin, speed, launch, velocity, life],
        [
            new(entry.Id, output.Id, "signal", "then"),
            new(input.Id, index.Id, "a", "id"),
            new(index.Id, x.Id, "a"), new(x.Id, place.Id, "r"), new(place.Id, point.Id, "a", "value"),
            new(point.Id, output.Id, "position"),
            new(index.Id, pin.Id, "a"), new(pin.Id, output.Id, "invMass", "value"),
            new(index.Id, speed.Id, "a"), new(speed.Id, launch.Id, "r"), new(launch.Id, velocity.Id, "a", "value"),
            new(velocity.Id, output.Id, "velocity"),
            new(life.Id, output.Id, "life")
        ]);
        var tick = Node("CpuParticleStageEvent");
        var attributes = Node("CpuParticleAttributesInput");
        var mass = Node("ScalarToVector3");
        var gravity = Node("MultiplyVector3", ("a", "vector3", new[] { 0d, -9.81, 0 }));
        var motion = Node("CpuParticleIntegrateMotion");
        var update = Node("CpuParticleAttributesOutput");
        var solver = Node(CpuParticleCompilation.ConstraintSolverKind, ("stretchTopology", "string", RopeTopology),
            ("iterations", "int", 32), ("substeps", "int", 2), ("breakStretch", "float", breakStretch));
        var updateGraph = new GraphSnapshot([tick, attributes, mass, gravity, motion, update],
        [
            new(tick.Id, update.Id, "signal", "then"),
            new(attributes.Id, mass.Id, "a", "invMass"), new(mass.Id, gravity.Id, "b"),
            new(gravity.Id, motion.Id, "acceleration"),
            new(attributes.Id, motion.Id, "position", "position"), new(attributes.Id, motion.Id, "velocity", "velocity"),
            new(attributes.Id, motion.Id, "delta", "stepDelta"),
            new(motion.Id, update.Id, "position", "position"), new(motion.Id, update.Id, "velocity", "velocity")
        ]);
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticle");
        var child = CpuParticleSchema.CreateChild(definition.Kind);
        child = child with
        {
            Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
            {
                "CpuParticleSpawn" => node with { ChildGraph = spawn },
                "CpuParticleUpdate" => node with { ChildGraph = updateGraph },
                _ => node
            }).ToArray()
        };
        var system = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType, definition.PortCategory,
            ChildGraph: child,
            Parameters: [Parameter("rate", "float", 0d), Parameter("burst", "int", RopeParticles), Parameter("capacity", "int", 16)]);
        system = GraphLayers.EnsureParticleConstraint(system, out var cards);
        system = system with
        {
            ChildGraph = system.ChildGraph! with
            {
                Nodes = system.ChildGraph.Nodes.Select(node => node.Id == cards.Id ? cards with { ChildGraph = new([solver], []) } : node).ToArray()
            }
        };
        // The links: the particle's Topology Graph joins it in birth order (Chain) as ◆ RopeTopology.
        system = GraphLayers.EnsureParticleTopology(system, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var join = Node((rule ?? TopologyLayer.ChainKind).Value);
        var named = Node(TopologyLayer.OutputKind.Value, (TopologyLayer.OutputParameter, "string", RopeTopology));
        var topology = new GraphSnapshot([source, join, named],
            [new(source.Id, join.Id, TopologyLayer.DrawPort), new(join.Id, named.Id, TopologyLayer.DrawPort)]);
        system = system with
        {
            ChildGraph = system.ChildGraph! with
            {
                Nodes = system.ChildGraph.Nodes.Select(node => node.Id == container.Id ? container with { ChildGraph = topology } : node).ToArray()
            }
        };
        return new GraphSnapshot([system], []);
    }

    // RestScale = value for every particle, written by the stage's Particle Stage Output.
    private static GraphSnapshot WithRestScale(GraphSnapshot graph, double value, string stageName = "CpuParticleSpawn") =>
        EditStage(graph, stageName, stage =>
        {
            var number = Node("Float", ("value", "float", value));
            return stage with
            {
                Nodes = [.. stage.Nodes, number],
                Connections = [.. stage.Connections, new(number.Id, Single(stage, "CpuParticleAttributesOutput").Id, "restScale", null)]
            };
        });

    private static GraphSnapshot EditSolver(GraphSnapshot graph, params (string Id, string Type, object Value)[] values) =>
        EditCards(graph, stage => stage with
        {
            Nodes = stage.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) != CpuParticleCompilation.ConstraintSolverKind ? node : node with
            {
                Parameters = [.. (node.Parameters ?? []).Where(p => values.All(v => v.Id != p.Id)), .. values.Select(v => Parameter(v.Id, v.Type, v.Value))]
            }).ToArray()
        });

    private static GraphNodeSnapshot Shape(string shape, params (string Id, string Type, object Value)[] values) =>
        Node("CpuParticleConstraintShape", [("shape", "string", shape), .. values]);

    // The shapes in this order, top to bottom, above the solver.
    private static GraphSnapshot WithShapes(GraphSnapshot graph, params GraphNodeSnapshot[] shapes) =>
        EditCards(graph, cards =>
        {
            var chain = shapes.Append(Single(cards, CpuParticleCompilation.ConstraintSolverKind)).ToArray();
            return new GraphSnapshot(chain, [.. chain.Skip(1).Select((node, index) => new GraphConnectionSnapshot(chain[index].Id, node.Id, "shapes"))]);
        });

    private static GraphSnapshot EditCards(GraphSnapshot graph, Func<GraphSnapshot, GraphSnapshot> edit) =>
        EditStage(graph, GraphLayers.ParticleConstraintLayerKind, edit);

    private static GraphSnapshot WithoutLayer(GraphSnapshot graph) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.ChildGraph is not { } child ? node : node with
        {
            ChildGraph = child with { Nodes = child.Nodes.Where(item => item.Kind != GraphLayers.ParticleConstraintKind).ToArray() }
        }).ToArray()
    };

    private static double BoxGap(double[] position, double[] center, double[] half) =>
        Math.Sqrt(Enumerable.Range(0, 3).Sum(axis => Math.Pow(Math.Max(Math.Abs(position[axis] - center[axis]) - half[axis], 0), 2)));

    private static GraphSnapshot EditStage(GraphSnapshot graph, string stageName, Func<GraphSnapshot, GraphSnapshot> edit)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var child = system.ChildGraph!;
        system = system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) == stageName ? node with { ChildGraph = edit(node.ChildGraph!) } : node).ToArray()
            }
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    private static void Reject(GraphSnapshot graph, string message)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error) when (error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"A Constraint Solver error mentioning \"{message}\" was expected.");
    }

    private static GraphNodeSnapshot Single(GraphSnapshot graph, string name) =>
        graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == name);

    private static GraphNodeSnapshot Node(string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters.Select(p => Parameter(p.Id, p.Type, p.Value)).ToArray());
    }

    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
