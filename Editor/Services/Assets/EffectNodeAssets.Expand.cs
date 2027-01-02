using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Assets;

// #184: an Effect node references its file; the project saves only the node's interface (its pins). Expand builds the
// child graph from the file, StripCopies turns it back into the interface for saving and for the undo history, and
// RequireExpanded stops a build whose file could not be found. See docs/design/effect-node.md.
public static partial class EffectNodeAssets
{
    /// <summary>The effect files read during one expansion (each file is read and expanded once). Chains of files that
    /// play each other are refused, as is nesting deeper than <see cref="MaxDepth"/>.</summary>
    public sealed class EffectFiles
    {
        private readonly Dictionary<string, LoadedEffect> _loaded = new(StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, Dictionary<Guid, string>> _assetIds = new(StringComparer.OrdinalIgnoreCase);

        /// <param name="chain">The files that play this one, outermost first (the parent project when it has a file).</param>
        public LoadedEffect Get(string fullPath, IReadOnlyList<string> chain)
        {
            fullPath = Path.GetFullPath(fullPath);
            if (chain.Contains(fullPath, StringComparer.OrdinalIgnoreCase))
                throw CycleError(
                    $"Effect '{Path.GetFileNameWithoutExtension(fullPath)}' plays itself through its Effect nodes (an effect cannot contain itself).");
            if (chain.Count > MaxDepth)
                throw new InvalidDataException($"Effect nodes nest more than {MaxDepth} deep at '{Path.GetFileNameWithoutExtension(fullPath)}'.");
            if (_loaded.TryGetValue(fullPath, out var cached)) return cached;
            byte[] bytes;
            try { bytes = File.ReadAllBytes(fullPath); }
            catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException)
            {
                throw new InvalidDataException($"Effect file '{fullPath}' was not found.", exception);
            }
            // Off the caller's synchronization context (the UI thread), so the blocking wait cannot deadlock.
            var root = Task.Run(async () =>
            {
                using var stream = new MemoryStream(bytes);
                return (await ProjectDocumentReader.LoadAsync(stream, withHistory: false)).Graph;
            }).GetAwaiter().GetResult();
            var expanded = Expand(root, fullPath, root.AssetId, this, [.. chain, fullPath], out var notes);
            var loaded = new LoadedEffect(fullPath, expanded, Hash(bytes, expanded), notes);
            _loaded[fullPath] = loaded;
            return loaded;
        }

        /// <summary>The effect file under <paramref name="directory"/> (and 3 levels of subfolders) whose asset id is
        /// <paramref name="assetId"/>: where a moved or renamed file is found again.</summary>
        public string? FindByAssetId(Guid assetId, string? directory)
        {
            if (assetId == Guid.Empty || directory is null || !Directory.Exists(directory)) return null;
            if (!_assetIds.TryGetValue(directory, out var ids))
            {
                ids = [];
                try
                {
                    foreach (var file in Directory.EnumerateFiles(directory, "*.lfxproj", new EnumerationOptions
                             {
                                 RecurseSubdirectories = true, MaxRecursionDepth = 3, IgnoreInaccessible = true,
                                 AttributesToSkip = FileAttributes.ReparsePoint | FileAttributes.Hidden
                             }).Take(500))
                        if (ReadAssetId(file) is { } id) ids.TryAdd(id, Path.GetFullPath(file));
                }
                catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { }
                _assetIds[directory] = ids;
            }
            return ids.GetValueOrDefault(assetId);
        }
    }

    /// <summary>Builds (or rebuilds) the child graph of every Effect node in <paramref name="graph"/> from its file.
    /// A node whose file was moved is found again by its asset id (its path is updated). A node whose file is missing or
    /// cannot be read keeps only its interface (pins and wires stay) and is listed in <paramref name="notes"/>; building
    /// such a project fails (RequireExpanded). A file that plays the parent is an error.</summary>
    /// <param name="force">Rebuild every node from its file, also when its revision did not change.</param>
    public static GraphSnapshot Expand(GraphSnapshot graph, string? parentPath, Guid? parentAssetId,
        EffectFiles files, out IReadOnlyList<string> notes, bool force = false) =>
        Expand(graph, parentPath, parentAssetId, files,
            parentPath is null ? [] : [Path.GetFullPath(parentPath)], out notes, force);

    private static GraphSnapshot Expand(GraphSnapshot graph, string? parentPath, Guid? parentAssetId, EffectFiles files,
        IReadOnlyList<string> chain, out IReadOnlyList<string> notes, bool force = false)
    {
        var directory = parentPath is null ? null : Path.GetDirectoryName(Path.GetFullPath(parentPath));
        var messages = new List<string>();
        GraphSnapshot Visit(GraphSnapshot scope)
        {
            var nodes = scope.Nodes.ToList();
            IReadOnlyList<GraphConnectionSnapshot> edges = scope.Connections;
            var changed = false;
            for (var index = 0; index < nodes.Count; index++)
            {
                var node = nodes[index];
                if (EffectNodeSchema.TryRead(node) is { } link)
                {
                    var full = ResolvePath(link.Path, directory);
                    if (!File.Exists(full) && files.FindByAssetId(link.AssetId, directory) is { } moved)
                    {
                        messages.Add($"Effect node '{node.Name}': '{link.Path}' moved to '{LinkPath(moved, directory)}'.");
                        full = moved;
                        link = link with { Path = LinkPath(moved, directory) };
                    }
                    LoadedEffect effect;
                    try { effect = files.Get(full, chain); }
                    catch (Exception exception) when (exception is InvalidDataException or IOException or UnauthorizedAccessException or JsonException)
                    {
                        if (IsCycleError(exception)) throw;
                        messages.Add($"Effect node '{node.Name}': {exception.Message}");
                        if (link.IsExpanded || link.Path != EffectNodeSchema.Read(node)!.Path)
                        {
                            nodes[index] = Interface(EffectNodeSchema.WithLink(node, link with { Revision = null }));
                            changed = true;
                        }
                        continue;
                    }
                    foreach (var note in effect.Notes ?? []) messages.Add($"Effect node '{node.Name}': {note}");
                    if (!force && link.Revision == effect.Revision) continue;
                    var updated = Refresh(node, link, effect, parentPath, parentAssetId);
                    edges = RemapConnections(node, updated, edges, out var dropped);
                    if (dropped.Count > 0)
                        messages.Add($"Effect node '{node.Name}': its file no longer has {string.Join(", ", dropped.Select(name => $"'{name}'"))}; those wires were removed.");
                    nodes[index] = updated;
                    changed = true;
                }
                else if (node.ChildGraph is { } child)
                {
                    var visited = Visit(child);
                    if (!ReferenceEquals(visited, child)) { nodes[index] = node with { ChildGraph = visited }; changed = true; }
                }
            }
            return changed ? scope with { Nodes = nodes.AsReadOnly(), Connections = edges.ToArray() } : scope;
        }
        var result = Visit(graph);
        notes = messages;
        return result;
    }

    /// <summary>The graph as a project saves it: every Effect node holds only its interface (the Spawn Inputs and
    /// Outputs its pins come from), not the content of its file.</summary>
    public static GraphSnapshot StripCopies(GraphSnapshot graph)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (EffectNodeSchema.IsEffect(node))
            {
                var stripped = Interface(node);
                if (!ReferenceEquals(stripped, node)) changed = true;
                return stripped;
            }
            if (node.ChildGraph is not { } child) return node;
            var inner = StripCopies(child);
            if (ReferenceEquals(inner, child)) return node;
            changed = true;
            return node with { ChildGraph = inner };
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    /// <summary>An Effect node reduced to its interface: its child graph keeps only the Spawn Inputs and Outputs (and
    /// the Matrix input) with their ids, names and types, so its pins and wires survive saving and a missing file.</summary>
    public static GraphNodeSnapshot Interface(GraphNodeSnapshot node)
    {
        if (EffectNodeSchema.Read(node) is not { } link || node.ChildGraph is not { } child) return node;
        var boundary = child.Nodes.Where(item => SpawnableGroupSchema.IsInput(item.Kind) || SpawnableGroupSchema.IsSignalInput(item.Kind) ||
            SpawnableGroupSchema.IsOutput(item.Kind) || SpawnableGroupSchema.IsSignalOutput(item.Kind)).ToArray();
        static bool Derived(NodeParameterSnapshot item) =>
            item.Id == DrawOrder.ScopeGroupsParameterId || item.Id == DrawLevels.ScopeParameterId;
        var parameters = node.Parameters?.Any(Derived) == true
            ? node.Parameters.Where(item => !Derived(item)).ToArray() : node.Parameters;
        if (!link.IsExpanded && boundary.Length == child.Nodes.Count && child.Connections.Count == 0 &&
            ReferenceEquals(parameters, node.Parameters))
            return node;
        var stripped = node with
        {
            ChildGraph = new GraphSnapshot(boundary, []),
            Parameters = parameters
        };
        return EffectNodeSchema.WithLink(stripped, link with { Revision = null });
    }

    private static string? FolderOf(string? project) => project is null ? null : Path.GetDirectoryName(Path.GetFullPath(project));

    /// <summary>The two project files are in one folder (or both were never saved), so no Effect node path changes between them.</summary>
    public static bool SameFolder(string? fromProject, string? toProject) =>
        string.Equals(FolderOf(fromProject), FolderOf(toProject), StringComparison.OrdinalIgnoreCase);

    /// <summary>The graph with every Effect node path rewritten from <paramref name="fromProject"/>'s folder to
    /// <paramref name="toProject"/>'s (both project files; null = never saved, where paths are absolute). The
    /// clipboard carries absolute paths, so nodes pasted into a project in another folder still find their files.</summary>
    public static GraphSnapshot RebaseLinks(GraphSnapshot graph, string? fromProject, string? toProject)
    {
        if (SameFolder(fromProject, toProject)) return graph;
        var (from, to) = (FolderOf(fromProject), FolderOf(toProject));
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (EffectNodeSchema.TryRead(node) is { } link)
            {
                var path = LinkPath(ResolvePath(link.Path, from), to);
                if (path == link.Path) return node;
                changed = true;
                return EffectNodeSchema.WithLink(node, link with { Path = path });
            }
            if (node.ChildGraph is not { } child) return node;
            var inner = RebaseLinks(child, fromProject, toProject);
            if (ReferenceEquals(inner, child)) return node;
            changed = true;
            return node with { ChildGraph = inner };
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    /// <summary>Refuses a graph with an Effect node whose file could not be expanded (missing or unreadable): a build
    /// never plays a stale or empty copy.</summary>
    public static void RequireExpanded(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (EffectNodeSchema.Read(node) is { } link && !link.IsExpanded)
                throw new InvalidDataException(
                    $"Effect node '{node.Name}': its effect file '{link.Path}' was not found or could not be read, so the effect cannot be built. Restore the file, or remove the node.");
            if (node.ChildGraph is { } child) RequireExpanded(child);
        }
    }

    // An effect that plays the effect it is placed in (directly or through its own Effect nodes): always an error, never
    // a note like a missing file.
    internal static InvalidDataException CycleError(string message)
    {
        var error = new InvalidDataException(message);
        error.Data["LiberaFx.EffectCycle"] = true;
        return error;
    }

    private static bool IsCycleError(Exception exception) => exception.Data.Contains("LiberaFx.EffectCycle");

    private static string Hash(byte[] bytes, GraphSnapshot expanded)
    {
        var nested = new StringBuilder();
        void Collect(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (EffectNodeSchema.TryRead(node) is { } link) nested.Append(link.Revision ?? "missing").Append('|');
                else if (node.ChildGraph is { } child) Collect(child);
            }
        }
        Collect(expanded);
        if (nested.Length == 0) return Revision(bytes);
        var tail = Encoding.UTF8.GetBytes(nested.ToString());
        return Convert.ToHexString(SHA256.HashData([.. bytes, .. tail]).AsSpan(0, 16));
    }

    private static Guid? ReadAssetId(string file)
    {
        try
        {
            using var stream = File.OpenRead(file);
            using var document = JsonDocument.Parse(stream);
            foreach (var property in document.RootElement.EnumerateObject())
                if (property.NameEquals("AssetId") || property.Name.Equals("assetId", StringComparison.OrdinalIgnoreCase))
                    return property.Value.ValueKind == JsonValueKind.String && Guid.TryParse(property.Value.GetString(), out var id) ? id : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException) { }
        return null;
    }
}
