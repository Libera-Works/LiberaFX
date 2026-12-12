using System.Buffers.Binary;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

public static class Int32CompilationTests
{
    public static void Run()
    {
        var int32 = Definition("Int32");
        var operations = new[] { "Int32Add", "Int32Subtract", "Int32Multiply", "Int32Divide" };
        var fixtureDirectory = Environment.GetEnvironmentVariable("LIBERAFX_INT32_FIXTURE_DIR");
        if (!string.IsNullOrWhiteSpace(fixtureDirectory))
            Directory.CreateDirectory(fixtureDirectory);

        foreach (var kind in operations)
        {
            var left = Node(int32,
                new NodeParameterSnapshot("value", "int", JsonSerializer.SerializeToElement(14)));
            var right = Node(int32,
                new NodeParameterSnapshot("value", "int", JsonSerializer.SerializeToElement(3)));
            var operation = Node(Definition(kind));
            var program = VfxProgram.Compile(new GraphSnapshot([left, right, operation],
            [
                new(left.Id, operation.Id, "a"),
                new(right.Id, operation.Id, "b")
            ]));
            var bytes = program.ToBinary();
            VerifyInt32TypeTable(bytes, GraphValueType.Int32, GraphValueType.Int32, GraphValueType.Int32);
            if (!string.IsNullOrWhiteSpace(fixtureDirectory))
                WriteNativeFixture(fixtureDirectory, $"{kind}.lfxp", program);
        }

        var floatNode = Node(Definition("Float"),
            new NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement(3.9)));
        var toInt = Node(Definition("FloatToInt32"));
        var toFloat = Node(Definition("Int32ToFloat"));
        var conversion = VfxProgram.Compile(new GraphSnapshot([floatNode, toInt, toFloat],
        [
            new(floatNode.Id, toInt.Id, "a"),
            new(toInt.Id, toFloat.Id, "a")
        ]));
        VerifyInt32TypeTable(conversion.ToBinary(),
            GraphValueType.Float, GraphValueType.Int32, GraphValueType.Float);
        if (!string.IsNullOrWhiteSpace(fixtureDirectory))
            WriteNativeFixture(fixtureDirectory, "Conversions.lfxp", conversion);

        var absolute = Node(GraphNodeDefinition.Core.Single(item => item.Name == "Abs"));
        var mixed = VfxProgram.Compile(new GraphSnapshot([floatNode, toInt, toFloat, absolute],
        [
            new(floatNode.Id, toInt.Id, "a"),
            new(toInt.Id, toFloat.Id, "a"),
            new(toFloat.Id, absolute.Id, "a")
        ]));
        VerifyInt32TypeTable(mixed.ToBinary(),
            GraphValueType.Float, GraphValueType.Int32, GraphValueType.Float, GraphValueType.Float);
        if (!string.IsNullOrWhiteSpace(fixtureDirectory))
            WriteNativeFixture(fixtureDirectory, "Mixed.lfxp", mixed);

        var groupInput = Node(Definition("GroupInputInt32"));
        var groupOutput = Node(Definition("GroupOutputInt32"));
        var groupDefinition = Definition("GraphGroup");
        var grouped = new GraphNodeSnapshot(Guid.NewGuid(), groupDefinition.Kind, "Int32 boundary",
            0, 0, groupDefinition.PortType, groupDefinition.PortCategory,
            ChildGraph: new GraphSnapshot([groupInput, groupOutput],
                [new(groupInput.Id, groupOutput.Id)]));
        var source = Node(int32,
            new NodeParameterSnapshot("value", "int", JsonSerializer.SerializeToElement(-17)));
        var multiplier = Node(int32,
            new NodeParameterSnapshot("value", "int", JsonSerializer.SerializeToElement(3)));
        var multiply = Node(Definition("Int32Multiply"));
        var groupProgram = VfxProgram.Compile(new GraphSnapshot([source, grouped, multiplier, multiply],
        [
            new(source.Id, grouped.Id, GroupBoundarySchema.InputPortId(groupInput.Id)),
            new(grouped.Id, multiply.Id, "a", GroupBoundarySchema.OutputPortId(groupOutput.Id)),
            new(multiplier.Id, multiply.Id, "b")
        ]));
        var groupBytes = groupProgram.ToBinary();
        VerifyInt32TypeTable(groupBytes, GraphValueType.Int32, GraphValueType.Int32,
            GraphValueType.Int32, GraphValueType.Int32, GraphValueType.Int32);
        if (!string.IsNullOrWhiteSpace(fixtureDirectory))
            WriteNativeFixture(fixtureDirectory, "GroupBoundary.lfxp", groupProgram);

        var badTarget = Node(Definition("Int32Add"));
        var mismatched = new GraphSnapshot([floatNode, badTarget], [new(floatNode.Id, badTarget.Id, "a")]);
        try
        {
            VfxProgram.Compile(mismatched);
            throw new InvalidOperationException("Float was accepted as an Int32 input.");
        }
        catch (InvalidDataException) { }

        var invalidLiteral = Node(int32,
            new NodeParameterSnapshot("value", "int", JsonSerializer.SerializeToElement(1.5)));
        try
        {
            VfxProgram.Compile(new GraphSnapshot([invalidLiteral], []));
            throw new InvalidOperationException("A fractional Int32 literal was accepted.");
        }
        catch (InvalidDataException) { }
    }

    private static void WriteNativeFixture(string directory, string name, VfxProgram program)
    {
        var package = new SpawnableGroupPackage(program.ToPackageBinary(), []);
        File.WriteAllBytes(Path.Combine(directory, name), SpawnableGroupPackageBinary.Serialize(package));
    }

    private static void VerifyInt32TypeTable(byte[] bytes, params GraphValueType[] expectedTypes)
    {
        // #144: each node's first VALS record carries its type; Int32 and Enum are Int32 (Enum flagged).
        Require(LfxbReader.NodeCount(bytes) == expectedTypes.Length, "Every node must have a node record.");
        Require(Enumerable.Range(0, expectedTypes.Length).All(index =>
            {
                var values = LfxbReader.Values(bytes, index);
                var expected = LiberaFx.Services.Compilation.VfxProgram.VmTypeOf(expectedTypes[index]);
                return expectedTypes[index] == GraphValueType.None ? values.Length == 0 :
                    values.Length != 0 && values[0].Type == expected &&
                    ((values[0].Flags & 2) != 0) == (expectedTypes[index] == GraphValueType.Enum);
            }),
            "Compiler output and group boundary lowering must preserve exact semantic type tags.");
    }

    private static GraphNodeDefinition Definition(string kind) =>
        GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);

    private static GraphNodeSnapshot Node(GraphNodeDefinition definition, params NodeParameterSnapshot[] parameters) =>
        new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
            definition.PortType, definition.PortCategory, Parameters: parameters);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
