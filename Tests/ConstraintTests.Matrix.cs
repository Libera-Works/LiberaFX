using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #461 the Matrix pin of a Constraint Shape: it places the shape, follows the owner, pushes and carries along with its own speed.
public static partial class ConstraintTests
{
    private static void VerifyShapeMatrix()
    {
        using var native = new Native();
        static byte[] Bytes(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        static double[] At(double x, double y, double z) => [1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z];

        // A matrix node that feeds nothing changes nothing.
        var graph = WithShapes(Rope(), Shape("plane", ("offset", "float", -.4)));
        Require(Bytes(EditCards(graph, cards => cards with { Nodes = [.. cards.Nodes, Node("OwnerMatrix"), Node("Transform")] })).SequenceEqual(Bytes(graph)),
            "A matrix without a wire to a shape leaves the package as it is.");

        // The same floor, by its settings and by its matrix.
        var plain = native.Run(graph, 120);
        var placed = native.Run(WithMatrix(WithShapes(Rope(), Shape("plane")), Node("Transform", ("position", "vector3", new[] { 0, -.4, 0 }))), 120);
        Require(plain.Zip(placed).All(pair => pair.First.All(item => Distance(item.Value, pair.Second[item.Key]) < 1e-5)), "A Transform places the shape.");

        // The floor follows the owner: it goes up from below and lifts the rope, and with friction it takes the rope along.
        var follows = WithMatrix(WithShapes(EditSolver(Rope(), ("collideFriction", "float", .9)), Shape("plane", ("offset", "float", -.4))), Node("OwnerMatrix"));
        GraphValidator.ValidateDocument(follows);
        var still = native.Run(follows, 180, _ => At(0, 0, 0));
        double Up(int frame) => Math.Clamp((frame - 90) * .005, 0, .3);
        var lifted = native.Run(follows, 180, frame => At(0, Up(frame), 0));
        Require(Enumerable.Range(1, 180).All(frame => lifted[frame - 1].Values.All(position => position[1] >= -.4 + Up(frame) - 1e-4)), "The floor lifts the rope with it.");
        var dragged = native.Run(follows, 180, frame => At(0, 0, Up(frame)));
        var (last, before) = (dragged[^1][RopeParticles][2], still[^1][RopeParticles][2]);
        Console.WriteLine($"Rope on a floor that went 0.3 m aside: {last - before:0.###} m.");
        Require(last - before is > .1 and < .32, $"What lies on a moving shape goes along ({last - before:0.###} m).");

        // A placed effect plays as when it is played alone at that place, with a turned owner.
        double[] far = [0, 0, 1, 40, 0, 1, 0, 3, -1, 0, 0, -25];
        var library = Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : PreviewNativeLibrary.ResolveLibraryPath();
        var ball = WithMatrix(WithShapes(Rope(), Shape("sphere", ("center", "vector3", new[] { 0, -.45, -.2 }), ("radius", "float", .2))), Node("OwnerMatrix"));
        var alone = EffectNodePlayTests.Points(ball, far, library, steps: [1, 30, 60]);
        var inside = EffectNodePlayTests.Points(EffectNodePlayTests.At(new(Path.GetFullPath("rope.lfxproj"), ball, "4", []), far), At(-7, 2, 5), library, steps: [1, 30, 60]);
        for (var step = 0; step < alone.Length; step++)
            Require(alone[step].Count == RopeParticles && alone[step].Count == inside[step].Count && alone[step].Zip(inside[step]).All(pair => Distance(pair.First, pair.Second) < 1e-3),
                "A shape in a placed effect is where it is when the effect is played alone.");

        // In the editor: a matrix node goes into the Constraint graph and connects to the pin.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(WithoutLayer(Rope()));
        workspace.EnterParticleConstraint([], workspace.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Definition.Kind)).Id);
        var shape = workspace.CreateNode(new GraphNodeKind("CpuParticleConstraintShape"));
        var owner = workspace.CreateNode(new GraphNodeKind("OwnerMatrix"));
        Require(workspace.TryConnectNodes(owner, shape, out var error, targetPortId: "matrix"), "Owner Matrix connects to the shape: " + error);
        Require(!workspace.TryConnectNodes(shape, owner, out _), "A shape does not feed a matrix.");
    }

    // `matrix` feeds the Matrix pin of every shape of the system's Constraint.
    private static GraphSnapshot WithMatrix(GraphSnapshot graph, GraphNodeSnapshot matrix) => EditCards(graph, cards => cards with
    {
        Nodes = [.. cards.Nodes, matrix],
        Connections = [.. cards.Connections, .. cards.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == CpuParticleCompilation.ConstraintShapeKind)
            .Select(shape => new GraphConnectionSnapshot(matrix.Id, shape.Id, "matrix", "value"))]
    });
}
