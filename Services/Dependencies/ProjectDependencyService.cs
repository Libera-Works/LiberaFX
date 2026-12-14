using LiberaFx.Models.Dependencies;

namespace LiberaFx.Services.Dependencies;

/// <summary>
/// #203 §4: the editor's current project dependency graph and its checks. The main window asks for a refresh when a
/// document opens, closes, is saved or becomes active; a refresh replaces the graph as one piece and raises
/// <see cref="Changed"/> (on a worker thread: listeners post to the UI thread).
/// </summary>
public sealed class ProjectDependencyService
{
    private readonly object _gate = new();
    private CancellationTokenSource? _pending;
    private int _generation;

    public static ProjectDependencyService Shared { get; } = new();

    public DependencyGraph Graph { get; private set; } = DependencyGraph.Empty;
    public IReadOnlyList<DependencyIssue> Issues { get; private set; } = [];
    public IReadOnlyList<string> Roots { get; private set; } = [];
    public event EventHandler? Changed;

    /// <summary>Rebuilds the graph from <paramref name="roots"/> and the open documents; an older refresh still
    /// running is cancelled, so the last request wins.</summary>
    public async Task RefreshAsync(IReadOnlyList<string> roots, IReadOnlyList<DependencyDocument> open)
    {
        CancellationTokenSource source;
        int generation;
        lock (_gate)
        {
            _pending?.Cancel();
            _pending = source = new CancellationTokenSource();
            generation = ++_generation;
        }
        try
        {
            var graph = await Task.Run(() => ProjectDependencyIndex.ScanAsync(roots, open, source.Token), source.Token);
            var issues = DependencyChecks.Run(graph);
            lock (_gate)
            {
                if (generation != _generation) return;
                (Graph, Issues, Roots) = (graph, issues, roots);
            }
            Changed?.Invoke(this, EventArgs.Empty);
        }
        catch (OperationCanceledException) { } // a newer refresh replaced this one
    }

    /// <summary>Replaces the graph directly (tests, MCP with documents it was given).</summary>
    public void Set(DependencyGraph graph, IReadOnlyList<string>? roots = null)
    {
        lock (_gate)
        {
            _pending?.Cancel();
            ++_generation;
            (Graph, Issues, Roots) = (graph, DependencyChecks.Run(graph), roots ?? []);
        }
        Changed?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>The issues located on <paramref name="nodeId"/> (the reading node of a read edge).</summary>
    public IEnumerable<DependencyIssue> IssuesOn(Guid nodeId) => Issues.Where(issue => issue.Edge.NodeId == nodeId);
}
