using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The constant rows and tables that the steps of a picture read. Rows that stand together are one block, and equal blocks exist once.
/// </summary>
internal sealed class PixelTables
{
    /// <summary>Rows that stand together. Offset is the row within them.</summary>
    internal sealed record Block(PixelRow[] Rows, Wire[] Wires, Link[] Links);
    /// <summary>A wired value block of a node, and the component each lane of a row takes from it (-1: none).</summary>
    internal readonly record struct Wire(Guid Node, int Block, int Offset, int X, int Y, int Z, int W);
    /// <summary>A lane that holds the first row of another block.</summary>
    internal readonly record struct Link(int Offset, int Lane, int Block);

    private readonly Dictionary<string, int> _known = new(StringComparer.Ordinal);
    private readonly List<Block> _blocks = [];

    public Block this[int block] => _blocks[block];

    public int Rows(PixelRow[] rows, Wire[]? wires = null, Link[]? links = null)
    {
        // The bits, not the text of a number: -0 and 0 are two rows.
        var key = string.Join(',', rows.SelectMany(row => Enumerable.Range(0, 4).Select(lane => BitConverter.SingleToUInt32Bits(row[lane])))) +
            "|" + string.Join(',', wires ?? []) + "|" + string.Join(',', links ?? []);
        if (_known.TryGetValue(key, out var known)) return known;
        _blocks.Add(new(rows, wires ?? [], links ?? []));
        return _known[key] = _blocks.Count - 1;
    }
}

/// <summary>What a step does, and what it reads: null is no input. Table is the block of its own table, or -1.</summary>
internal readonly record struct PixelCall(PixelStepKind Kind, IrInstruction? A = null, IrInstruction? B = null, IrInstruction? C = null, IrInstruction? D = null,
    int Table = -1, int Variant = 0)
{
    public IrInstruction? this[int input] => input switch { 0 => A, 1 => B, 2 => C, _ => D };
}

/// <summary>#395: what the test of the owner rule sees of a picture.</summary>
internal interface IPixelIrWatch
{
    /// <summary>A node made its steps: those that it asked for here, and those that it asks for when each of its inputs is a value about which nothing is known.</summary>
    void Lowered(IrNode node, IReadOnlyList<PixelStepKind> here, IReadOnlyList<PixelStepKind> alone);
    /// <summary>The passes are through and the steps have their registers.</summary>
    void Compiled(IReadOnlyCollection<IrNode> nodes, IrProgram before, IrProgram after, IReadOnlyList<(IrInstruction Made, PixelStep Written)> steps);
}

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2): a picture in the shared instruction IR. A step is one instruction, a constant row that a step reads another one, and so are the
/// UV of the pixel and the end that names the result. A step that two nodes ask for is made once and written down for both; the sharing pass takes the second one away.
/// </summary>
internal sealed class PixelIr
{
    private static readonly AsyncLocal<IPixelIrWatch?> Watching = new();
    /// <summary>For the tests: sees every picture that this flow of control compiles.</summary>
    public static IPixelIrWatch? Watch { get => Watching.Value; set => Watching.Value = value; }

    // Numbers that no step has.
    private static readonly IrOperation UvOperation = new(0x10000, IrFlags.ReadsOutside), Wired = new(0x10002, IrFlags.ReadsOutside), End = new(0x10003, IrFlags.HasEffect | IrFlags.NoValue);
    /// <summary>A row whose numbers are known now.</summary>
    public static readonly IrOperation Constant = new(0x10001, IrFlags.Constant);
    private static readonly IrNode Itself = new("picture", fromStep: true);

    private readonly Dictionary<PixelCall, IrInstruction> _known = [];
    private readonly Dictionary<int, IrInstruction> _rows = [];
    private readonly HashSet<(IrInstruction, IrNode)> _twins = [];

    public PixelIr(PixelTables tables)
    {
        Tables = tables;
        Uv = Program.Add(UvOperation, 0, [], Itself, words: []);
    }

    public IrProgram Program { get; } = new();
    public PixelTables Tables { get; }
    /// <summary>The UV of the pixel.</summary>
    public IrInstruction Uv { get; }
    /// <summary>How many different steps were asked for.</summary>
    public int Made { get; private set; }
    /// <summary>What the picture shows.</summary>
    public IrInstruction Result => Program.Instructions.First(item => item.Operation == End).Inputs[0].Value;

    public static IrOperation Operation(PixelStepKind kind) => new((uint)kind, kind switch
    {
        PixelStepKind.Add or PixelStepKind.Subtract or PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max or PixelStepKind.Lerp or PixelStepKind.Saturate =>
            GpuIr.Operation((GpuInstructionOpcode)kind).Flags | IrFlags.PassesOn,
        < PixelStepKind.MultiplyAdd => GpuIr.Operation((GpuInstructionOpcode)kind).Flags,
        PixelStepKind.Particle or PixelStepKind.ParticleParam or PixelStepKind.SpriteFlipbook or PixelStepKind.SpriteFlipbookUv or PixelStepKind.SpriteTime => IrFlags.ReadsParticle | IrFlags.ReadsOutside,
        PixelStepKind.PixelSize or PixelStepKind.Time or PixelStepKind.ScrollUv or PixelStepKind.TextureSample or PixelStepKind.DepthFade or PixelStepKind.CameraFade or
            PixelStepKind.ExposureCompensation or PixelStepKind.Fresnel or PixelStepKind.SurfaceNormal or PixelStepKind.BendNormal => IrFlags.ReadsOutside,
        _ => IrFlags.None
    });

    /// <summary>The value of a step, and whether nothing had asked for it before.</summary>
    public (IrInstruction Value, bool New) Step(IrNode node, in PixelCall call)
    {
        if (_known.TryGetValue(call, out var known)) return (AlsoFor(known, node), false);
        var inputs = new List<IrOperand>(4);
        var places = 0u;
        for (var input = 0; input < 4; ++input)
            if (call[input] is { } value) { inputs.Add(new(value)); places |= 1u << input; }
        ++Made;
        return (_known[call] = Program.Add(Operation(call.Kind), 0, inputs, node, words: [(uint)call.Variant, (uint)call.Table, places]), true);
    }

    /// <summary>The first row of a block as an operand.</summary>
    public IrInstruction Row(IrNode node, int block)
    {
        if (_rows.TryGetValue(block, out var known)) return AlsoFor(known, node);
        return _rows[block] = Tables[block] is { Wires.Length: 0, Links.Length: 0, Rows: [var row, ..] } ? Program.Add(Constant, 0, [], node, words: row.Bits)
            : Program.Add(Wired, 0, [], node, words: [(uint)block]);
    }

    public void Finish(IrInstruction result) => Program.Add(End, 0, [new(result)], Itself, words: []);

    private IrInstruction AlsoFor(IrInstruction known, IrNode node)
    {
        if (known.Node != node && _twins.Add((known, node))) Program.AddTwin(known, node);
        return known;
    }

    /// <summary>The block that a row stands in.</summary>
    public int BlockOf(IrInstruction row) => row.Is(IrFlags.Constant) ? Tables.Rows([row.Row!.Value]) : (int)row.Words![0];

    /// <summary>The operation of an instruction by name, for its text.</summary>
    public static string NameOf(IrInstruction item) => item.IsStep ? item.Kind.ToString() : item.Operation == UvOperation ? "Uv" : item.Operation == Constant ? "Constant" : item.Operation == Wired ? "Wired" : "Result";

    /// <summary>The steps in their order.</summary>
    public static IEnumerable<IrInstruction> Steps(IrProgram program) => program.Instructions.Where(item => item.IsStep);
}

/// <summary>The words of a picture's instruction by name.</summary>
internal static class PixelInstruction
{
    extension(IrInstruction item)
    {
        /// <summary>Not a row, the UV or the end.</summary>
        public bool IsStep => item.Operation.Number < 0x10000;
        public PixelStepKind Kind => (PixelStepKind)item.Operation.Number;
        public int Variant => (int)item.Words![0];
        public int Table => (int)item.Words![1];
        /// <summary>The numbers of a row that are known now.</summary>
        public PixelRow? Row => item.Is(IrFlags.Constant) ? PixelRow.Of(item.Words!) : null;

        /// <summary>What a step reads as its input 0 to 3, or null.</summary>
        public IrInstruction? Input(int input)
        {
            var places = item.Words![2];
            return (places >> input & 1) == 0 ? null : item.Inputs[System.Numerics.BitOperations.PopCount(places & (1u << input) - 1)].Value;
        }

        public PixelCall Call => new(item.Kind, item.Input(0), item.Input(1), item.Input(2), item.Input(3), item.Table, item.Variant);
    }
}
