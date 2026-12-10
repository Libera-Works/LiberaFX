using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

internal static class ProceduralPixelCompilation
{
    /// <summary>The program engines run: the RGBA output mapping lowered to its operation, then unused operations removed.</summary>
    internal static ProceduralRecipe Compile(ProceduralRecipe recipe) => Prune(ProceduralResourceSchema.WithOutputChannels(recipe));

    internal static ProceduralRecipe Prune(ProceduralRecipe recipe)
    {
        var used = new bool[recipe.Operations.Length + 1];
        void Visit(uint register)
        {
            if (register == 0 || used[register]) return;
            used[register] = true;
            var op = recipe.Operations[register - 1];
            for (var c = 0; c < ProceduralResourceSchema.PixelInputCount(op.Kind); ++c)
                Visit(ProceduralResourceSchema.PixelInput(op, c));
            foreach (var source in ProceduralResourceSchema.OutputChannelRegisters(op)) Visit(source);
        }
        Visit(recipe.OutputRegister);
        var mapping = new uint[used.Length]; var count = 0u;
        for (var i = 1; i < used.Length; ++i) if (used[i]) mapping[i] = ++count;
        return recipe with
        {
            Operations = recipe.Operations.Where((_, i) => used[i + 1]).Select(op =>
                ProceduralResourceSchema.MapPixelInputs(op, source => mapping[source])).ToArray(),
            OutputRegister = mapping[recipe.OutputRegister]
        };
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
