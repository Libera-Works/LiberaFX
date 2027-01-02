namespace LiberaFx.Converter.Ir;

/// <summary>
/// The account of every node (docs/design/effect-ir.md, section 2.4): an instruction belongs to one node, and several nodes never become one instruction.
/// It compares a program as it was lowered with what the passes made of it. The tests keep it for every sample; no conversion does.
/// </summary>
public static class IrAccount
{
    /// <summary>What is wrong between a program before and after its passes; empty when every instruction still does what its own node said, and none is forgotten.</summary>
    /// <param name="foldsAcrossCards">A picture: there a number may come from any node. Everywhere else a calculated number comes from one card (<see cref="IrPasses.IsOfOneCard"/>).</param>
    public static IReadOnlyList<string> Compare(IrProgram before, IrProgram after, bool foldsAcrossCards = false)
    {
        var faults = new List<string>();
        var old = before.Instructions.ToDictionary(item => item.Id);
        var places = before.Instructions.Select((item, index) => (item.Id, index)).ToDictionary(item => item.Id, item => item.index);
        var now = new Dictionary<int, IrInstruction>();
        var shared = new Dictionary<int, HashSet<IrNode>>();
        void Fault(IrInstruction item, string text) => faults.Add($"{item.Node}: instruction {item.Id} ({item.Operation.Op}) {text}");

        var last = -1;
        foreach (var item in after.Instructions)
        {
            if (!now.TryAdd(item.Id, item)) Fault(item, "stands in the program twice");
            if (!old.TryGetValue(item.Id, out var was)) { Fault(item, "was made by a pass"); continue; }
            if (places[item.Id] < last) Fault(item, "has moved");
            last = places[item.Id];
            if (item.Node != was.Node) Fault(item, $"names another node than {was.Node}");
            if (after.Fates.ContainsKey(item.Id)) Fault(item, "is there, though a pass says that it is gone");
        }

        // Where the value of an instruction stands after the passes. Null when nothing has it any more.
        IrOperand? Now(IrOperand operand)
        {
            for (var steps = 0; steps <= old.Count; steps++)
            {
                if (now.TryGetValue(operand.Value.Id, out var stays)) return operand with { Value = stays };
                if (!after.Fates.TryGetValue(operand.Value.Id, out var fate) || !old.TryGetValue(operand.Value.Id, out var gone)) return null;
                if (fate is { Why: IrNodeState.Shared or IrNodeState.Place, By: { } by } && old.TryGetValue(by.Id, out var other)) operand = operand with { Value = other };
                else if (fate.Why == IrNodeState.Place && gone.Is(IrFlags.Lane)) operand = IrPasses.LaneOf(gone, operand.Lane);
                else return null;
            }
            return null;
        }

        foreach (var item in after.Instructions)
        {
            if (!old.TryGetValue(item.Id, out var was)) continue;
            if (item.Is(IrFlags.Constant) && !was.Is(IrFlags.Constant))
            {
                if (item.Type != was.Type || was.Inputs.Count == 0 || !IrPasses.MayBeANumber(was) || !was.Inputs.All(input => IsConstant(input.Value, old, now, after.Fates))) Fault(item, "became a constant, but it does more than calculate, or not all that it reads is one");
                continue;
            }
            if (!IrPasses.SameValue.SameWork(was, item)) { Fault(item, $"does something else than its node said ({was.Operation.Op})"); continue; }
            if (item.Inputs.Count != was.Inputs.Count) { Fault(item, "reads more or fewer values than its node said"); continue; }
            for (var index = 0; index < was.Inputs.Count; index++)
                if (Now(was.Inputs[index]) is not { } stands || stands != item.Inputs[index])
                    Fault(item, $"does not read {was.Inputs[index].Value.Node} at input {index}, as its node said");
        }

        uint[]? Known(IrInstruction was) => was.Is(IrFlags.Constant) ? was.Words
            : after.Folded.TryGetValue(was.Id, out var words) && was.Inputs.Count > 0 && was.Inputs.All(input => IsConstant(input.Value, old, now, after.Fates)) ? words : null;

        foreach (var was in before.Instructions.Where(item => !now.ContainsKey(item.Id)))
        {
            if (!after.Fates.TryGetValue(was.Id, out var fate)) { Fault(was, "is gone, and no pass says why"); continue; }
            switch (fate.Why)
            {
                // That nobody reads it is proved above: every instruction that is left reads what its node said.
                case IrNodeState.Unread when !was.Is(IrFlags.HasEffect) || IrPasses.MayGoUnread(was): break;
                case IrNodeState.Place when was.Is(IrFlags.Lane): break;
                // That the value is this input's is the target's knowledge; here only that it is no other one.
                case IrNodeState.Place when was.Is(IrFlags.PassesOn) && fate.By is { } input && was.Inputs.Any(of => of.Lane == IrOperand.Whole && First(of.Value, after.Fates, old) == First(input, after.Fates, old)): break;
                case IrNodeState.Shared when fate.By is { } by && old.TryGetValue(by.Id, out var other) && places[other.Id] < places[was.Id]:
                    if (Known(was) is { } words && Known(other) is { } others ? was.Type != other.Type || !words.AsSpan().SequenceEqual(others)
                        : was.Is(IrFlags.HasEffect) && !was.Is(IrFlags.Idempotent) || !IrPasses.SameValue.SameWork(was, other) || !SameInputs(was, other, after.Fates, old))
                        Fault(was, $"does not calculate the same as {other.Node}, which stands for it");
                    else
                    {
                        while (after.Fates.TryGetValue(other.Id, out var next) && next is { Why: IrNodeState.Shared, By: { } further } && old.TryGetValue(further.Id, out var end)) other = end;
                        if (!shared.TryGetValue(other.Id, out var nodes)) shared.Add(other.Id, nodes = []);
                        nodes.Add(was.Node);
                    }
                    break;
                default: Fault(was, $"is gone as \"{fate.Why}\", which it is not"); break;
            }
        }
        foreach (var item in after.Instructions.Where(item => old.ContainsKey(item.Id)))
            if (!item.SharedBy.ToHashSet().SetEquals(shared.GetValueOrDefault(item.Id, []).Where(node => node != item.Node)))
                Fault(item, "names further nodes that are not those that calculate the same");
        if (foldsAcrossCards) return faults;

        // The instruction that stands for a value, through equal ones and lanes.
        IrInstruction Stands(IrInstruction value)
        {
            for (var steps = 0; steps <= old.Count; steps++)
            {
                if (!after.Fates.TryGetValue(value.Id, out var fate) || !old.TryGetValue(value.Id, out var gone)) break;
                if (fate is { Why: IrNodeState.Shared or IrNodeState.Place, By: { } by }) value = by;
                else if (fate.Why == IrNodeState.Place && gone.Is(IrFlags.Lane)) value = gone.Inputs[0].Value;
                else break;
            }
            return value;
        }
        IEnumerable<IrNode> Owners(IrInstruction value)
        {
            var stands = Stands(value);
            return shared.GetValueOrDefault(stands.Id, []).Prepend(stands.Node);
        }
        foreach (var was in before.Instructions.Where(item => after.Folded.ContainsKey(item.Id)))
            if (!IrPasses.IsOfOneCard(Owners(was), was.Inputs.Select(input => Owners(input.Value))))
                Fault(was, "became a number, but not from numbers of its own card alone");
        return faults;
    }

    /// <summary>The state of each node, from its instructions in all <paramref name="programs"/>. A node without any, about which nobody said what became of it, is not in it.</summary>
    public static IReadOnlyDictionary<IrNode, IrNodeState> States(IEnumerable<IrNode> nodes, IEnumerable<(IrProgram Before, IrProgram After)> programs)
    {
        var found = new Dictionary<IrNode, HashSet<IrNodeState>>();
        foreach (var (before, after) in programs)
        {
            var now = after.Instructions.ToDictionary(item => item.Id);
            foreach (var was in before.Instructions)
            {
                if (!found.TryGetValue(was.Node, out var states)) found.Add(was.Node, states = []);
                var (end, fate) = (was, default(IrFate?));
                while (after.Fates.TryGetValue(end.Id, out var next))
                {
                    fate = next;
                    if (next is not { Why: IrNodeState.Shared, By: { } by }) break;
                    end = by;
                }
                if (!now.TryGetValue(end.Id, out var item)) { if (fate is { } gone) states.Add(gone.Why); }
                else states.Add(end.Node != was.Node ? IrNodeState.Shared : item.Is(IrFlags.Constant) ? IrNodeState.Constant : IrNodeState.HasInstructions);
            }
        }
        var result = new Dictionary<IrNode, IrNodeState>();
        // The strongest one: a node with an instruction is no constant, however many of its numbers are.
        foreach (var node in nodes.Concat(found.Keys).Distinct())
            if (found.TryGetValue(node, out var states) && states.Count > 0)
                result.Add(node, new[] { IrNodeState.HasInstructions, IrNodeState.Shared, IrNodeState.Constant, IrNodeState.Place, IrNodeState.Unread }.First(states.Contains));
            else if (node.Lowered is { } said) result.Add(node, said);
        return result;
    }

    private static bool IsConstant(IrInstruction value, Dictionary<int, IrInstruction> old, Dictionary<int, IrInstruction> now, IReadOnlyDictionary<int, IrFate> fates) =>
        fates.TryGetValue(value.Id, out var fate) && fate is { Why: IrNodeState.Place, By: { } by } ? IsConstant(by, old, now, fates) :
        value.Is(IrFlags.Constant) || now.TryGetValue(value.Id, out var stays) && stays.Is(IrFlags.Constant) ||
        old.TryGetValue(value.Id, out var was) && was.Inputs.Count > 0 && IrPasses.MayBeANumber(was) &&
        was.Inputs.All(input => IsConstant(input.Value, old, now, fates));

    // Two inputs are the same when they are the same value, or when one was shared with the other or passed it on.
    private static bool SameInputs(IrInstruction a, IrInstruction b, IReadOnlyDictionary<int, IrFate> fates, Dictionary<int, IrInstruction> old) =>
        a.Inputs.Count == b.Inputs.Count && a.Inputs.Zip(b.Inputs).All(pair => pair.First.Lane == pair.Second.Lane && First(pair.First.Value, fates, old) == First(pair.Second.Value, fates, old));

    private static int First(IrInstruction value, IReadOnlyDictionary<int, IrFate> fates, Dictionary<int, IrInstruction> old)
    {
        var id = value.Id;
        while (fates.TryGetValue(id, out var fate) && fate is { Why: IrNodeState.Shared or IrNodeState.Place, By: { } by } && old.ContainsKey(by.Id)) id = by.Id;
        return id;
    }
}
