namespace LiberaFx.Converter.Ir;

/// <summary>
/// The passes that every target shares (#395). Each works on the data flow and the flags of the operations. None makes one calculation out of the different ones of two
/// nodes, none changes the order, and <see cref="IrAccount"/> proves it. An equal value of two nodes is calculated once. Which passes a target runs, and why not the others:
/// docs/design/effect-ir.md, section 2.3.
/// </summary>
public static class IrPasses
{
    /// <summary>Takes away the second one where the front end calculated a value once for two nodes. It runs first, so a value is unread only when neither node's is read.</summary>
    public static void ShareTwins(IrProgram program)
    {
        if (program.Instructions.All(item => item.TwinOf is null)) return;
        Share(program, item => item.TwinOf);
    }

    /// <summary>Removes what no effect needs. A calculation cannot stop an effect (#581), so none stays for an error that it could have.</summary>
    public static void RemoveUnread(IrProgram program)
    {
        var read = ReadBy(program, IrFlags.HasEffect);
        program.Remove(item => read.Contains(item) ? null : new(IrNodeState.Unread));
    }

    /// <summary>The instructions with one of these flags, and all that they read.</summary>
    internal static HashSet<IrInstruction> ReadBy(IrProgram program, IrFlags roots)
    {
        var read = new HashSet<IrInstruction>();
        for (var index = program.Instructions.Count - 1; index >= 0; index--)
        {
            var item = program.Instructions[index];
            if (item.Is(roots) && !MayGoUnread(item)) read.Add(item);
            if (read.Contains(item))
                foreach (var input in item.Inputs) read.Add(input.Value);
        }
        return read;
    }

    /// <summary>
    /// Replaces an instruction whose inputs are all constants by its value. <paramref name="calculate"/> gives the words of the target's constant, or
    /// null where the target cannot tell the exact bits: then the instruction stays.
    /// </summary>
    /// <param name="withinCard">Only the lines of a card's own content, from numbers of that card (<see cref="IsOfOneCard"/>): every other instruction stays as its node has it.</param>
    public static void FoldConstants(IrProgram program, IrOperation constant, Func<IrInstruction, uint[]?> calculate, bool withinCard = false)
    {
        foreach (var item in program.Instructions)
        {
            if (item.Is(IrFlags.Constant | IrFlags.Lane) || !MayBeANumber(item) || !withinCard && item.Is(IrFlags.Ahead) ||
                item.Inputs.Count == 0 || !item.Inputs.All(input => input.Value.Is(IrFlags.Constant)) || withinCard && !IsOfOneCard(item.Owners, item.Inputs.Select(input => input.Value.Owners)) || calculate(item) is not { } words) continue;
            program.Fold(item, constant, words);
        }
    }

    /// <summary>A line of a content whose inputs alone decide its value: as a calculation, it goes when nobody reads it. The same as a card of the author stays.</summary>
    internal static bool MayGoUnread(IrInstruction item) => item.Is(IrFlags.Ahead) && item.Node.Cards.Count > 0;

    /// <summary>Whether its inputs alone decide its value, and it does nothing else.</summary>
    internal static bool MayBeANumber(IrInstruction item) => !item.Is(IrFlags.ReadsOutside | IrFlags.ReadsParticle) && (!item.Is(IrFlags.HasEffect) || item.Is(IrFlags.Ahead));

    /// <summary>
    /// Whether an instruction and all that it reads belong to one card with a content. Where equal values of several cards are calculated once, it has to be so for each of them:
    /// then each card alone would have the same number.
    /// </summary>
    internal static bool IsOfOneCard(IEnumerable<IrNode> owners, IEnumerable<IEnumerable<IrNode>> inputs)
    {
        var read = inputs.Select(nodes => nodes.SelectMany(node => node.Cards).ToHashSet(StringComparer.Ordinal)).ToArray();
        return owners.All(owner => owner.Cards.Count > 0 && owner.Cards.All(card => card.Length > 0 && read.All(cards => cards.Contains(card))));
    }

    /// <summary>
    /// Takes away an instruction whose value is one of its inputs as it is (x + 0): its readers read that input. <paramref name="same"/> names the input, or null; it is asked
    /// in the order of the program, for operations with <see cref="IrFlags.PassesOn"/> only. True if one went: then <see cref="FoldConstants"/> may find more.
    /// </summary>
    public static bool PassOn(IrProgram program, Func<IrInstruction, IrInstruction?> same)
    {
        var by = new Dictionary<IrInstruction, IrInstruction>();
        foreach (var item in program.Instructions)
        {
            ReadInstead(item, by);
            if (item.Is(IrFlags.PassesOn) && same(item) is { } stays) by.Add(item, stays);
        }
        if (by.Count > 0) program.Remove(item => by.TryGetValue(item, out var stays) ? new(IrNodeState.Place, stays) : null);
        return by.Count > 0;
    }

    /// <summary>
    /// Calculates an equal value once: the later one goes, and its readers read the first. Equal means the operation, the type, the words bit by bit (-0 and 0
    /// differ) and the inputs. Reads count as equal in one region only, and an effect only when it is <see cref="IrFlags.Idempotent"/>. One that others
    /// follow (<see cref="IrFlags.Follows"/>) goes only when each of those goes with it: what the first one left is no longer there.
    /// </summary>
    public static void ShareEqual(IrProgram program)
    {
        var first = new Dictionary<IrInstruction, IrInstruction>(new SameValue());
        var followers = program.Instructions.Where(item => item.Is(IrFlags.Follows)).ToLookup(item => item.Inputs[0].Value);
        Share(program, item => item.Is(IrFlags.HasEffect) && !item.Is(IrFlags.Idempotent) || first.TryAdd(item, item) ||
            !followers[item].All(own => followers[first[item]].Any(other => SameValue.SameWork(own, other))) ? null : first[item]);
    }

    /// <summary>
    /// A lane of a vector needs no instruction: the operand that reads it names the lane. The vector then lives until its last lane is read, so a target
    /// with few registers may want the program without this pass (<see cref="IrProgram.Copy"/>).
    /// </summary>
    public static void ReadLanes(IrProgram program)
    {
        if (!program.Instructions.Any(item => item.Is(IrFlags.Lane))) return;
        foreach (var item in program.Instructions)
            if (item.Inputs.Any(input => input.Value.Is(IrFlags.Lane)))
                item.Inputs = [.. item.Inputs.Select(input => input.Value.Is(IrFlags.Lane) ? LaneOf(input.Value, input.Lane) : input)];
        program.Remove(item => item.Is(IrFlags.Lane) ? new(IrNodeState.Place) : null);
    }

    /// <summary>The place that a lane instruction names. <paramref name="from"/>: the lane of it that is read, where a lane can be a vector of its own (a row of a matrix).</summary>
    public static IrOperand LaneOf(IrInstruction lane, int from = IrOperand.Whole) =>
        new(lane.Inputs[0].Value, Math.Max(lane.Inputs[0].Lane, 0) + (int)lane.Words![0] + Math.Max(from, 0));

    private static void Share(IrProgram program, Func<IrInstruction, IrInstruction?> equal)
    {
        var by = new Dictionary<IrInstruction, IrInstruction>();
        foreach (var item in program.Instructions)
        {
            ReadInstead(item, by);
            if (equal(item) is not { } same) continue;
            by.Add(item, same);
            same.SharedBy = [.. same.SharedBy.Append(item.Node).Concat(item.SharedBy).Where(node => node != same.Node).Distinct()];
        }
        if (by.Count > 0) program.Remove(item => by.TryGetValue(item, out var stays) ? new(IrNodeState.Shared, stays) : null);
    }

    private static void ReadInstead(IrInstruction item, Dictionary<IrInstruction, IrInstruction> by)
    {
        if (by.Count > 0 && item.Inputs.Any(input => by.ContainsKey(input.Value)))
            item.Inputs = [.. item.Inputs.Select(input => by.TryGetValue(input.Value, out var stays) ? input with { Value = stays } : input)];
    }

    /// <summary>Whether two instructions give the same value by what stands in them. Their inputs must be the same instructions already.</summary>
    internal sealed class SameValue : IEqualityComparer<IrInstruction>
    {
        public bool Equals(IrInstruction? a, IrInstruction? b) => ReferenceEquals(a, b) || a is not null && b is not null && SameWork(a, b) && a.Inputs.SequenceEqual(b.Inputs);

        /// <summary>The same but for the inputs.</summary>
        public static bool SameWork(IrInstruction a, IrInstruction b) => a.Operation == b.Operation && a.Type == b.Type &&
            (a.Words is null || b.Words is null ? a.Source is not null && ReferenceEquals(a.Source, b.Source) : a.Words.AsSpan().SequenceEqual(b.Words)) &&
            (a.Region == b.Region || !a.Is(IrFlags.ReadsOutside | IrFlags.ReadsParticle | IrFlags.HasEffect));

        public int GetHashCode(IrInstruction item)
        {
            var hash = new HashCode();
            hash.Add(item.Operation);
            hash.Add(item.Type);
            foreach (var input in item.Inputs) { hash.Add(input.Value.Id); hash.Add(input.Lane); }
            foreach (var word in item.Words ?? []) hash.Add(word);
            return hash.ToHashCode();
        }
    }
}
