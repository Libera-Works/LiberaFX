using Avalonia.Platform.Storage;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

public sealed partial class MainViewModel
{
    /// <summary>#117: File → Export Archive: the project, its groups and custom node definitions in one empty folder.</summary>
    public async Task ExportArchiveAsync()
    {
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        try
        {
            var folders = await _storageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("Messages.ExportArchiveTitle"),
                AllowMultiple = false
            });
            var folder = folders.FirstOrDefault()?.TryGetLocalPath();
            if (string.IsNullOrWhiteSpace(folder)) return;
            var manifest = await ExportArchiveAsync(document.Workspace, folder,
                Path.GetFileNameWithoutExtension(document.FileName ?? "Project"));
            SetFileStatus("Messages.ArchiveExported", folder, manifest.Files.Count, manifest.NotCollected.Count);
            foreach (var item in manifest.NotCollected) Log.Add("Project", LocalizationService.Shared.Get("Messages.ArchiveNotCollected", item));
        }
        catch (Exception ex) when (IsFileOperationException(ex))
        {
            SetFileStatus("Messages.ArchiveExportFailed", ex.Message);
        }
    }

    /// <summary>Writes the archive for <paramref name="workspace"/> into <paramref name="folder"/> (also used by tests and MCP).</summary>
    /// <remarks>Awaited, never blocked on: the save and the reload may continue on the UI thread.</remarks>
    public async Task<ProjectArchive.Manifest> ExportArchiveAsync(Graph.GraphWorkspaceViewModel workspace, string folder, string projectName)
    {
        using var stream = new MemoryStream();
        await _projectFiles.SaveAsync(stream, workspace);
        var bytes = stream.ToArray();
        var loaded = await ProjectDocumentReader.LoadAsync(new MemoryStream(bytes));
        static GroupAsset? Optional(Func<GroupAsset> load)
        {
            try { return load(); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException or UnauthorizedAccessException or InvalidOperationException or ArgumentException) { return null; }
        }
        return ProjectArchive.Export(folder, projectName, bytes, loaded.Dependencies!,
            id => Optional(() => GroupAssets.Load(id)),
            (id, revision) => Optional(() => GroupAssets.LoadRevision(id, revision)),
            loaded.Graph);
    }
}
