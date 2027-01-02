namespace LiberaFx.Converter.Ir;

/// <summary>The one node of a graph, or of a step of the converter, that an instruction comes from.</summary>
/// <param name="Id">As its kernel or graph has it.</param>
/// <param name="Place">Its kernel or graph: an id is one there only.</param>
/// <param name="FromStep">The converter made it, no author: the shape of a spawn, the number of a birth.</param>
public sealed class IrNode(string id, string place = "", bool fromStep = false)
{
    public string Id { get; } = id;
    public string Place { get; } = place;
    public bool FromStep { get; } = fromStep;
    /// <summary>
    /// #648: the cards of the author whose contents it is a line of, for <see cref="IrPasses.FoldConstants"/>. Empty for a card without a content. One that stands for the nodes of
    /// several has each of them, and "" for a card without a content.
    /// </summary>
    public IReadOnlyList<string> Cards { get; set; } = [];
    /// <summary>What became of a node that gave no instruction, written by the step that lowered it.</summary>
    public IrNodeState? Lowered { get; set; }
    public override string ToString() => Place.Length == 0 ? Id : $"{Place}/{Id}";
}

/// <summary>What became of a node (docs/design/effect-ir.md, section 2.4). Each one is in exactly one of these.</summary>
public enum IrNodeState
{
    HasInstructions,
    /// <summary>Nobody reads its value.</summary>
    Unread,
    /// <summary>Its value is a number that is known now.</summary>
    Constant,
    /// <summary>Another node calculates exactly the same.</summary>
    Shared,
    /// <summary>It only says where an operand stands: a lane of a vector, or a value as it is (a reroute).</summary>
    Place
}

/// <summary>Where an operand stands: the value of an instruction, or one lane of it (on a target whose results have several values: the first lane that is read).</summary>
public readonly record struct IrOperand(IrInstruction Value, int Lane = IrOperand.Whole)
{
    public const int Whole = -1;
}

/// <summary>One instruction. Its value is what its readers name; the target gives it a register later.</summary>
public sealed class IrInstruction
{
    internal IrInstruction(int id, IrOperation operation, IrType type, IrOperand[] inputs, object? source, uint[]? words, IrNode node, int region, IReadOnlyList<IrUse> uses)
    {
        Id = id; Operation = operation; Type = type; Inputs = inputs; Source = source; Words = words; Node = node; Region = region; Uses = uses;
    }

    /// <summary>One number in its program, and the same in every copy of it: the account finds the instruction by it.</summary>
    public int Id { get; }
    public IrOperation Operation { get; internal set; }
    /// <summary>The type of the result; of several the first one's.</summary>
    public IrType Type { get; }
    public IReadOnlyList<IrOperand> Inputs { get; internal set; }
    /// <summary>The settings as the target's front end has them, until <see cref="Words"/> are bound.</summary>
    public object? Source { get; }
    /// <summary>Everything that decides the value beside the inputs, in exact bits. Null until the target has bound it.</summary>
    public uint[]? Words { get; internal set; }
    public IrNode Node { get; }
    /// <summary>Further nodes that calculate exactly the same. Only <see cref="IrPasses.ShareEqual"/> and <see cref="IrPasses.ShareTwins"/> write it.</summary>
    public IReadOnlyList<IrNode> SharedBy { get; internal set; } = [];
    /// <summary>Values form pure regions. Between two of them stands something that changes what a read gives (a write, a Signal).</summary>
    public int Region { get; }
    /// <summary>What it reads or writes outside the program (<see cref="IrHead"/>).</summary>
    public IReadOnlyList<IrUse> Uses { get; }
    /// <summary>The front end calculated this value once for two nodes; this is the second one's.</summary>
    internal IrInstruction? TwinOf { get; init; }

    /// <summary>Fills the words from <see cref="Source"/>.</summary>
    public void Bind(uint[] words) => Words = Words is null ? words : throw new InvalidOperationException("The words of an instruction are bound once.");
    public bool Is(IrFlags flag) => Operation.Is(flag);

    /// <summary>The nodes that calculate this value.</summary>
    internal IEnumerable<IrNode> Owners => SharedBy.Prepend(Node);
}

/// <summary>Why an instruction is gone. The pass that takes it away writes it.</summary>
/// <param name="By">The instruction that has its value: of a shared one the equal one, of a <see cref="IrFlags.PassesOn"/> the input that it passes on.</param>
public readonly record struct IrFate(IrNodeState Why, IrInstruction? By = null);

/// <summary>The instructions of one program in their order. An input stands before its reader.</summary>
public sealed class IrProgram
{
    private readonly List<IrInstruction> _instructions = [];
    private readonly Dictionary<int, IrFate> _fates = [];
    private readonly Dictionary<int, uint[]> _folded = [];
    private int _next;

    public IReadOnlyList<IrInstruction> Instructions => _instructions;
    /// <summary>What became of the instructions that are gone, by <see cref="IrInstruction.Id"/>.</summary>
    public IReadOnlyDictionary<int, IrFate> Fates => _fates;
    /// <summary>The words of the instructions that <see cref="IrPasses.FoldConstants"/> made constants, by <see cref="IrInstruction.Id"/>, also of those that are gone since.</summary>
    public IReadOnlyDictionary<int, uint[]> Folded => _folded;

    /// <summary>What the program uses as it is now.</summary>
    public IrHead Head => new(_instructions.SelectMany(item => item.Uses));

    /// <summary>What its writes and outputs depend on: without a value that nobody reads, which stays where no pass ran.</summary>
    public IrHead HeadOfResults()
    {
        var read = IrPasses.ReadBy(this, IrFlags.HasEffect);
        return new(_instructions.Where(read.Contains).SelectMany(item => item.Uses));
    }

    public IrInstruction Add(IrOperation operation, IrType type, IEnumerable<IrOperand> inputs, IrNode node, object? source = null, uint[]? words = null, int region = 0,
        IReadOnlyList<IrUse>? uses = null)
    {
        var made = new IrInstruction(_next++, operation, type, [.. inputs], source, words, node, region, uses ?? []);
        _instructions.Add(made);
        return made;
    }

    /// <summary>The same calculation for another node, where the front end asked for it once. <see cref="IrPasses.ShareTwins"/> takes it away again.</summary>
    public void AddTwin(IrInstruction first, IrNode node) => _instructions.Add(new(_next++, first.Operation, first.Type, [.. first.Inputs], first.Source, first.Words, node, first.Region, first.Uses) { TwinOf = first });

    internal void Fold(IrInstruction item, IrOperation constant, uint[] words)
    {
        (item.Operation, item.Inputs, item.Words) = (constant, [], words);
        _folded.Add(item.Id, words);
    }

    /// <summary>Takes instructions away; each needs its reason.</summary>
    internal void Remove(Func<IrInstruction, IrFate?> fate) => _instructions.RemoveAll(item =>
    {
        if (fate(item) is not { } why) return false;
        _fates.Add(item.Id, why);
        return true;
    });

    /// <summary>A copy that the passes can change without this one. The nodes stay the same objects.</summary>
    public IrProgram Copy()
    {
        var copy = new IrProgram { _next = _next };
        var known = new Dictionary<int, IrInstruction>();
        foreach (var item in _instructions)
            copy._instructions.Add(known[item.Id] = new(item.Id, item.Operation, item.Type, [.. item.Inputs.Select(input => input with { Value = known[input.Value.Id] })],
                item.Source, item.Words, item.Node, item.Region, item.Uses) { SharedBy = item.SharedBy, TwinOf = item.TwinOf is { } twin ? known.GetValueOrDefault(twin.Id) : null });
        // One that is gone can stand for another only by way of its own fate, so the object need not be in the copy.
        foreach (var (id, fate) in _fates) copy._fates.Add(id, fate.By is { } by && known.TryGetValue(by.Id, out var own) ? fate with { By = own } : fate);
        foreach (var (id, words) in _folded) copy._folded.Add(id, words);
        return copy;
    }
}
