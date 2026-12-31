namespace LiberaFx.Converter.Ir;

/// <summary>
/// Places for the values, by linear scan in the order of the instructions: a place is free again after the last reader, and a result may take the place of
/// an operand that it reads last, because every VM loads the operands before it stores. A constant has no place here. It can need more than the target
/// has; the target says what is wrong then.
/// </summary>
public sealed class IrRegisters
{
    private readonly Dictionary<IrInstruction, int> _places = [];
    private readonly List<bool> _free = [];

    /// <summary>The words that the program needs.</summary>
    public int Words { get; private set; }
    /// <summary>The first word of a value.</summary>
    public int this[IrInstruction value] => _places[value];

    /// <param name="width">The words of a type.</param>
    /// <param name="align">A place starts at a multiple of this for a value of that many words.</param>
    /// <param name="kept">The first words, which belong to something else.</param>
    public static IrRegisters Assign(IrProgram program, Func<IrType, int> width, Func<int, int> align, int kept = 0)
    {
        var result = new IrRegisters { Words = kept };
        for (var word = 0; word < kept; word++) result._free.Add(false);
        var last = new Dictionary<IrInstruction, int>();
        for (var index = 0; index < program.Instructions.Count; index++)
            foreach (var input in program.Instructions[index].Inputs) last[input.Value] = index;
        for (var index = 0; index < program.Instructions.Count; index++)
        {
            var item = program.Instructions[index];
            if (item.Is(IrFlags.Constant)) continue;
            foreach (var input in item.Inputs)
                if (last[input.Value] == index && !input.Value.Is(IrFlags.Constant)) result.Mark(result[input.Value], width(input.Value.Type), true);
            if (item.Is(IrFlags.NoValue)) continue;
            var words = width(item.Type);
            var at = result.Find(words, align(words));
            result._places.Add(item, at);
            result.Words = Math.Max(result.Words, at + words);
            result.Mark(at, words, !last.ContainsKey(item));
        }
        return result;
    }

    private int Find(int words, int align)
    {
        for (var at = 0; ; at += align)
        {
            while (_free.Count < at + words) _free.Add(true);
            if (!_free.GetRange(at, words).Contains(false)) return at;
        }
    }

    private void Mark(int at, int words, bool free)
    {
        for (var word = at; word < at + words; word++) _free[word] = free;
    }
}
