using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Project;

/// <summary>
/// #117: "Export Archive" gathers a project and what it depends on into one folder, so it can be opened years later
/// on another machine: the project file, its group assets (groups/*.lfxgroup), the definition files of its custom
/// nodes (nodes/*.json; point a team profile's node folder there), and archive.json with the dependency list and what
/// could not be collected. Engine assets stay in the engine project; their paths are listed.
/// </summary>
public static class ProjectArchive
{
    public const string ManifestName = "archive.json";
    private static readonly JsonSerializerOptions Options = new() { WriteIndented = true };

    public sealed record Manifest(int Version, string Project, ProjectDependencies Dependencies,
        IReadOnlyList<string> Files, IReadOnlyList<string> NotCollected);

    public static Manifest Export(string folder, string projectFileName, byte[] projectBytes, ProjectDependencies dependencies,
        Func<Guid, GroupAsset?> loadGroup)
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
        foreach (var group in dependencies.Groups)
        {
            var asset = loadGroup(group.Id);
            if (asset is null) { missing.Add($"group {group.Id:D} (revision {group.Revision})"); continue; }
            Write(Path.Combine("groups", $"{group.Id:D}{GroupAssetLibrary.FileExtension}"), GroupAssetLibrary.SerializeAsset(asset));
        }
        foreach (var node in dependencies.CustomNodes)
        {
            var source = GraphNodeDefinition.TryFind(node.Kind, out var definition) && !UnknownNodes.IsUnknown(definition!)
                ? definition!.SourceFile : null;
            if (source is null || !File.Exists(source)) { missing.Add($"custom node {node.QualifiedName}"); continue; }
            Write(Path.Combine("nodes", Path.GetFileName(source)), File.ReadAllBytes(source));
        }
        missing.AddRange(dependencies.EngineAssets.Select(asset => $"engine asset {asset.Engine}: {asset.Path} (stays in the engine project)"));
        var manifest = new Manifest(1, projectFileName, dependencies, files, missing);
        Write(ManifestName, JsonSerializer.SerializeToUtf8Bytes(manifest, Options));
        return manifest;
    }

    /// <summary>Reads an archive's manifest, or null when the folder is not an archive.</summary>
    public static Manifest? Read(string folder)
    {
        var path = Path.Combine(folder, ManifestName);
        if (!File.Exists(path)) return null;
        return JsonSerializer.Deserialize<Manifest>(File.ReadAllBytes(path));
    }
}
