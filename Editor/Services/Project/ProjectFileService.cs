using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Project;

public sealed class ProjectFileService
{
    public const string FileExtension = ".lfxproj";

    /// <param name="targetPath">#184: the file being written, when known. Effect node paths are relative to the
    /// project's folder, so saving to another folder (or an unsaved project for the first time) rewrites them.</param>
    /// <param name="withHistory">#466: false leaves the undo history out, also where the settings save it.</param>
    public async Task<SavedLiberaFxProject> SaveAsync(Stream stream, GraphWorkspaceViewModel workspace, string? targetPath = null, bool withHistory = true)
    {
        ArgumentNullException.ThrowIfNull(stream);
        ArgumentNullException.ThrowIfNull(workspace);

        // #141: a saved asset always has an identity; the packages exported from it carry the same one.
        workspace.AssetId ??= Guid.NewGuid();
        // #184: an Effect node saves only its reference and its interface; its content stays in its own file.
        var snapshot = EffectNodeAssets.StripCopies(workspace.CreateSnapshot());
        var history = workspace.History.CreateSnapshot(forSaving: true);
        if (targetPath is not null)
        {
            // The history too (#353): a project whose graph is not its history's current state is refused when it opens.
            var from = workspace.ProjectFilePath;
            snapshot = EffectNodeAssets.RebaseLinks(snapshot, from, targetPath);
            if (!EffectNodeAssets.SameFolder(from, targetPath))
                history = history.Rewrite(state => EffectNodeAssets.RebaseLinks(state, from, targetPath), EffectNodeSchema.ParameterId);
        }
        GraphValidator.ValidateDocument(snapshot);
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        var written = withHistory && UndoHistoryPreferences.EffectiveMaximumSavedEntries != UndoHistoryPreferences.SaveNone;
        // Refused before anything is written: what the text cannot say stays in the last good file.
        var bytes = ProjectDocumentWriter.Project(snapshot with { Lines = workspace.Lines }, written ? history.Pack() : null,
            ProjectDependencyCollector.Collect(snapshot, workspace.SavedDependencies), out var lines);
        await stream.WriteAsync(bytes);
        workspace.Lines = lines;
        return new SavedLiberaFxProject(snapshot, history) { HistoryWritten = written };
    }

    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream) => ProjectDocumentReader.LoadAsync(stream);
}
