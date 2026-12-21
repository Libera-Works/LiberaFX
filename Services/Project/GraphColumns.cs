namespace LiberaFx.Services.Project;

/// <summary>
/// Where the nodes of a graph go (#358): columns from left to right along the wires. A node stands in the column just
/// before the first node that uses it, so constants are beside their use and not all at the left edge. In a column the
/// nodes stand in the order of the pins they feed, as near to the height of those pins as their neighbours allow.
/// </summary>
internal static class GraphColumns
{
    internal readonly record struct Box(Guid Id, double Width, double Height);
    /// <summary>A wire; the offsets are the heights of its pins below the tops of the nodes.</summary>
    internal readonly record struct Wire(Guid Source, Guid Target, double SourceOffset, double TargetOffset);

    private const int Sweeps = 12;

    public static IReadOnlyDictionary<Guid, (double X, double Y)> Place(IReadOnlyList<Box> boxes, IReadOnlyList<Wire> wires,
        double horizontalGap, double verticalGap)
    {
        var index = boxes.Select((box, i) => (box.Id, i)).ToDictionary(item => item.Id, item => item.i);
        var inputs = boxes.Select(_ => new List<(int Node, double Own, double Other)>()).ToArray();
        var outputs = boxes.Select(_ => new List<(int Node, double Own, double Other)>()).ToArray();
        foreach (var wire in wires)
            if (index.TryGetValue(wire.Source, out var source) && index.TryGetValue(wire.Target, out var target) && source != target)
            {
                inputs[target].Add((source, wire.TargetOffset, wire.SourceOffset));
                outputs[source].Add((target, wire.SourceOffset, wire.TargetOffset));
            }
        foreach (var list in inputs) list.Sort((a, b) => a.Own.CompareTo(b.Own));

        var column = Columns(inputs, outputs);
        var columns = Enumerable.Range(0, column.DefaultIfEmpty(-1).Max() + 1).Select(_ => new List<int>()).ToArray();
        // First order: from each end of the graph back through its inputs, pin by pin.
        var seen = new bool[boxes.Count];
        foreach (var end in Enumerable.Range(0, boxes.Count).Where(i => outputs[i].Count == 0).OrderByDescending(i => column[i])) Visit(end);
        for (var i = 0; i < boxes.Count; i++) Visit(i);

        var y = new double[boxes.Count];
        foreach (var list in columns) Stack(list, _ => 0);
        for (var sweep = 0; sweep < Sweeps; sweep++)
        {
            // Towards the inputs first: what a node reads settles beside it; then back, so that chains become straight.
            for (var c = columns.Length - 1; c >= 0; c--) Settle(columns[c], outputs);
            if (sweep < Sweeps - 1) for (var c = 0; c < columns.Length; c++) Settle(columns[c], inputs);
        }

        // Parts of the graph that settled far apart: a band with no node in any column keeps only three gaps.
        var bottom = double.NegativeInfinity;
        var closed = 0d;
        foreach (var i in Enumerable.Range(0, boxes.Count).OrderBy(i => y[i]).ToArray())
        {
            if (bottom > double.NegativeInfinity) closed += Math.Max(0, y[i] - bottom - 3 * verticalGap);
            bottom = Math.Max(bottom, y[i] + boxes[i].Height);
            y[i] -= closed;
        }
        var top = y.DefaultIfEmpty(0).Min();
        var result = new Dictionary<Guid, (double, double)>();
        var x = 0d;
        foreach (var list in columns)
        {
            foreach (var i in list) result[boxes[i].Id] = (x, Math.Round(y[i] - top));
            x += list.Select(i => boxes[i].Width).DefaultIfEmpty(0).Max() + horizontalGap;
        }
        return result;

        void Visit(int start)
        {
            var stack = new Stack<int>();
            stack.Push(start);
            while (stack.Count > 0)
            {
                var i = stack.Pop();
                if (seen[i]) continue;
                seen[i] = true;
                columns[column[i]].Add(i);
                for (var k = inputs[i].Count - 1; k >= 0; k--) stack.Push(inputs[i][k].Node);
            }
        }

        void Settle(List<int> list, List<(int Node, double Own, double Other)>[] neighbours)
        {
            var wanted = list.ToDictionary(i => i, i =>
            {
                var heights = neighbours[i].Select(n => y[n.Node] + n.Other - n.Own).Order().ToArray();
                return heights.Length == 0 ? y[i] : (heights[(heights.Length - 1) / 2] + heights[heights.Length / 2]) / 2;
            });
            var order = list.Select((i, k) => (i, k)).OrderBy(item => wanted[item.i]).ThenBy(item => item.k).Select(item => item.i).ToArray();
            list.Clear();
            list.AddRange(order);
            Stack(list, i => wanted[i]);
        }

        // The heights nearest to the wanted ones that keep the order and the gaps: neighbours that touch move as one block.
        void Stack(List<int> list, Func<int, double> wanted)
        {
            var blocks = new List<(double Sum, int Count, int First, double Length)>();
            for (var k = 0; k < list.Count; k++)
            {
                var block = (Sum: wanted(list[k]), Count: 1, First: k, Length: boxes[list[k]].Height + verticalGap);
                while (blocks.Count > 0 && blocks[^1] is var above && above.Sum / above.Count + above.Length > block.Sum / block.Count)
                {
                    block = (above.Sum + block.Sum - above.Length * block.Count, above.Count + block.Count, above.First, above.Length + block.Length);
                    blocks.RemoveAt(blocks.Count - 1);
                }
                blocks.Add(block);
            }
            foreach (var block in blocks)
            {
                var at = block.Sum / block.Count;
                for (var k = block.First; k < block.First + block.Count; k++)
                {
                    y[list[k]] = at;
                    at += boxes[list[k]].Height + verticalGap;
                }
            }
        }
    }

    /// <summary>
    /// Where the frames of a graph go: each in the first column after the frames it uses, and in a column from top to bottom
    /// in the given order, so that a graph reads in the order in which its author wrote it. A wire that closes a circle
    /// (two frames that use each other) counts for nothing.
    /// </summary>
    public static IReadOnlyDictionary<Guid, (double X, double Y)> Read(IReadOnlyList<Box> boxes, IEnumerable<(Guid Source, Guid Target)> links,
        double horizontalGap, double verticalGap)
    {
        var before = boxes.ToDictionary(box => box.Id, _ => new HashSet<Guid>());
        bool Uses(Guid user, Guid used) => user == used || before[user].Any(next => Uses(next, used));
        foreach (var (source, target) in links.Distinct())
            if (before.ContainsKey(source) && before.ContainsKey(target) && !Uses(source, target)) before[target].Add(source);
        var known = new Dictionary<Guid, int>();
        int Column(Guid id) => known.TryGetValue(id, out var column) ? column : known[id] = before[id].Select(Column).DefaultIfEmpty(-1).Max() + 1;
        var places = new Dictionary<Guid, (double, double)>();
        var x = 0d;
        foreach (var column in boxes.GroupBy(box => Column(box.Id)).OrderBy(group => group.Key))
        {
            var y = 0d;
            foreach (var box in column)
            {
                places[box.Id] = (x, Math.Round(y));
                y += box.Height + verticalGap;
            }
            x += column.Max(box => box.Width) + horizontalGap;
        }
        return places;
    }

    private static int[] Columns(List<(int Node, double Own, double Other)>[] inputs, List<(int Node, double Own, double Other)>[] outputs)
    {
        var count = inputs.Length;
        var waiting = inputs.Select(list => list.Count).ToArray();
        var ready = new Queue<int>(Enumerable.Range(0, count).Where(i => waiting[i] == 0));
        var order = new List<int>(count);
        var column = new int[count];
        while (ready.TryDequeue(out var i))
        {
            order.Add(i);
            foreach (var (target, _, _) in outputs[i])
            {
                column[target] = Math.Max(column[target], column[i] + 1);
                if (--waiting[target] == 0) ready.Enqueue(target);
            }
        }
        if (order.Count != count) throw new ArgumentException("Cannot lay out a cyclic graph.");
        for (var k = count - 1; k >= 0; k--)
            if (outputs[order[k]].Count > 0) column[order[k]] = outputs[order[k]].Min(output => column[output.Node]) - 1;
        return column;
    }
}
