using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Project;

/// <summary>
/// #117: "Export Archive" gathers a project and what it depends on into one folder, so it can be opened years later
/// on another machine: the project file, its group assets as a group library (groups/, with the older revisions the
/// project or its groups still link to under groups/.versions/, and the project file with the render target slots and
/// shared names, #216; point a team profile's group folder there), the
/// definition files of its custom nodes (nodes/*.json; point a team profile's node folder there), and archive.json
/// with the dependency list and what could not be collected. Engine assets stay in the engine project; their paths
/// are listed.
/// </summary>
public static class ProjectArchive
{
    public const string ManifestName = "archive.json";
    private static readonly JsonSerializerOptions Options = new() { WriteIndented = true };

    public sealed record Manifest(int Version, string Project, ProjectDependencies Dependencies,
        IReadOnlyList<string> Files, IReadOnlyList<string> NotCollected);

    /// <param name="loadGroup">The current revision of a group asset, or null when it is not available.</param>
    /// <param name="loadRevision">An older revision of a group asset, or null when it is not available.</param>
    /// <param name="graph">The project's graph: the group revisions it links to (the dependency list keeps one each).</param>
    /// <param name="projectSettings">#216: the team project's file (render target slots, shared names), or null.</param>
    public static Manifest Export(string folder, string projectFileName, byte[] projectBytes, ProjectDependencies dependencies,
        Func<Guid, GroupAsset?> loadGroup, Func<Guid, long, GroupAsset?>? loadRevision = null, GraphSnapshot? graph = null,
        byte[]? projectSettings = null)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(folder);
        if (!Path.IsPathFullyQualified(folder)) throw new ArgumentException("Choose a full folder path.", nameof(folder));
        projectFileName = Path.GetFileName(projectFileName);
        if (!projectFileName.EndsWith(ProjectFileService.FileExtension, StringComparison.OrdinalIgnoreCase))
            projectFileName += ProjectFileService.FileExtension;
        Directory.CreateDirectory(folder);
        if (Directory.EnumerateFileSystemEntries(folder).Any())
            throw new IOException("Choose an empty folder for the archive.");
        var files = new List<string>();
        var missing = new List<string>();
        void Write(string relative, byte[] bytes)
        {
            var path = Path.Combine(folder, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllBytes(path, bytes);
            files.Add(relative.Replace('\\', '/'));
        }
        Write(projectFileName, projectBytes);
        WriteGroups(dependencies, graph, loadGroup, loadRevision, Write, missing);
        if (projectSettings is not null) Write(Path.Combine("groups", Settings.ProjectSettingsFile.FileName), projectSettings);
        // #145: one file a definition; two definitions whose files share a name both keep theirs (the later one gets
        // its type id in the name). The node folder loads every *.json, whatever its name.
        var nodeFiles = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var node in dependencies.CustomNodes)
        {
            var source = GraphNodeDefinition.TryFind(node.Kind, out var definition) && !UnknownNodes.IsUnknown(definition!)
                && definition!.NodePack is null ? definition.SourceFile : null; // one file of a pack is no pack
            if (source is null || !File.Exists(source)) { missing.Add($"custom node {node.QualifiedName}{(definition?.NodePack is { } pack ? $" (of the node pack '{pack}': copy the pack's folder into nodes)" : "")}"); continue; }
            source = Path.GetFullPath(source);
            if (nodeFiles.ContainsValue(source)) continue;
            var name = Path.GetFileName(source);
            if (nodeFiles.ContainsKey(name))
                name = $"{Path.GetFileNameWithoutExtension(source)}.{definition!.TypeId:N}{Path.GetExtension(source)}";
            if (!nodeFiles.TryAdd(name, source))
            {
                missing.Add($"custom node {node.QualifiedName} (its definition file name {name} is taken)");
                continue;
            }
            Write(Path.Combine("nodes", name), File.ReadAllBytes(source));
        }
        missing.AddRange(dependencies.EngineAssets.Select(asset => $"engine asset {asset.Engine}: {asset.Path} (stays in the engine project)"));
        var manifest = new Manifest(1, projectFileName, dependencies, files, missing);
        Write(ManifestName, JsonSerializer.SerializeToUtf8Bytes(manifest, Options));
        return manifest;
    }

    // Group assets in the group library layout (GroupAssetLibrary): groups/<id>.lfxgroup is the current revision and
    // groups/.versions/<id>/<revision>.lfxgroup each older revision something links to. Compiling a linked group reads
    // the current revision and maps its boundary through the revision the link was saved with, so both are needed.
    // Links inside the collected groups are followed too.
    private static void WriteGroups(ProjectDependencies dependencies, GraphSnapshot? graph,
        Func<Guid, GroupAsset?> loadGroup, Func<Guid, long, GroupAsset?>? loadRevision,
        Action<string, byte[]> write, List<string> missing)
    {
        var pending = new Queue<(Guid Id, long Revision)>(dependencies.Groups.Select(group => (group.Id, group.Revision)));
        if (graph is not null) Links(graph, pending);
        var seen = new HashSet<(Guid, long)>();
        var current = new Dictionary<Guid, GroupAsset?>();
        while (pending.TryDequeue(out var link))
        {
            if (!seen.Add(link)) continue;
            var (id, revision) = link;
            // Standard groups ship with the editor (and an archived copy would conflict with the installed one).
            if (StandardGroupAssetLibrary.IsRegisteredId(id))
            {
                missing.Add($"standard group {id:D} revision {revision} (ships with the editor)");
                continue;
            }
            if (!current.TryGetValue(id, out var latest))
            {
                latest = current[id] = loadGroup(id);
                if (latest is not null)
                {
                    write(Path.Combine("groups", $"{id:N}{GroupAssetLibrary.FileExtension}"), GroupAssetLibrary.SerializeAsset(latest));
                    Links(latest.Graph, pending);
                }
            }
            if (latest is null) { missing.Add($"group {id:D} (revision {revision})"); continue; }
            if (revision == latest.Revision) continue;
            var older = revision < latest.Revision ? loadRevision?.Invoke(id, revision) : null;
            if (older is null || older.Id != id || older.Revision != revision)
            {
                missing.Add($"group {id:D} revision {revision} (the library has revision {latest.Revision})");
                continue;
            }
            write(Path.Combine("groups", ".versions", id.ToString("N"), $"{revision}{GroupAssetLibrary.FileExtension}"),
                GroupAssetLibrary.SerializeAsset(older));
            Links(older.Graph, pending);
        }
    }

    private static void Links(GraphSnapshot graph, Queue<(Guid Id, long Revision)> pending)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.GroupAsset is { } link) pending.Enqueue((link.Id, link.Revision));
            if (node.ChildGraph is { } child) Links(child, pending);
        }
    }

    /// <summary>Reads an archive's manifest, or null when the folder is not an archive.</summary>
    public static Manifest? Read(string folder)
    {
        var path = Path.Combine(folder, ManifestName);
        if (!File.Exists(path)) return null;
        return JsonSerializer.Deserialize<Manifest>(File.ReadAllBytes(path));
    }
}
