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
        // The steps of a Repeat run only for a picture that reads the last one (#542).
        var repeat = operations.Any(op => op.Kind == ProceduralResourceSchema.LastPictureKind) ? recipe.Repeat : null;
        if (repeat is not null)
        {
            Take(repeat.Start);
            Take(repeat.Next);
            repeat = repeat with { Start = PixelSource.Map(repeat.Start, row => mapping[row]), Next = PixelSource.Map(repeat.Next, row => mapping[row]) };
        }
        return recipe with
        {
            Operations = operations.ToArray(), OutputRegister = PixelSource.Map(recipe.OutputRegister, row => mapping[row]),
            NormalRegister = PixelSource.Map(normal, row => mapping[row]), Repeat = repeat
        };
    }
    /// <summary>A texture that a material reads.</summary>
    /// <param name="Producer">The Procedural Texture or the fluid, or null while the slot has neither.</param>
    /// <param name="Output">Of a fluid: the output that the engine hands over.</param>
    /// <param name="Slot">The first slot of the material that has it.</param>
    /// <param name="Readers">The nodes of the material that read it.</param>
    internal sealed record ReadTexture(Guid? Producer, string? Output, int Slot, IReadOnlyList<ProceduralPixelOperation> Readers);

    /// <summary>
    /// The different textures of a compiled material, in the order of their slots: one that is wired to two slots is there once, and
    /// one that no node of the picture reads is not (#356). An engine gives them its slots in this order.
    /// </summary>
    internal static IReadOnlyList<ReadTexture> Textures(ProceduralRecipe compiled, Func<int, (Guid? Id, string? Output)> producer) =>
        [.. compiled.Operations.Where(op => ProceduralResourceSchema.SamplesTexture(op.Kind))
            .GroupBy(op => (int)op.Values[0]).OrderBy(slot => slot.Key)
            .Select(slot => (Slot: slot.Key, Producer: producer(slot.Key), Readers: slot))
            .GroupBy(slot => slot.Producer.Id is { } id ? (id, slot.Producer.Output, -1) : (Guid.Empty, null, slot.Slot))
            .Select(texture => new ReadTexture(texture.First().Producer.Id, texture.First().Producer.Output, texture.First().Slot, [.. texture.SelectMany(slot => slot.Readers)]))];

    /// <summary>The compiled material as an engine runs it: each node that reads a texture names its place in <paramref name="textures"/>.</summary>
    internal static ProceduralRecipe WithEngineSlots(ProceduralRecipe compiled, IReadOnlyList<ReadTexture> textures)
    {
        var places = textures.SelectMany((texture, place) => texture.Readers.Select(reader => (reader.Id, place))).ToDictionary(item => item.Id, item => item.place);
        return textures.Count == 0 ? compiled : compiled with
        {
            Operations = [.. compiled.Operations.Select(op => places.TryGetValue(op.Id, out var place) ? op with { Values = [place, .. op.Values[1..]] } : op)]
        };
    }
}
