using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The steps of a picture under the numbers that the registers use: from 1 on in the order of the program, and 0 is the pixel's UV. A step only reads earlier ones.
/// </summary>
internal sealed class PixelSteps
{
    public const int Uv = 0;
    private readonly int[][] _inputs;
    private readonly int[][] _sources;
    private readonly Dictionary<IrInstruction, int> _numbers;

    public PixelSteps(PixelIr picture)
    {
        (Tables, Result, Makers) = (picture.Tables, picture.Result, picture.Makers);
        Items = [picture.Uv, .. PixelIr.Steps(picture.Program)];
        _numbers = Items.Select((item, number) => (item, number)).ToDictionary(item => item.item, item => item.number);
        _inputs = [[-1, -1, -1, -1], .. Items.Skip(1).Select(item => Enumerable.Range(0, 4).Select(input => item.Input(input) is { } value ? Number(value) : -1).ToArray())];
        _sources = [.. _inputs.Select(inputs => inputs.Where(input => input >= 0).Distinct().ToArray())];
        Output = Number(Result);
    }

    public Func<IrInstruction, IrNode[]> Makers { get; }
    public PixelTables Tables { get; }
    public IReadOnlyList<IrInstruction> Items { get; }
    public IrInstruction Result { get; }
    /// <summary>The number of the result, or -1: a row.</summary>
    public int Output { get; }
    /// <summary>-1 for a row, which needs no register.</summary>
    public int Number(IrInstruction value) => _numbers.GetValueOrDefault(value, -1);
    public int Input(int step, int input) => _inputs[step][input];
    /// <summary>The different values a step reads, in the order of its inputs.</summary>
    public int[] Sources(int step) => _sources[step];
    public double Weight(int step) => PixelStepWeights.Of(Items[step], Tables);
}

/// <summary>
/// Puts the values of a picture in an order and in registers. A register is given back after its value is read last. Above
/// the given number of registers a value is dropped and computed again (docs/design/procedural-textures-2.md section 4).
/// </summary>
internal static class PixelProgramRegisters
{
    /// <summary>One step of the result: the value it makes, its register, and the registers of the inputs A to D (-1: no value). Value is its number in <see cref="PixelSteps"/>.</summary>
    internal readonly record struct Placed(int Value, int Register, int A, int B, int C, int D);

    /// <summary>The steps that make the result, or null if they do not fit in the registers.</summary>
    public static (List<Placed> Steps, int Output, int Registers)? Place(PixelSteps steps, int registers, int maximumSteps)
    {
        var order = Order(steps);
        return Reuse(steps, order, registers) ?? ComputeAgain(steps, order, registers, maximumSteps);
    }

    // How many steps all tries together may look at, and how many orders of one form. Not a time: the same graph must give the same program everywhere.
    private const int SearchedSteps = 12000, FewestOrders = 2, MostOrders = 12;

    /// <summary>
    /// The cheapest of several orders for several forms of one picture. For a picture that does not fit without computing a value again.
    /// </summary>
    public static (PixelSteps Form, List<Placed> Steps, int Output, int Registers)? Search(IReadOnlyList<PixelSteps> forms, int registers, int maximumSteps)
    {
        (PixelSteps, List<Placed> Steps, int, int)? best = null;
        var least = double.PositiveInfinity;
        foreach (var form in forms)
        {
            if (form.Output <= PixelSteps.Uv) continue;
            var orders = Math.Clamp(SearchedSteps / forms.Count / form.Output, FewestOrders, MostOrders);
            for (var attempt = 0; attempt < orders; ++attempt)
            {
                var order = Order(form, attempt);
                if ((Reuse(form, order, registers) ?? ComputeAgain(form, order, registers, maximumSteps)) is not { } placed) continue;
                var cost = placed.Steps.Sum(step => form.Weight(step.Value));
                if (cost > least || cost == least && placed.Steps.Count >= best!.Value.Steps.Count) continue;
                (best, least) = ((form, placed.Steps, placed.Output, placed.Registers), cost);
            }
        }
        return best;
    }

    /// <summary>The same without computing anything again.</summary>
    public static (List<Placed> Steps, int Output, int Registers)? Reuse(PixelSteps steps, int registers) =>
        Reuse(steps, Order(steps), registers);

    /// <summary>How many registers each value needs if nothing is shared.</summary>
    internal static int[] Needs(PixelSteps steps)
    {
        // A value only reads earlier ones, so one pass over them is enough.
        var need = new int[steps.Output + 1];
        for (var value = 1; value < need.Length; ++value)
        {
            need[value] = 1;
            var held = 0;
            foreach (var source in steps.Sources(value).Select(source => need[source]).OrderDescending())
                need[value] = Math.Max(need[value], source + held++);
        }
        return need;
    }

    /// <summary>Each value after what it reads. What needs the most registers comes first, so its registers are free for the rest.
    /// Another attempt changes these numbers a little, always in the same way.</summary>
    private static List<int> Order(PixelSteps steps, int attempt = 0)
    {
        double[] need = [.. Needs(steps).Select((registers, value) => registers * (attempt == 0 ? 1 : .6 + .8 * Part(attempt, value)))];
        var order = new List<int>();
        var state = new byte[steps.Output + 1]; // 0 new, 1 open, 2 done
        state[PixelSteps.Uv] = 2;
        // A stack, not recursion: a chain can be longer than the thread's stack is deep.
        var open = new Stack<int>([steps.Output]);
        while (open.Count > 0)
        {
            var value = open.Peek();
            if (state[value] == 0)
            {
                state[value] = 1;
                foreach (var source in steps.Sources(value).Where(source => state[source] == 0).OrderBy(source => need[source]))
                    open.Push(source);
                continue;
            }
            open.Pop();
            if (state[value] == 1) order.Add(value);
            state[value] = 2;
        }
        return order;
    }

    // A number from 0 to 1 that looks random.
    private static double Part(int attempt, int value)
    {
        var hash = unchecked((uint)value * 0x9e3779b9u ^ (uint)attempt * 0x85ebca6bu);
        hash = unchecked((hash ^ hash >> 15) * 0x2c1b3c6du);
        return (hash ^ hash >> 13) / 4294967296.0;
    }

    private static (List<Placed> Steps, int Output, int Registers)? Reuse(PixelSteps steps, List<int> order, int registers)
    {
        var output = steps.Output;
        var last = new int[output + 1];
        for (var at = 0; at < order.Count; ++at)
            foreach (var source in steps.Sources(order[at])) last[source] = at;
        last[output] = order.Count;
        var held = new int[output + 1];
        // Register 0 holds the UV, or is free if nothing reads it.
        var first = output == PixelSteps.Uv || order.Any(value => steps.Sources(value).Contains(PixelSteps.Uv)) ? 1 : 0;
        var free = new PriorityQueue<int, int>(Enumerable.Range(first, registers - first).Select(register => (register, register)));
        var result = new List<Placed>(order.Count);
        var used = 1;
        for (var at = 0; at < order.Count; ++at)
        {
            foreach (var source in steps.Sources(order[at]))
                if (last[source] == at) free.Enqueue(held[source], held[source]);
            if (free.Count == 0) return null;
            var register = free.Dequeue();
            result.Add(At(steps, order[at], register, held));
            held[order[at]] = register;
            used = Math.Max(used, register + 1);
        }
        return (result, held[output], used);
    }

    private static Placed At(PixelSteps steps, int value, int register, int[] held)
    {
        int Register(int input) => steps.Input(value, input) is >= 0 and var source ? held[source] : -1;
        return new(value, register, Register(0), Register(1), Register(2), Register(3));
    }

    private sealed class Making(int value, int[] sources)
    {
        public int Value { get; } = value;
        public int[] Sources { get; } = sources;
        public int Ready { get; set; }
    }

    // Values that are read soon or are dear to compute stay; the UV always stays, as nothing can compute it.
    private static (List<Placed> Steps, int Output, int Registers)? ComputeAgain(PixelSteps steps, List<int> order, int registers, int maximumSteps) =>
        ComputeAgain(steps, order, registers, maximumSteps, true) ?? ComputeAgain(steps, order, registers, maximumSteps, false);

    // presentFirst: a step's inputs that are there are kept first, which saves steps. Otherwise what needs the most registers comes first,
    // and then every picture fits whose parts would fit if nothing were shared.
    private static (List<Placed> Steps, int Output, int Registers)? ComputeAgain(PixelSteps steps, List<int> order, int registers, int maximumSteps, bool presentFirst)
    {
        var output = steps.Output;
        var need = Needs(steps);
        var reads = new List<int>?[output + 1];
        var cost = new double[output + 1];
        for (var at = 0; at < order.Count; ++at)
        {
            cost[order[at]] = steps.Weight(order[at]);
            foreach (var source in steps.Sources(order[at]))
            {
                (reads[source] ??= []).Add(at);
                cost[order[at]] = Math.Min(cost[order[at]] + cost[source], 1e300);
            }
        }
        (reads[output] ??= []).Add(order.Count);
        // The next step from `at` on that reads a value.
        int Next(int value, int at)
        {
            var readers = reads[value]!;
            var found = readers.BinarySearch(at);
            found = found < 0 ? ~found : found;
            return found < readers.Count ? readers[found] : int.MaxValue;
        }
        var held = new int[output + 1];
        Array.Fill(held, -1);
        held[PixelSteps.Uv] = 0;
        var pinned = new int[output + 1];
        var present = new HashSet<int>();
        var free = new PriorityQueue<int, int>(Enumerable.Range(1, registers - 1).Select(register => (register, register)));
        var result = new List<Placed>();
        var used = 1;
        void Drop(int value)
        {
            free.Enqueue(held[value], held[value]);
            held[value] = -1;
            present.Remove(value);
        }
        var open = new Stack<Making>();
        for (var at = 0; at < order.Count; ++at)
        {
            open.Push(new(order[at], [.. steps.Sources(order[at]).OrderBy(source => presentFirst && held[source] < 0).ThenByDescending(source => need[source])]));
            while (open.Count > 0)
            {
                var making = open.Peek();
                if (making.Ready < making.Sources.Length)
                {
                    var source = making.Sources[making.Ready];
                    if (held[source] >= 0)
                    {
                        ++pinned[source];
                        ++making.Ready;
                    }
                    else open.Push(new(source, [.. steps.Sources(source).OrderByDescending(input => need[input])]));
                    continue;
                }
                open.Pop();
                var main = open.Count == 0;
                var step = At(steps, making.Value, -1, held);
                foreach (var source in making.Sources)
                    if (--pinned[source] == 0 && source != PixelSteps.Uv && Next(source, main ? at + 1 : at) == int.MaxValue) Drop(source);
                if (free.Count == 0)
                {
                    var victim = -1;
                    var least = double.PositiveInfinity;
                    foreach (var value in present)
                    {
                        if (pinned[value] > 0) continue;
                        var worth = cost[value] / (1.0 + Next(value, main ? at + 1 : at) - at);
                        if (worth < least || worth == least && value < victim) (victim, least) = (value, worth);
                    }
                    if (victim < 0) return null;
                    Drop(victim);
                }
                var register = free.Dequeue();
                held[making.Value] = register;
                present.Add(making.Value);
                used = Math.Max(used, register + 1);
                result.Add(step with { Register = register });
                if (result.Count > maximumSteps) return null;
            }
        }
        return (result, held[output], used);
    }
}
