namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The values a picture needs, each made by one step from values made before it, and the constant rows they read. Equal
/// steps and equal rows exist once. An operand is a value (0: the pixel's UV), <see cref="Constant"/> or <see cref="None"/>.
/// </summary>
internal sealed class PixelProgramValues
{
    public const int Uv = 0;
    public const int None = int.MaxValue;

    internal readonly record struct Value(PixelStepKind Kind, int A, int B, int C, int D, int Table, int Variant, bool Saturate = false)
    {
        public int Input(int index) => index switch { 0 => A, 1 => B, 2 => C, _ => D };
        /// <summary>The different values it reads, in input order.</summary>
        public IEnumerable<int> Sources()
        {
            if (A is >= 0 and not None) yield return A;
            if (B is >= 0 and not None && B != A) yield return B;
            if (C is >= 0 and not None && C != A && C != B) yield return C;
            if (D is >= 0 and not None && D != A && D != B && D != C) yield return D;
        }
    }

    /// <summary>Rows that stand together. Offset is the row within them.</summary>
    internal sealed record Block(PixelRow[] Rows, Wire[] Wires, Link[] Links);
    /// <summary>A wired value block of a node, and the component each lane of a row takes from it (-1: none).</summary>
    internal readonly record struct Wire(Guid Node, int Block, int Offset, int X, int Y, int Z, int W);
    /// <summary>A lane that holds the first row of another block.</summary>
    internal readonly record struct Link(int Offset, int Lane, int Block);

    private readonly Dictionary<Value, int> _known = [];
    private readonly Dictionary<string, int> _blocks;

    public PixelProgramValues() => (_blocks, Blocks) = (new(StringComparer.Ordinal), []);
    /// <summary>No values yet, and the rows of another one: a rewriting reads the same rows and may add to them.</summary>
    public PixelProgramValues(PixelProgramValues rows) => (_blocks, Blocks) = (rows._blocks, rows.Blocks);

    public List<Value> Values { get; } = [default];
    /// <summary>The nodes whose work a value is: one, or several if their steps became one.</summary>
    public List<Guid[]> Owners { get; } = [[]];
    public List<Block> Blocks { get; }

    /// <summary>The operand of a block's first row.</summary>
    public static int Constant(int block) => -1 - block;

    /// <summary>The value of a step, and whether nothing had asked for it before.</summary>
    public (int Value, bool New) Step(Guid owner, PixelStepKind kind, int a = None, int b = None, int c = None, int d = None, int table = -1, int variant = 0)
    {
        return Step([owner], new(kind, a, b, c, d, table, variant));
    }

    public (int Value, bool New) Step(Guid[] owners, in Value step)
    {
        if (_known.TryGetValue(step, out var known)) return (known, false);
        Values.Add(step);
        Owners.Add(owners);
        return (_known[step] = Values.Count - 1, true);
    }

    public int Rows(PixelRow[] rows, Wire[]? wires = null, Link[]? links = null)
    {
        // The bits, not the text of a number: -0 and 0 are two rows.
        var key = string.Join(',', rows.SelectMany(row => Enumerable.Range(0, 4).Select(lane => BitConverter.SingleToUInt32Bits(row[lane])))) +
            "|" + string.Join(',', wires ?? []) + "|" + string.Join(',', links ?? []);
        if (_blocks.TryGetValue(key, out var known)) return known;
        Blocks.Add(new(rows, wires ?? [], links ?? []));
        return _blocks[key] = Blocks.Count - 1;
    }
}
