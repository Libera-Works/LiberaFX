using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

internal static class ProceduralPixelCompilation
{
    /// <summary>
    /// The program engines run: the RGBA output mapping lowered to its operation, then the operations the output reads,
    /// in the order the wires give (each after its inputs, first input first). The order of the saved nodes never
    /// matters: the same wires make the same bytes.
    /// </summary>
    internal static ProceduralRecipe Compile(ProceduralRecipe recipe) => Prune(ProceduralResourceSchema.WithOutputChannels(recipe));

    internal static ProceduralRecipe Prune(ProceduralRecipe recipe)
    {
        var mapping = new uint[recipe.Operations.Length + 1];
        var operations = new List<ProceduralPixelOperation>();
        // Inputs always are earlier rows (ProceduralResourceSchema.Validate), so this ends.
        void Visit(uint source)
        {
            var register = PixelSource.Row(source);
            if (register == 0 || mapping[register] != 0) return;
            var op = recipe.Operations[register - 1];
            for (var c = 0; c < ProceduralResourceSchema.PixelInputCount(op.Kind); ++c)
                Visit(ProceduralResourceSchema.PixelInput(op, c));
            foreach (var channel in ProceduralResourceSchema.OutputChannelRegisters(op)) Visit(channel);
            operations.Add(ProceduralResourceSchema.MapPixelInputs(op, row => mapping[row]));
            mapping[register] = (uint)operations.Count;
        }
        Visit(recipe.OutputRegister);
        return recipe with { Operations = operations.ToArray(), OutputRegister = PixelSource.Map(recipe.OutputRegister, row => mapping[row]) };
    }
    internal static HashSet<int> TextureSlots(GraphNodeSnapshot node, ProceduralRecipe recipe,
        ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var result = new HashSet<int>();
        foreach (var op in recipe.Operations.Where(op => ProceduralResourceSchema.SamplesTexture(op.Kind)))
        {
            if (incoming[node.Id].Any(edge => edge.TargetPortId == ProceduralResourceSchema.Port(op.Id, 0)))
                result.UnionWith([0, 1, 2, 3]);
            else result.Add((int)op.Values[0]);
        }
        return result;
    }
}
