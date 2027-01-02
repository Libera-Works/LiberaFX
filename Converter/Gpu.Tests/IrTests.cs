using LiberaFx.Converter.Ir;

/// <summary>#395: the passes of the shared instruction IR, and its account: an instruction belongs to one node, and several nodes never become one instruction.</summary>
internal static class IrTests
{
    private const IrType Number = IrType.Float, Vector = IrType.Float4;
    private static readonly IrOperation Constant = new(IrOp.None, 0, IrFlags.Constant), Lane = new(IrOp.None, 1, IrFlags.Lane), Read = new(IrOp.None, 2, IrFlags.ReadsParticle),
        Multiply = new(IrOp.None, 3, IrFlags.LaneByLane), Add = new(IrOp.None, 4, IrFlags.LaneByLane), MultiplyAdd = new(IrOp.None, 5, IrFlags.LaneByLane), Divide = new(IrOp.None, 6, IrFlags.LaneByLane),
        Signal = new(IrOp.None, 7, IrFlags.HasEffect), Store = new(IrOp.None, 8, IrFlags.HasEffect | IrFlags.NoValue), Event = new(IrOp.None, 9, IrFlags.HasEffect | IrFlags.Idempotent),
        Offset = new(IrOp.None, 10, IrFlags.LaneByLane | IrFlags.PassesOn), Search = new(IrOp.None, 11, IrFlags.ReadsOutside), Follower = new(IrOp.None, 12, IrFlags.ReadsOutside | IrFlags.Follows),
        Call = new(IrOp.None, 13, IrFlags.HasEffect | IrFlags.Ahead);

    private sealed class Maker
    {
        public IrProgram Program { get; } = new();
        public Dictionary<string, IrInstruction> By { get; } = [];
        public List<IrNode> Nodes { get; } = [];
        public Maker Make(string node, IrOperation operation, string inputs = "", uint word = 0, IrType type = Number, int region = 0)
        {
            Nodes.Add(new(node));
            By.Add(node, Program.Add(operation, type, inputs.Split(' ', StringSplitOptions.RemoveEmptyEntries).Select(input => new IrOperand(By[input])), Nodes[^1], words: [word], region: region));
            return this;
        }
    }

    public static void Run()
    {
        Passes();
        NumbersOfOneCard();
        States();
        Refusals();
    }

    private static string Text(IrProgram program) => string.Join(" ", program.Instructions.Select(item => item.Node.Id));

    private static IrProgram After(Maker maker, params Action<IrProgram>[] passes)
    {
        var after = maker.Program.Copy();
        foreach (var pass in passes) pass(after);
        var faults = IrAccount.Compare(maker.Program, after, foldsAcrossCards: true);
        Check(faults.Count == 0, "A right pass is accepted: " + string.Join("; ", faults));
        return after;
    }

    private static void Passes()
    {
        var unread = new Maker().Make("x", Read).Make("lost", Multiply, "x x").Make("low", Constant).Make("divided", Divide, "x low").Make("signal", Signal, "x").Make("w", Store, "x");
        Check(Text(After(unread, IrPasses.RemoveUnread)) == "x signal w", "Only what no effect needs goes, a division too");

        var equal = new Maker().Make("x", Read).Make("again", Read).Make("zero", Constant).Make("minus_zero", Constant, word: 0x8000_0000).Make("a", Add, "x zero").Make("b", Add, "again zero")
            .Make("c", Add, "x minus_zero").Make("signal", Signal, "a").Make("signal 2", Signal, "a").Make("event", Event, "a").Make("event 2", Event, "b").Make("late", Read, region: 1)
            .Make("late number", Constant, region: 1).Make("w", Store, "b").Make("w 2", Store, "b").Make("w 3", Store, "late").Make("w 4", Store, "late");
        var shared = After(equal, IrPasses.ShareEqual);
        Check(Text(shared) == "x zero minus_zero a c signal signal 2 event late w w 2 w 3 w 4", "Equal by bits, reads in one region, no effect but an idempotent one: " + Text(shared));
        Check(shared.Instructions[3].SharedBy.Single().Id == "b" && shared.Instructions[9].Inputs[0].Value == shared.Instructions[3], "The one that stays names the other node and gets its readers");

        // #523: what follows a search takes what that one left, so an equal search goes only when all that follow it are at the first one.
        Maker Searches(uint last) => new Maker().Make("place", Constant).Make("s", Search, "place").Make("s1", Follower, "s", 1).Make("other", Search, "place", 7).Make("t", Search, "place").Make("t1", Follower, "t", last)
            .Make("w", Store, "s").Make("w1", Store, "s1").Make("w2", Store, "other").Make("w3", Store, "t").Make("w4", Store, "t1");
        Check(Text(After(Searches(1), IrPasses.ShareEqual)) == "place s s1 other w w1 w2 w3 w4", "An equal search goes with all its outputs: " + Text(After(Searches(1), IrPasses.ShareEqual)));
        Check(Text(After(Searches(2), IrPasses.ShareEqual)) == "place s s1 other t t1 w w1 w2 w3 w4", "An equal search with an output that the first one has not stays");

        var lanes = new Maker().Make("v", Read, type: Vector).Make("y", Lane, "v", 1).Make("n", Constant, type: Vector).Make("nx", Lane, "n").Make("sum", Add, "y nx").Make("w", Store, "sum");
        var direct = After(lanes, IrPasses.ReadLanes);
        Check(Text(direct) == "v n sum w" && direct.Instructions[2].Inputs is [{ Lane: 1 }, { Lane: 0 }] && lanes.Program.Instructions.Count == 6, "A lane is a place, and the copy left the first program alone");
        var rows = new Maker().Make("m", Read, type: Vector).Make("row", Lane, "m", 4, Vector).Make("lane", Lane, "row", 2).Make("w", Store, "lane");
        Check(Text(After(rows, IrPasses.ReadLanes)) == "m w" && After(rows, IrPasses.ReadLanes).Instructions[1].Inputs is [{ Lane: 6 }], "A lane of a row is a place in the matrix");
        var registers = IrRegisters.Assign(direct, type => type == Vector ? 4 : 1, words => words);
        Check(registers.Words == 4 && registers[direct.Instructions[0]] == 0 && registers[direct.Instructions[2]] == 0, "The sum takes the place of the vector that it reads last");

        var known = new Maker().Make("two", Constant, word: 2).Make("three", Constant, word: 3).Make("six", Multiply, "two three").Make("x", Read).Make("open", Multiply, "six x").Make("w", Store, "open");
        var folded = After(known, program => IrPasses.FoldConstants(program, Constant, item => item.Operation == Multiply ? [item.Inputs[0].Value.Words![0] * item.Inputs[1].Value.Words![0]] : null), IrPasses.RemoveUnread);
        Check(Text(folded) == "six x open w" && folded.Instructions[0].Is(IrFlags.Constant) && folded.Instructions[0].Words is [6], "All inputs known: the value is");
        Check(Text(After(known, program => IrPasses.FoldConstants(program, Constant, _ => null))) == Text(known.Program), "A value that the target cannot tell exactly stays an instruction");

        // x + 0 is x and 2 * 3 is 6, so a and b are equal in the end.
        var same = new Maker().Make("zero", Constant).Make("two", Constant, word: 2).Make("three", Constant, word: 3).Make("six", Constant, word: 6).Make("x", Read).Make("product", Multiply, "two three")
            .Make("offset", Offset, "x zero").Make("a", Multiply, "x six").Make("b", Multiply, "offset product").Make("w", Store, "a").Make("w2", Store, "b");
        var one = After(same, program => IrPasses.FoldConstants(program, Constant, item => item.Operation == Multiply ? [item.Inputs[0].Value.Words![0] * item.Inputs[1].Value.Words![0]] : null),
            program => Check(IrPasses.PassOn(program, item => item.Inputs[1].Value.Words is [0] ? item.Inputs[0].Value : null), "An instruction went"), IrPasses.ShareEqual, IrPasses.RemoveUnread);
        Check(Text(one) == "six x a w w2" && one.Instructions[0].SharedBy.Single().Id == "product" && IrAccount.States(same.Nodes, [(same.Program, one)]).Single(item => item.Key.Id == "offset").Value == IrNodeState.Place,
            "What passes a value on is a place, and a calculated constant equals a written one: " + Text(one));
    }

    // #648: two cards with a content, a card without one, and what may become a number.
    private static void NumbersOfOneCard()
    {
        static uint[]? Calculate(IrInstruction item) => item.Operation == Multiply || item.Operation == Call || item.Operation == Signal ? [item.Inputs[0].Value.Words![0] * item.Inputs[1].Value.Words![0]] : null;
        static void Fold(IrProgram program) => IrPasses.FoldConstants(program, Constant, Calculate, withinCard: true);
        static Maker Cards(Maker maker, params (string Card, string Lines)[] cards)
        {
            foreach (var (card, lines) in cards)
                foreach (var node in maker.Nodes.Where(node => lines.Split(' ').Contains(node.Id))) node.Cards = [card];
            return maker;
        }
        void Is(string expected, string what, Maker maker, params Action<IrProgram>[] passes)
        {
            var after = maker.Program.Copy();
            foreach (var pass in passes) pass(after);
            var faults = IrAccount.Compare(maker.Program, after);
            Check(faults.Count == 0 && Text(after) == expected, $"{what}: [{Text(after)}], not [{expected}]. {string.Join("; ", faults)}");
        }

        Maker Chain() => new Maker().Make("two", Constant, word: 2).Make("three", Constant, word: 3).Make("six", Multiply, "two three").Make("five", Constant, word: 5).Make("thirty", Multiply, "six five").Make("w", Store, "thirty");
        Is("thirty w", "The same calculation in the content of one card is one number", Cards(Chain(), ("a", "two three six five thirty")), Fold, IrPasses.RemoveUnread);
        Is("six five thirty w", "A card reads the number of another card, and keeps its own instruction", Cards(Chain(), ("a", "two three six"), ("b", "five thirty")), Fold, IrPasses.RemoveUnread);
        Is("two three six five thirty w", "Two cards without a content, with fixed numbers", Chain(), Fold, IrPasses.RemoveUnread);
        Is("two three six five thirty w", "One of its numbers comes from a card without a content", Cards(Chain(), ("a", "three six five thirty")), Fold, IrPasses.RemoveUnread);

        // A call that may be calculated ahead is an effect in every other way: an equal one stays too. Unread it goes as a line of a content only.
        Maker Calls(IrOperation call) => new Maker().Make("two", Constant, word: 2).Make("three", Constant, word: 3).Make("one", call, "two three").Make("other", call, "two three").Make("w", Store, "one");
        Is("one w", "Calls of one card that may be calculated ahead", Cards(Calls(Call), ("a", "two three one other")), IrPasses.ShareEqual, Fold, IrPasses.RemoveUnread);
        Is("two three one other w", "The same calls without a content", Calls(Call), IrPasses.ShareEqual, Fold, IrPasses.RemoveUnread);
        Is("two three one other w", "Calls that may not", Cards(Calls(Signal), ("a", "two three one other")), IrPasses.ShareEqual, Fold, IrPasses.RemoveUnread);
        Is("two three one other w", "The fold of a whole program does not ask", Cards(Calls(Call), ("a", "two three one other")), program => IrPasses.FoldConstants(program, Constant, Calculate));
        foreach (var (call, card, expected) in new[] { (Call, "a", "x w"), (Call, "", "x first last w"), (Signal, "a", "x first last w") })
            Is(expected, $"A chain of calls that nobody reads, card '{card}'", Cards(new Maker().Make("x", Read).Make("first", call, "x").Make("last", call, "first").Make("w", Store, "x"), card.Length == 0 ? [] : [(card, "first last")]), IrPasses.RemoveUnread);
        var effect = Cards(Calls(Signal), ("a", "two three one other")).Program;
        var number = effect.Copy();
        number.Fold(number.Instructions[2], Constant, [6]);
        Check(IrAccount.Compare(effect, number).Any(fault => fault.Contains("does more than calculate", StringComparison.Ordinal)), "An effect is never a number");

        // A number that is calculated here makes no two instructions equal that were not: the equal ones are found first.
        Maker Late() => Cards(new Maker().Make("x", Read).Make("two", Constant, word: 2).Make("three", Constant, word: 3).Make("product", Multiply, "two three").Make("six", Constant, word: 6)
            .Make("a", Multiply, "x product").Make("b", Multiply, "x six").Make("w", Store, "a").Make("w2", Store, "b"), ("a", "two three product"));
        Is("x product six a b w w2", "No pair more is shared", Late(), IrPasses.ShareEqual, Fold, IrPasses.RemoveUnread);

        // The same numbers in two cards are there once. Each card alone would have the same product.
        foreach (var (first, second, text) in new[] { ("a", "b", "six w"), ("a", "", "two three six w") })
        {
            var maker = Cards(new Maker().Make("two", Constant, word: 2).Make("three", Constant, word: 3).Make("six", Multiply, "two three").Make("w", Store, "six"), (first, "two three six"));
            foreach (var name in new[] { "two", "three", "six" }) maker.Program.AddTwin(maker.By[name], new("further " + name) { Cards = second.Length == 0 ? [] : [second] });
            Is(text, second.Length == 0 ? "A card without a content calculates the same, so the instruction stays" : "Two cards calculate the same from numbers that both have", maker, IrPasses.ShareTwins, IrPasses.ShareEqual, Fold, IrPasses.RemoveUnread);
        }

        // The account finds a pass that takes a number of another card.
        foreach (var maker in new[] { Chain(), Cards(Chain(), ("a", "two three six"), ("b", "five thirty")) })
        {
            var after = maker.Program.Copy();
            IrPasses.FoldConstants(after, Constant, Calculate);
            Check(IrAccount.Compare(maker.Program, after).Any(fault => fault.StartsWith("thirty:", StringComparison.Ordinal) && fault.Contains("its own card", StringComparison.Ordinal)), "Must be refused: a number of another card");
            IrPasses.RemoveUnread(after);
            Check(IrAccount.Compare(maker.Program, after).Count > 0 && IrAccount.Compare(maker.Program, after, foldsAcrossCards: true).Count == 0, "Also when what it read is gone, and only a picture may do it");
        }
    }

    private static void States()
    {
        var maker = new Maker().Make("v", Read, type: Vector).Make("y", Lane, "v", 1).Make("two", Constant, word: 2).Make("a", Multiply, "y two").Make("b", Multiply, "y two").Make("lost", Add, "a b")
            .Make("sum", Add, "a b").Make("w", Store, "sum");
        maker.Program.AddTwin(maker.By["sum"], new("twin"));
        maker.Program.AddTwin(maker.By["lost"], new("lost twin"));
        var after = After(maker, IrPasses.ShareTwins, IrPasses.RemoveUnread, IrPasses.ShareEqual, IrPasses.ReadLanes);
        IrNode[] further = [new("reroute") { Lowered = IrNodeState.Place }, new("forgotten")];
        var states = IrAccount.States(maker.Nodes.Concat(further), [(maker.Program, after)]).ToDictionary(item => item.Key.Id, item => item.Value);
        Check(states.Count == 11 && !states.ContainsKey("forgotten") && states["v"] == IrNodeState.HasInstructions && states["y"] == IrNodeState.Place && states["two"] == IrNodeState.Constant &&
            states["b"] == IrNodeState.Shared && states["twin"] == IrNodeState.Shared && states["lost"] == IrNodeState.Unread && states["lost twin"] == IrNodeState.Unread &&
            states["reroute"] == IrNodeState.Place && states["w"] == IrNodeState.HasInstructions, "Each node has one state, and a forgotten one has none: " + string.Join(", ", states));
    }

    // x * y + z of two nodes. Whatever a pass that joins them writes down, the account finds it.
    private static void Refusals()
    {
        Maker Sum() => new Maker().Make("x", Read).Make("y", Read, word: 1).Make("z", Read, word: 2).Make("product", Multiply, "x y").Make("sum", Add, "product z").Make("w", Store, "sum");
        void Refused(string what, Action<Dictionary<string, IrInstruction>, IrProgram> pass, Maker? maker = null)
        {
            maker ??= Sum();
            var after = maker.Program.Copy();
            pass(after.Instructions.ToDictionary(item => item.Node.Id), after);
            Check(IrAccount.Compare(maker.Program, after).Count > 0, "Must be refused: " + what);
        }
        static void Gone(IrProgram program, IrInstruction item, IrNodeState why, IrInstruction? by = null) => program.Remove(other => other == item ? new(why, by) : null);
        IrOperand[] All(Dictionary<string, IrInstruction> by) => [new(by["x"]), new(by["y"]), new(by["z"])];

        foreach (var why in Enum.GetValues<IrNodeState>())
            Refused($"one instruction for two nodes, the first {why}", (by, program) =>
            {
                by["sum"].Operation = MultiplyAdd;
                by["sum"].Inputs = All(by);
                Gone(program, by["product"], why, why == IrNodeState.Shared ? by["x"] : null);
            });
        Refused("the same under the old operation", (by, program) => { by["sum"].Inputs = All(by); Gone(program, by["product"], IrNodeState.Unread); });
        Refused("an instruction of the pass itself", (by, program) =>
        {
            var joined = program.Add(MultiplyAdd, Number, All(by), by["sum"].Node, words: [0]);
            by["w"].Inputs = [new(joined)];
            Gone(program, by["sum"], IrNodeState.Unread);
            Gone(program, by["product"], IrNodeState.Unread);
        });
        Refused("the joined one as an equal value", (by, program) =>
        {
            by["product"].Operation = MultiplyAdd;
            by["product"].Inputs = All(by);
            by["w"].Inputs = [new(by["product"])];
            by["product"].SharedBy = [by["sum"].Node];
            Gone(program, by["sum"], IrNodeState.Shared, by["product"]);
        });
        Refused("a constant of values that are not known", (by, program) => { program.Fold(by["sum"], Constant, [0]); Gone(program, by["product"], IrNodeState.Unread); });
        Refused("other settings", (by, _) => by["z"].Words = [7]);
        Refused("another input", (by, _) => by["sum"].Inputs = [new(by["product"]), new(by["y"])]);
        void PassedOn(string what, string by, Maker maker) => Refused(what, (all, program) => { all["w"].Inputs = [new(all[by])]; Gone(program, all["sum"], IrNodeState.Place, all[by]); }, maker);
        PassedOn("a value as an input that it does not read", "z", new Maker().Make("x", Read).Make("z", Read, word: 1).Make("sum", Offset, "x x").Make("w", Store, "sum"));
        PassedOn("a value as the input of its input", "x", new Maker().Make("x", Read).Make("inner", Offset, "x x").Make("sum", Offset, "inner inner").Make("w", Store, "sum"));
        PassedOn("an operation that passes nothing on", "x", new Maker().Make("x", Read).Make("sum", Add, "x x").Make("w", Store, "sum"));
        Refused("two unequal numbers as one", (by, program) =>
        {
            program.Fold(by["sum"], Constant, [5]);
            by["six"].SharedBy = [by["sum"].Node];
            by["w"].Inputs = [new(by["six"])];
            Gone(program, by["sum"], IrNodeState.Shared, by["six"]);
        }, new Maker().Make("two", Constant, word: 2).Make("six", Constant, word: 6).Make("sum", Add, "two two").Make("w", Store, "sum"));
        Refused("an effect that nobody reads", (by, program) => Gone(program, by["w"], IrNodeState.Unread));
        Refused("two Signals as one", (by, program) => { by["a"].SharedBy = [by["b"].Node]; Gone(program, by["b"], IrNodeState.Shared, by["a"]); },
            new Maker().Make("x", Read).Make("a", Signal, "x").Make("b", Signal, "x"));
        Refused("a read from behind a write", (by, program) => { by["again"].SharedBy = []; by["x"].SharedBy = [by["again"].Node]; Gone(program, by["again"], IrNodeState.Shared, by["x"]); },
            new Maker().Make("x", Read).Make("w", Store, "x").Make("again", Read, region: 1));
        Refused("a further node that is not named", (by, program) => { by["w"].Inputs = [new(by["a"])]; Gone(program, by["b"], IrNodeState.Shared, by["a"]); },
            new Maker().Make("a", Read).Make("b", Read).Make("w", Store, "b"));
    }

    private static void Check(bool condition, string what)
    {
        if (!condition) throw new InvalidOperationException("Instruction IR: " + what);
    }
}
