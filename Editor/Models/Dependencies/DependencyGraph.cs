namespace LiberaFx.Models.Dependencies;

/// <summary>#203 (docs/design/dependency-graph.md §2): what can be depended on.</summary>
/// Library (#215/#227): a Sprite Animation or Point Set library asset (shared-libraries.md §4); Tag is the library kind.
public enum DependencyVertexKind { Effect, Group, Resource, Channel, Library }

/// <summary>§3: reference = needed to build or draw; read / publish = exchanged at runtime through a channel.</summary>
public enum DependencyEdgeKind { Reference, Read, Publish }

/// <summary>§3: hard = cooked and loaded with the effect; soft = looked up at runtime (missing = empty); copy = the
/// referrer holds its own copy (Graph Group instances).</summary>
public enum DependencyStrength { Hard, Soft, Copy }

/// <summary>§2: the runtime channels effects exchange today. Game: published by the game (never dangles).</summary>
public enum DependencyChannelCategory { None, Particles, Fields, Fluids, Game, Points }

/// <summary>A vertex. <paramref name="Key"/> is its identity (§2: ids, never paths, except the two explicit
/// fallbacks); <paramref name="Name"/> is only for display.</summary>
public sealed record DependencyVertex(string Key, DependencyVertexKind Kind, string Name, Guid Id = default,
    DependencyChannelCategory Category = DependencyChannelCategory.None, string Tag = "", string? Path = null);

/// <summary>An edge, with where it comes from: the node and the chain of containing Group / Spawnable node ids.</summary>
public sealed record DependencyEdge(string From, string To, DependencyEdgeKind Kind, DependencyStrength Strength,
    Guid NodeId = default, IReadOnlyList<Guid>? Scope = null, string NodeName = "")
{
    /// <summary>A read that only counts publishers in other effects (Exclude this effect).</summary>
    public bool ExcludeSelf { get; init; }
    /// <summary>Match None: reads everything that is not tagged; never dangles.</summary>
    public bool MatchesUntagged { get; init; }
}

public static class DependencyKeys
{
    public static string Effect(Guid assetId) => "effect:" + assetId.ToString("D");
    public static string EffectPath(string fullPath) =>
        "effect-path:" + (OperatingSystem.IsWindows() ? Path.GetFullPath(fullPath).ToUpperInvariant() : Path.GetFullPath(fullPath));
    public static string Group(Guid id) => "group:" + id.ToString("D");
    public static string Resource(Guid id) => "resource:" + id.ToString("D");
    /// <summary>#215/#227: a library asset; <paramref name="kind"/> is "sprite" or "points".</summary>
    public static string Library(string kind, Guid id) => "library:" + kind + ":" + id.ToString("D");
    public const string SpriteLibrary = "sprite";
    public const string PointsLibrary = "points";
    /// <summary>#290: an entry of the project's Global Game I/O list.</summary>
    public const string Global = "global";
    public static string ResourcePath(string path) => "resource-path:" + path;
    public static string Channel(DependencyChannelCategory category, string tag) =>
        "channel:" + category.ToString().ToLowerInvariant() + ":" + tag;

    public static DependencyVertex ChannelVertex(DependencyChannelCategory category, string tag) =>
        new(Channel(category, tag), DependencyVertexKind.Channel, tag, Category: category, Tag: tag);
}

/// <summary>
/// #203: the project's dependency graph. Built from explicit data only (each effect's own edges); answers questions
/// and never changes documents. <see cref="Incomplete"/> is set when a document could not be read or a limit was
/// reached: then "nothing depends on X" is never claimed.
/// </summary>
public sealed class DependencyGraph
{
    private readonly Dictionary<string, DependencyVertex> _vertices;
    private readonly ILookup<string, DependencyEdge> _outgoing;
    private readonly ILookup<string, DependencyEdge> _incoming;

    public static DependencyGraph Empty { get; } = new([], [], [], false);

    public IReadOnlyCollection<DependencyVertex> Vertices => _vertices.Values;
    public IReadOnlyList<DependencyEdge> Edges { get; }
    /// <summary>Documents that could not be read, as "name: reason" (their edges are unknown, not absent).</summary>
    public IReadOnlyList<string> Unread { get; }
    public bool Incomplete { get; }

    public DependencyGraph(IEnumerable<DependencyVertex> vertices, IEnumerable<DependencyEdge> edges,
        IReadOnlyList<string> unread, bool truncated)
    {
        _vertices = new Dictionary<string, DependencyVertex>(StringComparer.Ordinal);
        foreach (var vertex in vertices)
            if (!_vertices.TryGetValue(vertex.Key, out var existing) || existing.Path is null && vertex.Path is not null)
                _vertices[vertex.Key] = vertex;
        Edges = edges.Where(edge => _vertices.ContainsKey(edge.From) && _vertices.ContainsKey(edge.To)).Distinct().ToArray();
        _outgoing = Edges.ToLookup(edge => edge.From, StringComparer.Ordinal);
        _incoming = Edges.ToLookup(edge => edge.To, StringComparer.Ordinal);
        Unread = unread;
        Incomplete = truncated || unread.Count > 0;
    }

    public DependencyVertex? Find(string key) => _vertices.GetValueOrDefault(key);

    /// <summary>What <paramref name="key"/> depends on (its own edges).</summary>
    public IReadOnlyList<DependencyEdge> DependsOn(string key) => _outgoing[key].ToArray();

    /// <summary>Who depends on <paramref name="key"/>. For a channel: its readers and publishers.</summary>
    public IReadOnlyList<DependencyEdge> DependedBy(string key) => _incoming[key].ToArray();

    /// <summary>
    /// §8 delete impact: every vertex that needs <paramref name="key"/>, directly or through others (the reverse
    /// closure of reference edges; for a channel, its readers). Ordered by distance, then key.
    /// </summary>
    public IReadOnlyList<DependencyVertex> Impact(string key)
    {
        var seen = new HashSet<string>(StringComparer.Ordinal) { key };
        var result = new List<DependencyVertex>();
        var frontier = new List<string> { key };
        while (frontier.Count > 0)
        {
            var next = new List<string>();
            foreach (var current in frontier)
                foreach (var edge in _incoming[current].Where(edge => edge.Kind != DependencyEdgeKind.Publish)
                             .OrderBy(edge => edge.From, StringComparer.Ordinal))
                    if (seen.Add(edge.From))
                    {
                        next.Add(edge.From);
                        result.Add(_vertices[edge.From]);
                    }
            frontier = next;
        }
        return result;
    }

    /// <summary>The channels published in the project, by category (for the read checks).</summary>
    public IEnumerable<(DependencyEdge Edge, DependencyVertex Channel)> Publications() =>
        Edges.Where(edge => edge.Kind == DependencyEdgeKind.Publish).Select(edge => (edge, _vertices[edge.To]));
}
