namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Puts the values of a picture in an order and in registers. A register is given back after its value is read last. Above
/// the given number of registers a value is dropped and computed again (docs/design/procedural-textures-2.md section 4).
/// </summary>
internal static class PixelProgramRegisters
{
    /// <summary>One step of the result: the value it makes, its register, and the registers of the inputs A to D (-1: no value).</summary>
    internal readonly record struct Placed(int Value, int Register, int A, int B, int C, int D);

    /// <summary>The steps that make <paramref name="output"/>, or null if they do not fit in the registers.</summary>
    public static (List<Placed> Steps, int Output, int Registers)? Place(PixelProgramValues values, int output, int registers, int maximumSteps)
    {
        var order = Order(values.Values, output);
        return Reuse(values.Values, order, output, registers) ?? ComputeAgain(values.Values, order, output, registers, maximumSteps);
    }

    /// <summary>The same without computing anything again.</summary>
    public static (List<Placed> Steps, int Output, int Registers)? Reuse(PixelProgramValues values, int output, int registers) =>
        Reuse(values.Values, Order(values.Values, output), output, registers);

    /// <summary>How many registers each value needs if nothing is shared.</summary>
    private static int[] Needs(List<PixelProgramValues.Value> values, int output)
    {
        // A value only reads earlier ones, so one pass over them is enough.
        var need = new int[output + 1];
        for (var value = 1; value <= output; ++value)
        {
            need[value] = 1;
            var held = 0;
            foreach (var source in values[value].Sources().Select(source => need[source]).OrderDescending())
                need[value] = Math.Max(need[value], source + held++);
        }
        return need;
    }

    /// <summary>Each value after what it reads. What needs the most registers comes first, so its registers are free for the rest.</summary>
    private static List<int> Order(List<PixelProgramValues.Value> values, int output)
    {
        var need = Needs(values, output);
        var order = new List<int>();
        var state = new byte[output + 1]; // 0 new, 1 open, 2 done
        state[PixelProgramValues.Uv] = 2;
        // A stack, not recursion: a chain can be longer than the thread's stack is deep.
        var open = new Stack<int>([output]);
        while (open.Count > 0)
        {
            var value = open.Peek();
            if (state[value] == 0)
            {
                state[value] = 1;
                foreach (var source in values[value].Sources().Where(source => state[source] == 0).OrderBy(source => need[source]))
                    open.Push(source);
                continue;
            }
            open.Pop();
            if (state[value] == 1) order.Add(value);
            state[value] = 2;
        }
        return order;
    }

    private static (List<Placed>, int, int)? Reuse(List<PixelProgramValues.Value> values, List<int> order, int output, int registers)
    {
        var last = new int[output + 1];
        for (var at = 0; at < order.Count; ++at)
            foreach (var source in values[order[at]].Sources()) last[source] = at;
        last[output] = order.Count;
        var held = new int[output + 1];
        // Register 0 holds the UV, or is free if nothing reads it.
        var first = output == PixelProgramValues.Uv || order.Any(value => values[value].Sources().Contains(PixelProgramValues.Uv)) ? 1 : 0;
        var free = new PriorityQueue<int, int>(Enumerable.Range(first, registers - first).Select(register => (register, register)));
        var steps = new List<Placed>(order.Count);
        var used = 1;
        for (var at = 0; at < order.Count; ++at)
        {
            var value = values[order[at]];
            foreach (var source in value.Sources())
                if (last[source] == at) free.Enqueue(held[source], held[source]);
            if (free.Count == 0) return null;
            var register = free.Dequeue();
            steps.Add(At(values, order[at], register, held));
            held[order[at]] = register;
            used = Math.Max(used, register + 1);
        }
        return (steps, held[output], used);
    }

    private static Placed At(List<PixelProgramValues.Value> values, int value, int register, int[] held)
    {
        int Register(int input) => input is >= 0 and not PixelProgramValues.None ? held[input] : -1;
        var step = values[value];
        return new(value, register, Register(step.A), Register(step.B), Register(step.C), Register(step.D));
    }

    private sealed class Making(int value, int[] sources)
    {
        public int Value { get; } = value;
        public int[] Sources { get; } = sources;
        public int Ready { get; set; }
    }

    // Values that are read soon or are dear to compute stay; the UV always stays, as nothing can compute it.
    private static (List<Placed>, int, int)? ComputeAgain(List<PixelProgramValues.Value> values, List<int> order, int output, int registers, int maximumSteps)
    {
        var need = Needs(values, output);
        var reads = new List<int>?[output + 1];
        var cost = new double[output + 1];
        for (var at = 0; at < order.Count; ++at)
        {
            cost[order[at]] = 1;
            foreach (var source in values[order[at]].Sources())
            {
                (reads[source] ??= []).Add(at);
                cost[order[at]] = Math.Min(cost[order[at]] + cost[source], 1e300);
            }
        }
        (reads[output] ??= []).Add(order.Count);
        // The next step from `at` on that reads a value.
        int Next(int value, int at)
        {
            var steps = reads[value]!;
            var found = steps.BinarySearch(at);
            found = found < 0 ? ~found : found;
            return found < steps.Count ? steps[found] : int.MaxValue;
        }
        var held = new int[output + 1];
        Array.Fill(held, -1);
        held[PixelProgramValues.Uv] = 0;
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
            open.Push(new(order[at], [.. values[order[at]].Sources().OrderBy(source => held[source] < 0).ThenByDescending(source => need[source])]));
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
                    else open.Push(new(source, [.. values[source].Sources().OrderByDescending(input => need[input])]));
                    continue;
                }
                open.Pop();
                var main = open.Count == 0;
                var step = At(values, making.Value, -1, held);
                foreach (var source in making.Sources)
                    if (--pinned[source] == 0 && source != PixelProgramValues.Uv && Next(source, main ? at + 1 : at) == int.MaxValue) Drop(source);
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
