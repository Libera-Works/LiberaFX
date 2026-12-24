using LiberaFx.Services.Procedural;

namespace LiberaFx.Models.Graph;

/// <summary>What one checked renderer leaves out of an effect. <paramref name="Names"/>: the first nodes, by name.</summary>
public sealed record RendererReportLine(TargetRendererChoice Renderer, int Count, bool Stops, IReadOnlyList<string> Names)
{
    /// <summary>The texts of the editor's NotDrawn.Report* keys in English, for the command line, which has no translations.</summary>
    internal const string One = "{0}: 1 node is not drawn ({1}).", Many = "{0}: {1} nodes are not drawn ({2}).", StopsText = "The whole effect does not start.";

    public string NameList => string.Join(", ", Names) + (Count > Names.Count ? ", …" : "");

    public string English => (Count == 1 ? string.Format(One, Renderer.Name, NameList) : string.Format(Many, Renderer.Name, Count, NameList)) + (Stops ? " " + StopsText : "");
}

/// <summary>#391 (docs/design/target-renderers.md §9): one line per checked renderer that does not draw the whole effect, for the log, the export and the command line.</summary>
public static class RendererReport
{
    private const int NamedNodes = 3;

    /// <summary>Empty when every checked renderer draws everything, or none is checked. It asks Core about every texture first, which can take a while.</summary>
    public static IReadOnlyList<RendererReportLine> Of(GraphSnapshot root)
    {
        if (Found(root) is not { } found) return [];
        var lines = new List<RendererReportLine>();
        for (var i = 0; i < found.Judge.Renderers.Count; i++)
        {
            var missing = found.Nodes.Where(node => !(node.Verdict.Missing >> i).IsEven).ToArray();
            if (missing.Length == 0) continue;
            lines.Add(new(found.Judge.Renderers[i], missing.Length, missing.Any(node => !(node.Verdict.Stops >> i).IsEven),
                [.. missing.Select(node => node.Node.Name).Distinct(StringComparer.Ordinal).Take(NamedNodes)]));
        }
        return lines;
    }

    /// <summary>The nodes themselves, with who judged them. Null when no renderer of the effect's engines is checked.</summary>
    public static (RendererJudge Judge, IReadOnlyList<NotDrawnNode> Nodes)? Found(GraphSnapshot root)
    {
        if (RendererJudge.For(EngineTargets.Effective(root)) is not { } judge) return null;
        TextureMotion.CheckAll(root);
        return (judge, [.. judge.Found(root, [], RendererNeedsScope.Of(root))]);
    }
}
