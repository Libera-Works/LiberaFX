using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #114: an owner whose graph has two displays, Stack (cards) and Nodes (the node canvas). Both show the same graph; which
/// one opens is an editor setting of the owner, never part of the compiled data. The owners are Procedural Texture,
/// Material and Model; nothing here is about images or geometry.
/// </summary>
public static class CardGraph
{
    /// <summary>The owner's editor setting: its last display. Absent: <see cref="OpensAsNodes"/>'s default.</summary>
    public const string DisplayParameter = "editor.display";
    public const string StackDisplay = "stack";
    public const string NodesDisplay = "nodes";

    public static bool IsOwner(GraphNodeKind kind) => ProceduralGraph.IsOwner(kind);

    /// <summary>The display the owner opens with: the last one chosen on it, and Stack for a new node.</summary>
    public static bool OpensAsNodes(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == DisplayParameter)?.Value is { ValueKind: JsonValueKind.String } value &&
        value.GetString() == NodesDisplay;

    /// <summary>The same for an owner with this graph. The stack writes a graph again from its rows and has no card for a group, so a graph with groups has only Nodes.</summary>
    public static bool OpensAsNodes(IReadOnlyList<NodeParameterSnapshot>? parameters, GraphSnapshot? graph) => OpensAsNodes(parameters) || PictureGroups.Has(graph);

    public static IReadOnlyList<NodeParameterSnapshot> WithDisplay(IReadOnlyList<NodeParameterSnapshot>? parameters, bool nodes) =>
        [.. (parameters ?? []).Where(item => item.Id != DisplayParameter),
            new(DisplayParameter, "string", JsonSerializer.SerializeToElement(nodes ? NodesDisplay : StackDisplay))];

    /// <summary>One place of the stack: a card (one row) or a chip (connected calculations, in row order).</summary>
    /// <param name="Rows">Indices into the rows.</param>
    /// <param name="Unused">Nothing it makes reaches the result.</param>
    /// <param name="Readers">How many other cards, chips and result inputs read it.</param>
    public sealed record Cell(IReadOnlyList<int> Rows, bool IsChip, bool Unused, int Readers)
    {
        public bool Shared => Readers > 1;
    }

    /// <summary>
    /// The stack of a graph given as rows: the rows each one reads (always earlier ones), and the rows the result reads.
    /// Every cell comes after what it reads; unused cells come last. A chip never reads itself through a card: only
    /// calculations with the same number of cards before them are joined, and used ones never with unused ones.
    /// </summary>
    public static IReadOnlyList<Cell> Stack(IReadOnlyList<IReadOnlyList<int>> inputs, IReadOnlyList<int> outputs, Func<int, bool> isCalculation)
    {
        var count = inputs.Count;
        var cardsBefore = new int[count];
        var cell = new int[count]; // union-find; the parent of a row is an earlier row
        int Find(int row) { while (cell[row] != row) row = cell[row]; return row; }
        var used = new bool[count];
        void Use(int row)
        {
            if (used[row]) return;
            used[row] = true;
            foreach (var source in inputs[row]) Use(source);
        }
        foreach (var output in outputs) Use(output);
        for (var row = 0; row < count; row++)
        {
            cell[row] = row;
            cardsBefore[row] = inputs[row].Select(source => cardsBefore[source] + (isCalculation(source) ? 0 : 1)).DefaultIfEmpty(0).Max();
            if (!isCalculation(row)) continue;
            foreach (var source in inputs[row].Where(source => isCalculation(source) &&
                cardsBefore[source] == cardsBefore[row] && used[source] == used[row]))
            {
                var (a, b) = (Find(source), Find(row));
                cell[Math.Max(a, b)] = Math.Min(a, b);
            }
        }
        var rows = Enumerable.Range(0, count).GroupBy(Find).ToDictionary(group => group.Key, group => group.ToArray());
        var readers = rows.Keys.ToDictionary(key => key, _ => 0);
        foreach (var (key, members) in rows)
            foreach (var source in members.SelectMany(row => inputs[row]).Select(Find).Distinct().Where(source => source != key)) readers[source]++;
        foreach (var output in outputs.Select(Find)) readers[output]++;
        var order = new List<Cell>();
        var placed = new HashSet<int>();
        void Place(int key)
        {
            if (!placed.Add(key)) return;
            foreach (var source in rows[key].SelectMany(row => inputs[row]).Select(Find).Distinct().Where(source => source != key)) Place(source);
            order.Add(new(rows[key], isCalculation(key), !used[key], readers[key]));
        }
        for (var row = 0; row < count; row++) Place(Find(row));
        return [.. order.Where(item => !item.Unused), .. order.Where(item => item.Unused)];
    }
}
