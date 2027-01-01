using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Dependencies;

/// <summary>An effect the index reads: its root graph, its file (null while unsaved) and a display name.</summary>
public sealed record DependencyDocument(GraphSnapshot Root, string? Path, string Name);

/// <summary>
/// #203 §4: the editor's project dependency graph. Built from the project folders (the folder of every open effect and
/// the group library folder, recursively) and the open documents, whose current state wins over the file on disk.
/// The same limits as the reference index; past one, or when a file cannot be read, the graph says it is incomplete.
/// </summary>
public static class ProjectDependencyIndex
{
    public const int MaximumDocuments = 256;
    public const long MaximumDocumentBytes = 16L * 1024 * 1024;
    public const long MaximumTotalBytes = 64L * 1024 * 1024;

    /// <summary>The graph of the given documents (no disk access).</summary>
    public static DependencyGraph Build(IEnumerable<DependencyDocument> documents, IReadOnlyList<string>? unread = null,
        bool truncated = false)
    {
        var vertices = new List<DependencyVertex>();
        var edges = new List<DependencyEdge>();
        var errors = new List<string>(unread ?? []);
        foreach (var document in documents)
        {
            try
            {
                var list = EffectDependencies.Collect(document.Root, document.Path, document.Name);
                vertices.Add(list.Effect);
                vertices.AddRange(list.Targets);
                edges.AddRange(list.Edges);
                PathsWithoutIdentity(document.Root, list, vertices, edges);
            }
            catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException)
            { errors.Add($"{document.Name}: {exception.Message}"); }
        }
        return new DependencyGraph(vertices, edges, errors, truncated);
    }

    /// <summary>The folders a project's graph covers: each open effect's folder and the group library folder.</summary>
    public static IReadOnlyList<string> Roots(IEnumerable<string?> openPaths, string? groupDirectory)
    {
        var roots = new List<string>();
        void Add(string? folder)
        {
            if (string.IsNullOrWhiteSpace(folder) || !Path.IsPathFullyQualified(folder) || !Directory.Exists(folder)) return;
            var full = Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            // A folder inside one already listed is covered by it (the scan is recursive).
            if (roots.Any(root => Inside(full, root))) return;
            roots.RemoveAll(root => Inside(root, full));
            roots.Add(full);
        }
        foreach (var path in openPaths) Add(path is null ? null : Path.GetDirectoryName(path));
        Add(groupDirectory);
        return roots;
    }

    /// <summary>
    /// Reads every effect under <paramref name="roots"/> and merges <paramref name="open"/> (the open documents' current
    /// state; it replaces the file with the same path or asset id).
    /// </summary>
    public static async Task<DependencyGraph> ScanAsync(IReadOnlyList<string> roots, IReadOnlyList<DependencyDocument> open,
        CancellationToken cancellation = default)
    {
        var documents = new List<DependencyDocument>(open);
        var openPaths = open.Where(item => item.Path is not null)
            .Select(item => AssetReferenceIndex.FileKey(item.Path!)).ToHashSet(StringComparer.Ordinal);
        var openIds = open.Select(item => item.Root.AssetId).OfType<Guid>().Where(id => id != Guid.Empty).ToHashSet();
        var unread = new List<string>();
        var truncated = false;
        var remaining = MaximumTotalBytes;
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var root in roots)
        {
            cancellation.ThrowIfCancellationRequested();
            LocalProjectPage page;
            try { page = LocalProjectCatalog.Read(root, recursive: true, cancellation); }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or ArgumentException)
            { unread.Add($"{root}: {exception.Message}"); continue; }
            truncated |= page.Truncated;
            foreach (var file in page.Assets)
            {
                cancellation.ThrowIfCancellationRequested();
                var key = AssetReferenceIndex.FileKey(file.Path);
                if (!seen.Add(key) || openPaths.Contains(key)) continue;
                if (documents.Count >= MaximumDocuments || file.Bytes > MaximumDocumentBytes || file.Bytes > remaining)
                { truncated = true; continue; }
                try
                {
                    var bytes = await File.ReadAllBytesAsync(file.Path, cancellation);
                    if (bytes.Length > MaximumDocumentBytes || bytes.Length > remaining) { truncated = true; continue; }
                    remaining -= bytes.Length;
                    using var data = new MemoryStream(bytes, writable: false);
                    var project = await ProjectDocumentReader.LoadAsync(data, withHistory: false);
                    if (project.Graph.AssetId is { } id && openIds.Contains(id)) continue;
                    documents.Add(new DependencyDocument(project.Graph, file.Path, file.Name));
                }
                catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or
                                                      System.Text.Json.JsonException or ArgumentException or
                                                      InvalidOperationException or InvalidDataException)
                { unread.Add($"{file.Name}: {exception.Message}"); }
            }
        }
        return Build(documents, unread, truncated);
    }

    // §2: engine slots that hold only a path (typed, picked without a registered project, or an asset of the engine itself), keyed by the path.
    private static void PathsWithoutIdentity(GraphSnapshot root, EffectDependencyList list, List<DependencyVertex> vertices,
        List<DependencyEdge> edges)
    {
        IReadOnlyList<AssetReferenceState> references;
        try { references = MissingAssets.List(root, _ => null); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException)
        { return; } // a malformed slot is reported by the compiler and the missing-asset check
        foreach (var reference in references)
        {
            if (reference.Path.StartsWith("builtin:", StringComparison.Ordinal)) continue;
            foreach (var use in reference.Uses)
            {
                if (list.IdentityNodes.Contains(use.NodeId) || use.Scope.Any(list.EffectNodes.Contains)) continue;
                var key = DependencyKeys.ResourcePath(reference.Path);
                vertices.Add(new DependencyVertex(key, DependencyVertexKind.Resource, reference.Path.Split('/').Last(), Path: reference.Path));
                edges.Add(new DependencyEdge(list.Effect.Key, key, DependencyEdgeKind.Reference, DependencyStrength.Hard,
                    use.NodeId, use.Scope, use.Slot));
            }
        }
    }

    private static bool Inside(string path, string folder) =>
        path.Equals(folder, StringComparison.OrdinalIgnoreCase) ||
        path.StartsWith(folder + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
}
