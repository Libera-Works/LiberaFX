using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// #156: Quaternion (constant) and Quaternion To Matrix. The constant lowers to a normalized Vector4 constant; Quaternion
/// To Matrix is the typed VM operation (Matrix3x3) and, for the GPU Render Graph, row-form vector math. The row form is
/// evaluated here with a small reference interpreter and compared with the rotation matrix of the quaternion.
/// Rotate Vector (Matrix) is Transform Direction (w = 0), checked for being typed and available on the GPU too.
/// </summary>
internal static class QuaternionMatrixNodeTests
{
    public static void Run()
    {
        ConstantLowering();
        TypedQuaternionToMatrix();
        RowFormMatchesRotation();
        GpuRenderGraphCompiles();
        AxisOfZero();
    }

    // #562: an axis of 0 gives no rotation. Set by hand it is a mistake, so the card says so; a wire may give anything.
    private static void AxisOfZero()
    {
        var (set, usual, wired, source) = (Node("QuaternionAxisAngle", ("axis", "vector3", new double[3])), Node("QuaternionAxisAngle"), Node("QuaternionAxisAngle", ("axis", "vector3", new double[3])), Node("FloatX3"));
        var workspace = new ViewModels.Graph.GraphWorkspaceViewModel(new Models.Commands.UndoRedoManager());
        workspace.InitializeFromSnapshot(new GraphSnapshot([set, usual, wired, source], [new(source.Id, wired.Id, "axis")]));
        bool Noted(GraphNodeSnapshot node) => workspace.Nodes.Single(item => item.Id == node.Id).HasCardNote;
        Require(Noted(set) && !Noted(usual) && !Noted(wired), "Only the card with an axis of 0 and no wire has a note.");
    }

    private static void ConstantLowering()
    {
        var constant = Node("QuaternionConstant", ("value", "vector4", new[] { 0d, 0d, 2d, 2d }));
        var lowered = QuaternionConstantLowering.Lower(new GraphSnapshot([constant], []));
        var node = lowered.Nodes.Single();
        Require(node.Id == constant.Id && node.Kind == GraphNodeKind.FloatX4, "Quaternion lowers to a Vector4 constant with the same id.");
        var value = node.Parameters!.Single(item => item.Id == "value").Value.EnumerateArray().Select(item => item.GetDouble()).ToArray();
        Require(Close(value, [0, 0, Math.Sqrt(0.5), Math.Sqrt(0.5)]), "Quaternion is normalized when the effect compiles.");
        var unset = QuaternionConstantLowering.Lower(new GraphSnapshot([Node("QuaternionConstant")], [])).Nodes.Single();
        Require(Close(unset.Parameters!.Single().Value.EnumerateArray().Select(item => item.GetDouble()).ToArray(), [0, 0, 0, 1]),
            "An unedited Quaternion is no rotation.");
        RequireInvalid(() => VfxProgram.Compile(new GraphSnapshot([Node("QuaternionConstant", ("value", "vector4", new double[4]))], [])),
            "A zero Quaternion is a compile error.");
        var definition = GraphNodeDefinition.Core.Single(item => item.TypeName == "QuaternionConstant");
        Require(definition.Places.Use(NodePlace.GpuRender) == PlaceUse.Usable && definition.Places.Use(NodePlace.CpuUpdate) == PlaceUse.Usable,
            "Quaternion is usable on the CPU and in GPU Render Graphs.");
        // Compiles in an Effect graph feeding a quaternion custom node.
        var rotate = Node("QuaternionRotateVector");
        _ = VfxProgram.Compile(new GraphSnapshot([constant, rotate], [new(constant.Id, rotate.Id, "q")]));
    }

    private static void TypedQuaternionToMatrix()
    {
        var constant = Node("QuaternionConstant", ("value", "vector4", new[] { 0d, 0d, 1d, 1d }));
        var matrix = Node("QuaternionToMatrix");
        var rotate = Node("TransformDirection", ("direction", "vector3", new[] { 1d, 0d, 0d }));
        var graph = new GraphSnapshot([constant, matrix, rotate],
            [new(constant.Id, matrix.Id, "q"), new(matrix.Id, rotate.Id, "matrix", "value")]);
        var lowered = GraphPolymorphism.LowerWithOutputs(graph, typedMatrices: true);
        Require(lowered.MatrixTypes[matrix.Id] == GraphMatrixTypes.Matrix3x3 && lowered.MatrixTypes[rotate.Id] == GraphMatrixTypes.Matrix3x3,
            "Quaternion To Matrix is a typed Matrix3x3 and Transform Direction follows it.");
        var program = VfxProgram.Compile(graph);
        var table = program.TableInstructions.Single(item => item.NodeId == matrix.Id);
        Require(table.Op == VmOp.QuaternionToMatrix && table.Inputs.Single().Type == VmType.Float4 && table.Inputs.Single().SourceIndex >= 0,
            "Quaternion To Matrix compiles to the VM QuaternionToMatrix operation.");
        Require(program.TableInstructions.Single(item => item.NodeId == rotate.Id).Op == VmOp.TransformDirectionM33,
            "Rotate Vector (Matrix) is Transform Direction on the 3x3.");
        var unconnected = VfxProgram.Compile(new GraphSnapshot([Node("QuaternionToMatrix")], []));
        Require(unconnected.TableInstructions.Single().Inputs.Single().Defaults.SequenceEqual(new[] { 0d, 0d, 0d, 1d }),
            "An unconnected quaternion is the identity.");
    }

    private static void RowFormMatchesRotation()
    {
        foreach (var q in new[] { new[] { 0d, 0d, 1d, 1d }, new[] { 0.3, -0.5, 0.2, 0.7 }, new[] { 1d, 0d, 0d, 0d }, new[] { 0d, 0d, 0d, 3d } })
        {
            var matrix = Node("QuaternionToMatrix", ("q", "vector4", q));
            var lowered = GraphPolymorphism.LowerWithOutputs(new GraphSnapshot([matrix], []));
            var rows = lowered.Outputs[(matrix.Id, "value")];
            Require(rows.Count == 4, "The row form has four rows.");
            var evaluator = new RowEvaluator(lowered.Graph);
            var expected = Rotation(q);
            for (var row = 0; row < 4; row++)
            {
                var actual = evaluator.Value(rows[row].NodeId, rows[row].PortId);
                var want = row == 3 ? new[] { 0d, 0d, 0d, 1d } : [expected[row, 0], expected[row, 1], expected[row, 2], 0d];
                Require(Close(actual, want), $"Row {row} of ({string.Join(", ", q)}) is ({string.Join(", ", actual)}), expected ({string.Join(", ", want)}).");
            }
        }
    }

    private static void GpuRenderGraphCompiles()
    {
        GpuRenderGraph.Compile(WithQuaternion("GpuParticleModelRenderer"), new GpuEditorState());
        _ = RenderGraphCompilation.Compile(WithQuaternion("CpuParticleModelDraw"));
    }

    // A model renderer whose Orient Axes takes its Matrix from Quaternion To Matrix and its Orientation from a Quaternion.
    private static GraphNodeSnapshot WithQuaternion(string rendererType)
    {
        var renderer = RenderGraphTests.ModelRenderer(rendererType);
        var child = renderer.ChildGraph!;
        var orient = child.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.OrientAxesKind);
        var constant = Node("QuaternionConstant", ("value", "vector4", new[] { 0d, 0.5, 0d, 1d }));
        var matrix = Node("QuaternionToMatrix");
        return renderer with
        {
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes, constant, matrix],
                Connections = [.. child.Connections.Where(edge => !(edge.TargetNodeId == orient.Id && edge.TargetPortId is "matrix" or "orientation")),
                    new(constant.Id, matrix.Id, "q"), new(matrix.Id, orient.Id, "matrix", "value"), new(constant.Id, orient.Id, "orientation")]
            }
        };
    }

    // The rotation matrix of a quaternion (column vectors), in double.
    private static double[,] Rotation(double[] q)
    {
        var length = Math.Sqrt(q.Sum(lane => lane * lane));
        var (x, y, z, w) = (q[0] / length, q[1] / length, q[2] / length, q[3] / length);
        return new[,]
        {
            { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
            { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
            { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) }
        };
    }

    /// <summary>Evaluates the vector nodes the row form uses.</summary>
    private sealed class RowEvaluator(GraphSnapshot graph)
    {
        private readonly Dictionary<Guid, GraphNodeSnapshot> nodes = graph.Nodes.ToDictionary(node => node.Id);
        private readonly ILookup<Guid, GraphConnectionSnapshot> incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);

        public double[] Value(Guid id, string? port)
        {
            var node = nodes[id];
            double[] In(string name)
            {
                var edge = incoming[id].Single(item => item.TargetPortId == name);
                return Value(edge.SourceNodeId, edge.SourcePortId);
            }
            double[] Parameter() => node.Parameters!.Single(item => item.Id == "value").Value is { ValueKind: JsonValueKind.Array } array
                ? array.EnumerateArray().Select(item => item.GetDouble()).ToArray() : [node.Parameters!.Single().Value.GetDouble()];
            static double[] Cross(double[] a, double[] b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
            var lane = port switch { "x" => 0, "y" => 1, "z" => 2, "w" => 3, _ => -1 };
            return node.Kind.Value switch
            {
                "Float" or "FloatX3" or "FloatX4" => Parameter(),
                "NormalizeVector4" => In("a") is var v ? v.Select(item => item / Math.Sqrt(v.Sum(c => c * c))).ToArray() : [],
                "Vector4ToVector3" => In("a").Take(3).ToArray(),
                "BreakVector4" or "BreakVector3" => [In("a")[lane]],
                "Multiply" => [In("a")[0] * In("b")[0]],
                "ScalarToVector3" => Enumerable.Repeat(In("a")[0], 3).ToArray(),
                "CrossVector3" => Cross(In("a"), In("b")),
                "AddVector3" => In("a").Zip(In("b"), (a, b) => a + b).ToArray(),
                "MultiplyVector3" => In("a").Zip(In("b"), (a, b) => a * b).ToArray(),
                "ComposeVector4" => [In("r")[0], In("g")[0], In("b")[0], In("a")[0]],
                _ => throw new InvalidOperationException($"The row form evaluator does not know {node.Kind.Value}.")
            };
        }
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.Core.Single(item => item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters.Select(parameter => new NodeParameterSnapshot(
                parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
    }

    private static bool Close(double[] actual, double[] expected) =>
        actual.Length == expected.Length && actual.Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-9);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void RequireInvalid(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(message);
    }
}
