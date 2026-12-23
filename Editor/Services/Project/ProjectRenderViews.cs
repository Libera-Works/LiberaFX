using System.Collections.Concurrent;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>
/// #125 (docs/design/ui-effects.md): the view names a project uses. A Render View is a tag the project chooses, so the
/// editor offers what is there already: the Render Views of the effect's scopes and the views its Current Camera cards
/// read, in the open effect and in the other effect files of the project.
/// </summary>
public static class ProjectRenderViews
{
    // A file is read again only when it has changed.
    private static readonly ConcurrentDictionary<string, (DateTime Written, long Length, string[] Names)> Read =
        new(StringComparer.OrdinalIgnoreCase);

    /// <summary>Game first, then the names in alphabetical order, each once. An unreadable file is left out.</summary>
    public static IReadOnlyList<string> Names(GraphSnapshot open, IEnumerable<string> otherFiles)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        Add(open, names);
        foreach (var path in otherFiles) names.UnionWith(OfFile(path));
        names.Remove(RenderViews.Game);
        return [RenderViews.Game, .. names.Order(StringComparer.OrdinalIgnoreCase).ThenBy(name => name, StringComparer.Ordinal)];
    }

    private static void Add(GraphSnapshot graph, HashSet<string> names)
    {
        Add(graph.RenderView, names);
        foreach (var node in graph.Nodes)
        {
            if (node.Kind.Value == "CurrentCamera" &&
                node.Parameters?.FirstOrDefault(parameter => parameter.Id == "view")?.Value is { ValueKind: JsonValueKind.String } view)
                Add(view.GetString(), names);
            if (node.ChildGraph is { } child) Add(child, names);
        }
    }

    private static void Add(string? name, HashSet<string> names)
    {
        if (name is not null && RenderViews.IsValid(name)) names.Add(name);
    }

    private static string[] OfFile(string path)
    {
        try
        {
            var file = new FileInfo(path);
            if (Read.TryGetValue(path, out var known) && known.Written == file.LastWriteTimeUtc && known.Length == file.Length)
                return known.Names;
            using var stream = new MemoryStream(File.ReadAllBytes(path)); // in memory: the load then never waits for a thread
            var names = new HashSet<string>(StringComparer.Ordinal);
            Add(ProjectDocumentReader.LoadAsync(stream, withHistory: false).GetAwaiter().GetResult().Graph, names);
            string[] found = [.. names];
            Read[path] = (file.LastWriteTimeUtc, file.Length, found);
            return found;
        }
        catch (Exception exception) when (exception is not OutOfMemoryException) // a broken file only offers no names
        {
            return [];
        }
    }
}
