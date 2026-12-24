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
        // Inputs always are earlier rows (ProceduralResourceSchema.Validate), so this ends. A stack and not recursion: a graph can have
        // any number of nodes, and a chain of them can be longer than the thread's stack is deep.
        var open = new Stack<(uint Register, IEnumerator<uint> Sources)>();
        void Open(uint source)
        {
            var register = PixelSource.Row(source);
            if (register == 0 || mapping[register] != 0) return;
            var op = recipe.Operations[register - 1];
            open.Push((register, Enumerable.Range(0, ProceduralResourceSchema.PixelInputCount(op.Kind)).Select(c => ProceduralResourceSchema.PixelInput(op, c))
                .Concat(ProceduralResourceSchema.OutputChannelRegisters(op)).ToList().GetEnumerator()));
        }
        void Take(uint source)
        {
            Open(source);
            while (open.Count > 0)
            {
                var (register, sources) = open.Peek();
                if (sources.MoveNext()) { Open(sources.Current); continue; }
                open.Pop();
                operations.Add(ProceduralResourceSchema.MapPixelInputs(recipe.Operations[register - 1], row => mapping[row]));
                mapping[register] = (uint)operations.Count;
            }
        }
        Take(recipe.OutputRegister);
        // The Normal slot runs only for a node of the picture that looks at the normal (#490).
        var normal = operations.Any(ProceduralResourceSchema.ReadsNormal) ? recipe.NormalRegister : 0;
        Take(normal);
        return recipe with
        {
            Operations = operations.ToArray(), OutputRegister = PixelSource.Map(recipe.OutputRegister, row => mapping[row]),
            NormalRegister = PixelSource.Map(normal, row => mapping[row])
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
