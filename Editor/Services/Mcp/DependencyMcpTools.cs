using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Dependencies;
using LiberaFx.Services.Dependencies;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #203 (docs/design/dependency-graph.md): questions about the project dependency graph. Read only.
[McpServerToolType]
public sealed class DependencyMcpTools
{
    [McpServerTool(Name = "libera_dependencies", ReadOnly = true, OpenWorld = false)]
    [Description("Ask what depends on what in the project (effects, groups, resources and channel tags, unopened files included). query: depends_on, depended_by, impact (what a delete or rename breaks), checks (reads that nothing publishes, near-miss tags, loops) or vertices. key defaults to the active effect. incomplete=true: an empty answer does not mean that nothing depends on it. In the help: the forms of a key (effect:, group:, resource:, channel:<category>:<tag>) and the kinds of edges.")]
    [McpToolHelp("Ask the project dependency graph (every effect in the folders of the open effects and the group library, unopened files included; open documents count as edited). Vertices are keyed by identity: effect:<assetId> (effect-path:<file> before an identity exists), group:<id>, resource:<id>, channel:<category>:<tag> (categories particles, fields, fluids, game). Edges: reference (hard: an Effect node, an asset; copy: a Group instance), read (soft: a Collect node reads a channel), publish (soft: an effect publishes a channel; its tags are the effect's tags and the node's). query: depends_on (the vertex's own edges; a read lists the effects it gets data from), depended_by (who references it; for an effect also who reads what it publishes), impact (everything that needs it, directly or through others: what a delete or rename breaks), checks (reads nothing publishes, a tag published only in another category, near-miss tag names, read loops between effects: loops are information because each effect reads the other's previous frame), vertices (every vertex). key defaults to the active effect. incomplete=true means a file could not be read or a limit was reached (256 files, 16 MiB each, 64 MiB in all): then an empty answer does not mean nothing depends on it.")]
    public static async Task<string> Query(MainViewModel documents,
        [Description("depends_on (default), depended_by, impact, checks or vertices.")] string query = "depends_on",
        [Description("A vertex key as listed (effect:..., channel:fields:Wind, ...). Default: the active effect.")] string? key = null,
        [Description("Rebuild the graph from disk and the open documents first (default true).")] bool refresh = true)
    {
        if (query is not ("depends_on" or "depended_by" or "impact" or "checks" or "vertices"))
            throw new McpException("query must be depends_on, depended_by, impact, checks or vertices.");
        if (refresh) await await ChatMcpExecution.InvokeAsync(() => documents.RefreshDependenciesAsync());
        var active = await ChatMcpExecution.InvokeAsync(() => documents.ActiveDocument is { } document
            ? EffectDependencies.EffectVertex(document.Workspace.AssetId, document.Workspace.ProjectFilePath,
                Path.GetFileNameWithoutExtension(document.FileName)).Key
            : null);
        var service = ProjectDependencyService.Shared;
        var graph = service.Graph;
        var target = key ?? active;
        if (query is not ("checks" or "vertices") && (target is null || graph.Find(target) is null))
            throw new McpException(target is null ? "No active effect: pass key." : $"Unknown vertex '{target}'. Use query=vertices.");
        object result = query switch
        {
            "depends_on" => DependencyQueries.DependsOn(graph, target!).Select(Row),
            "depended_by" => DependencyQueries.DependedBy(graph, target!).Select(Row),
            "impact" => graph.Impact(target!).Select(Vertex),
            "checks" => service.Issues.Where(issue => key is null || issue.Edge.From == key).Select(issue => new
            {
                kind = issue.Kind.ToString(), severity = issue.Severity.ToString().ToLowerInvariant(),
                effect = issue.Edge.From, nodeId = issue.Edge.NodeId, scope = issue.Edge.Scope ?? [],
                node = issue.Edge.NodeName, tag = issue.Tag, detail = issue.Detail, message = DependencyText.Describe(issue)
            }),
            _ => graph.Vertices.OrderBy(vertex => vertex.Key, StringComparer.Ordinal).Select(Vertex)
        };
        return JsonSerializer.Serialize(new
        {
            key = target, roots = service.Roots, incomplete = graph.Incomplete, unread = graph.Unread, result
        });
    }

    private static object Vertex(DependencyVertex vertex) => new
    {
        key = vertex.Key, kind = vertex.Kind.ToString().ToLowerInvariant(), name = vertex.Name, path = vertex.Path,
        tag = vertex.Tag.Length == 0 ? null : vertex.Tag
    };

    private static object Row(DependencyRow row) => new
    {
        edge = row.Edge.Kind.ToString().ToLowerInvariant(), strength = row.Edge.Strength.ToString().ToLowerInvariant(),
        other = Vertex(row.Other), nodeId = row.Edge.NodeId, scope = row.Edge.Scope ?? [], node = row.Edge.NodeName,
        through = row.Through.Select(vertex => vertex.Key)
    };
}
