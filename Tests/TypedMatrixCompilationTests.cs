using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

/// <summary>#144: matrix nodes compile as typed VM operations; boundaries and mixed types.</summary>
internal static class TypedMatrixCompilationTests
{
    public static void Run()
    {
        // Compose (3x4) -> Inverse -> Transform Point, and a Break whose row 3 is the implied (0, 0, 0, 1).
        var compose = Node("MatrixCompose");
        var inverse = Node("MatrixInverse");
        var point = Node("TransformPoint");
        var split = Node("MatrixBreak");
        var graph = new GraphSnapshot([compose, inverse, point, split],
        [
            new(compose.Id, inverse.Id, "matrix", "value"),
            new(inverse.Id, point.Id, "matrix", "value"),
            new(inverse.Id, split.Id, "matrix", "value")
        ]);
        var bytes = VfxProgram.Compile(graph).ToBinary();
        Require(LfxbReader.Instruction(bytes, LfxbReader.IndexOf(bytes, compose.Id))?.Op == VmOp.ComposeMatrixM34 &&
                LfxbReader.Instruction(bytes, LfxbReader.IndexOf(bytes, inverse.Id))?.Op == VmOp.InverseM34 &&
                LfxbReader.Instruction(bytes, LfxbReader.IndexOf(bytes, point.Id))?.Op == VmOp.TransformPointM34,
            "Matrix nodes must compile to one typed operation each, keeping their ids.");
        var inverseValues = LfxbReader.Values(bytes, LfxbReader.IndexOf(bytes, inverse.Id));
        Require(inverseValues.Select(value => value.Type).SequenceEqual([VmType.Matrix3x4, VmType.Float]) &&
                inverseValues[1].Offset == inverseValues[0].Offset + 12, "Inverse must expose value and valid fields.");
        var breakIndex = LfxbReader.IndexOf(bytes, split.Id);
        var rows = LfxbReader.Values(bytes, breakIndex);
        Require(LfxbReader.Instruction(bytes, breakIndex) is null && rows.Length == 4 &&
                rows.Take(3).Select((row, index) => row.Offset == inverseValues[0].Offset + (uint)index * 4).All(ok => ok) &&
                (rows[3].Offset & 0x80000000u) != 0, "Break of a 3x4 must alias rows 0-2 and read row 3 from the constant pool.");
        Require(LfxbReader.Constant(bytes, LfxbReader.IndexOf(bytes, compose.Id), 1).SequenceEqual([0d, 1, 0, 0]) &&
                LfxbReader.Parameters(bytes).All(item => item.Node != LfxbReader.IndexOf(bytes, compose.Id) || item.Slot < 3),
            "A 3x4 Compose keeps rows 0-2 as PMAP slots 0-2.");

        // Compose 4x4 feeding a 3x3 Compose's multiply: mixed types name the conversion node.
        var wide = Node("MatrixCompose", ("type", GraphMatrixTypes.TypeEnum, 2));
        var narrow = Node("MatrixCompose");
        var multiply = Node("MatrixMultiply");
        var mixed = new GraphSnapshot([wide, narrow, multiply],
            [new(wide.Id, multiply.Id, "parent", "value"), new(narrow.Id, multiply.Id, "local", "value")]);
        try
        {
            VfxProgram.Compile(mixed);
            throw new InvalidOperationException("Mixed matrix types must not compile.");
        }
        catch (InvalidDataException error) when (error.Data[GraphTypeDiagnostics.ExceptionDataKey] is IReadOnlyList<GraphTypeDiagnostic> found)
        {
            Require(found.Single() is { SourceType: GraphMatrixTypes.Matrix3x4, ExpectedType: GraphMatrixTypes.Matrix4x4 } diagnostic &&
                    diagnostic.Conversion.Candidates.Single().Node.TypeName == "ToMatrix4x4",
                "The mixed-type diagnostic must suggest To Matrix 4x4.");
        }

        // A conversion resolves the mismatch; To Matrix 3x4 from a 4x4 has a computed Valid.
        var widen = Node("ToMatrix4x4");
        var fixedGraph = new GraphSnapshot([wide, narrow, multiply, widen],
            [new(wide.Id, multiply.Id, "parent", "value"), new(narrow.Id, widen.Id, "matrix", "value"),
             new(widen.Id, multiply.Id, "local", "value")]);
        var fixedBytes = VfxProgram.Compile(fixedGraph).ToBinary();
        Require(LfxbReader.Instruction(fixedBytes, LfxbReader.IndexOf(fixedBytes, multiply.Id))?.Op == VmOp.MatrixMultiplyM44 &&
                LfxbReader.Instruction(fixedBytes, LfxbReader.IndexOf(fixedBytes, widen.Id))?.Op == VmOp.ToMatrix4x4M34,
            "To Matrix 4x4 must make the multiply 4x4.");
        var shrink = Node("ToMatrix3x4");
        var shrinkBytes = VfxProgram.Compile(new GraphSnapshot([wide, shrink], [new(wide.Id, shrink.Id, "matrix", "value")])).ToBinary();
        Require(LfxbReader.Instruction(shrinkBytes, LfxbReader.IndexOf(shrinkBytes, shrink.Id))?.Op == VmOp.ToMatrix3x4M44,
            "To Matrix 3x4 from a 4x4 must use ToMatrix3x4M44.");

        // An unconnected matrix input is the identity of its type.
        var lone = Node("MatrixInverse");
        var loneBytes = VfxProgram.Compile(new GraphSnapshot([lone], [])).ToBinary();
        Require(LfxbReader.Constant(loneBytes, 0, 0).SequenceEqual([1d, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]),
            "An unconnected Matrix input must be the 3x4 identity.");
        Console.WriteLine("Typed matrix compilation checks passed.");
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters.Select(parameter =>
                new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
