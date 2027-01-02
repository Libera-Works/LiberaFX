using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

// #641: the one place that knows when an edit is over. While a command runs, whoever wants the graph looked through only says so; then the document is checked once,
// and the open graph is looked through once, with the types that the check worked out.
public sealed partial class GraphWorkspaceViewModel
{
    /// <param name="ByKind">The definitions at that time: a project can bring others.</param>
    private sealed record CheckedDocument(GraphSnapshot Root, IReadOnlyDictionary<GraphNodeKind, GraphNodeDefinition> ByKind,
        Dictionary<GraphSnapshot, IReadOnlyDictionary<Guid, GraphNodeDefinition>> Types);

    private CheckedDocument? _checked; // of the document, not of its inline graphs
    private int _edits;
    private bool _lookDue;

    /// <summary>Runs an edit of this graph. When it is over, the graph is looked through once, if something asked for it.</summary>
    /// <param name="undo">Takes back an edit that failed.</param>
    private void AsOneEdit(Action edit, Action undo)
    {
        try
        {
            _edits++;
            try { edit(); }
            finally { _edits--; }
            LookIfDue(); // what cannot be looked through is taken back too
        }
        catch
        {
            undo();
            LookIfDue();
            throw;
        }
    }

    private void LookIfDue()
    {
        if (_wiresDue && _edits == 0) RefreshWires();
        if (_lookDue && _edits == 0) RefreshTypeDiagnostics();
        if (_edits == 0) EditOver?.Invoke();
    }

    /// <summary>For a view that reads much of the graph: it waits for <see cref="EditOver"/> while <see cref="IsInEdit"/>.</summary>
    internal event Action? EditOver;
    internal bool IsInEdit => _edits > 0;

    private bool _wiresDue;
    /// <summary>The numbers at the wires of a Signal and the wires that belong to a formula, for all wires of the graph.</summary>
    private void RefreshWires()
    {
        _wiresDue = _edits > 0;
        if (_wiresDue) return;
        RefreshSignalOrder();
        RefreshExpressionInputWires();
    }

    /// <summary>Whether somebody looks when the edit is over, so that nobody has to now.</summary>
    private bool LeavesTheLook()
    {
        _lookDue = _edits > 0;
        return _lookDue;
    }

    /// <summary>Throws InvalidDataException for a document that is no valid graph. The same object is checked once.</summary>
    private void CheckDocument(GraphSnapshot root)
    {
        var byKind = GraphNodeDefinition.ByKind;
        if (_document._checked is { } last && ReferenceEquals(last.Root, root) && ReferenceEquals(last.ByKind, byKind)) return;
        var types = new Dictionary<GraphSnapshot, IReadOnlyDictionary<Guid, GraphNodeDefinition>>(ReferenceEqualityComparer.Instance);
        GraphValidator.Validate(root, types);
        _document._checked = new(root, byKind, types);
    }

    /// <summary>The types of the open graph: those of the check, when it saw this same graph.</summary>
    private IReadOnlyDictionary<Guid, GraphNodeDefinition> TypesOf(GraphSnapshot level, OuterNames? outer) =>
        outer is null && _document._checked is { } last && ReferenceEquals(last.ByKind, GraphNodeDefinition.ByKind) && GraphAt(last.Root, _graphPath) is { } seen &&
        last.Types.TryGetValue(seen, out var types) && SaysTheSame(level, seen) ? types : GraphPolymorphism.Resolve(level, outer);

    // The document has the hidden containers too, which no canvas shows and no wire reaches.
    private static bool SaysTheSame(GraphSnapshot level, GraphSnapshot seen)
    {
        var at = 0;
        foreach (var node in seen.Nodes)
        {
            if (GraphLayers.IsHidden(node.Kind)) continue;
            if (at == level.Nodes.Count || level.Nodes[at++] != node) return false;
        }
        return at == level.Nodes.Count && level.Connections.SequenceEqual(seen.Connections);
    }
}
