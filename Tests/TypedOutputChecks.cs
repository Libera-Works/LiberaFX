using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

/// <summary>
/// #144: native fixture checks name the node that holds a value in the typed VM program. A matrix is one
/// value of 9, 12 or 16 lanes (row-major; 3x3 rows 0-2 columns 0-2, 3x4 rows 0-2), not four rows.
/// Expected matrices are given as 16 lanes (4x4 row-major).
/// </summary>
internal static class TypedOutputChecks
{
    public static IReadOnlyList<(Guid NodeId, int Index, double[] Lanes)> Resolve(GraphSnapshot graph, VfxProgram program,
        Guid node, string? port, double[] expected)
    {
        var lowered = GraphPolymorphism.LowerWithOutputs(graph, typedMatrices: true);
        var instructions = program.TypedInstructions.ToList();
        int Index(Guid id)
        {
            var index = instructions.FindIndex(item => item.NodeId == id);
            return index >= 0 ? index : throw new InvalidOperationException($"Check output {id} is not compiled.");
        }
        if (lowered.Outputs.TryGetValue((node, port), out var bindings) && bindings.Count > 0)
            return bindings.Select((binding, row) => (binding.NodeId, Index(binding.NodeId),
                bindings.Count == 4 ? expected.Skip(row * 4).Take(4).ToArray() : expected)).ToArray();
        var lanes = lowered.MatrixTypes.GetValueOrDefault(node) switch
        {
            GraphMatrixTypes.Matrix3x3 when expected.Length == 16 =>
                Enumerable.Range(0, 9).Select(lane => expected[lane / 3 * 4 + lane % 3]).ToArray(),
            GraphMatrixTypes.Matrix3x4 when expected.Length == 16 => expected.Take(12).ToArray(),
            _ => expected
        };
        return [(node, Index(node), lanes)];
    }
}
