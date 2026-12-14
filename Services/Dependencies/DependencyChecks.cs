using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Dependencies;

public enum DependencyIssueKind { DanglingRead, CategoryMismatch, SimilarName, Loop, UnregisteredName }
public enum DependencyIssueSeverity { Info, Warning }

/// <summary>One finding (dependency-graph.md §5). <paramref name="Edge"/> locates it (the reading node).</summary>
public sealed record DependencyIssue(DependencyIssueKind Kind, DependencyIssueSeverity Severity, DependencyEdge Edge,
    string Tag, string Detail);

/// <summary>#203 §5: the checks over a project dependency graph. They warn and inform; they never stop a build.</summary>
public static class DependencyChecks
{
    public static IReadOnlyList<DependencyIssue> Run(DependencyGraph graph)
    {
        var issues = new List<DependencyIssue>();
        var publications = graph.Publications().ToArray();
        foreach (var edge in graph.Edges.Where(edge => edge.Kind == DependencyEdgeKind.Read))
        {
            if (edge.MatchesUntagged || graph.Find(edge.To) is not { } channel || channel.Category == DependencyChannelCategory.Game)
                continue;
            // #201: shared names are published by the game (and later by library assets): a registered name never
            // dangles; a name the registry does not know is a warning (the read stays empty at runtime).
            if (channel.Category == DependencyChannelCategory.Points)
            {
                if (channel.Id == Guid.Empty)
                    issues.Add(new(DependencyIssueKind.UnregisteredName, DependencyIssueSeverity.Warning, edge, channel.Tag, ""));
                continue;
            }
            bool Counts((DependencyEdge Edge, DependencyVertex Channel) item) =>
                (!edge.ExcludeSelf || item.Edge.From != edge.From) && LiberaTag.Matches(item.Channel.Tag, channel.Tag);
            if (publications.Any(item => item.Channel.Category == channel.Category && Counts(item))) continue;
            var elsewhere = publications.Where(item => item.Channel.Category != channel.Category && Counts(item))
                .Select(item => item.Channel.Category).Distinct().OrderBy(item => item).ToArray();
            if (elsewhere.Length > 0)
            {
                issues.Add(new(DependencyIssueKind.CategoryMismatch, DependencyIssueSeverity.Warning, edge, channel.Tag,
                    string.Join(", ", elsewhere.Select(Category))));
                continue;
            }
            issues.Add(new(DependencyIssueKind.DanglingRead, DependencyIssueSeverity.Warning, edge, channel.Tag, Category(channel.Category)));
            var similar = publications.Select(item => item.Channel.Tag).Distinct(StringComparer.Ordinal)
                .Where(tag => Similar(tag, channel.Tag)).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
            if (similar.Length > 0)
                issues.Add(new(DependencyIssueKind.SimilarName, DependencyIssueSeverity.Warning, edge, channel.Tag, string.Join(", ", similar)));
        }
        issues.AddRange(Loops(graph));
        return issues;
    }

    public static string Category(DependencyChannelCategory category) => category.ToString().ToLowerInvariant();

    /// <summary>Two names that differ only in case, or by one inserted, removed or changed character.</summary>
    public static bool Similar(string left, string right)
    {
        if (string.Equals(left, right, StringComparison.Ordinal)) return false;
        if (string.Equals(left, right, StringComparison.OrdinalIgnoreCase)) return true;
        if (Math.Abs(left.Length - right.Length) > 1) return false;
        var (i, j, edits) = (0, 0, 0);
        while (i < left.Length && j < right.Length)
        {
            if (left[i] == right[j]) { i++; j++; continue; }
            if (++edits > 1) return false;
            if (left.Length > right.Length) i++;
            else if (right.Length > left.Length) j++;
            else { i++; j++; }
        }
        return edits + (left.Length - i) + (right.Length - j) <= 1;
    }

    // §5: a channel loop between effects (A reads what B publishes and B reads what A publishes) is information:
    // every cross-effect read sees the previous frame (§6). One issue per reading edge that closes a loop.
    private static IEnumerable<DependencyIssue> Loops(DependencyGraph graph)
    {
        var publishers = graph.Publications().ToArray();
        // effect → effects whose publications it reads
        var reads = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);
        var via = new Dictionary<(string, string), DependencyEdge>();
        foreach (var edge in graph.Edges.Where(edge => edge.Kind == DependencyEdgeKind.Read))
        {
            if (graph.Find(edge.To) is not { } channel || channel.Category is DependencyChannelCategory.Game or DependencyChannelCategory.Points) continue;
            foreach (var (publish, published) in publishers)
            {
                if (publish.From == edge.From || published.Category != channel.Category ||
                    !LiberaTag.Matches(published.Tag, channel.Tag)) continue;
                if (!reads.TryGetValue(edge.From, out var set)) reads[edge.From] = set = new(StringComparer.Ordinal);
                if (set.Add(publish.From)) via[(edge.From, publish.From)] = edge;
            }
        }
        var reported = new HashSet<(string, string)>();
        foreach (var (reader, sources) in reads.OrderBy(item => item.Key, StringComparer.Ordinal))
            foreach (var source in sources.OrderBy(item => item, StringComparer.Ordinal))
            {
                if (!Reaches(reads, source, reader)) continue;
                var pair = string.CompareOrdinal(reader, source) < 0 ? (reader, source) : (source, reader);
                if (!reported.Add(pair)) continue;
                var edge = via[(reader, source)];
                yield return new(DependencyIssueKind.Loop, DependencyIssueSeverity.Info, edge,
                    graph.Find(edge.To)?.Tag ?? "", graph.Find(source)?.Name ?? source);
            }
    }

    private static bool Reaches(Dictionary<string, HashSet<string>> reads, string from, string target)
    {
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var stack = new Stack<string>([from]);
        while (stack.Count > 0)
        {
            var current = stack.Pop();
            if (current == target) return true;
            if (!seen.Add(current) || !reads.TryGetValue(current, out var next)) continue;
            foreach (var item in next) stack.Push(item);
        }
        return false;
    }
}
