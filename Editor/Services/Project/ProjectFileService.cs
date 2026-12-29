using LiberaFx.Converter.Language;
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

    /// <remarks>What is saved is taken at once, on the thread of the caller; the text is made and checked beside it, so an effect of any size does not
    /// hold the window. Edits meanwhile are not in the file and count as changes since this save.</remarks>
    /// <param name="targetPath">#184: the file being written, when known. Effect node paths are relative to the
    /// project's folder, so saving to another folder (or an unsaved project for the first time) rewrites them.</param>
    /// <param name="withHistory">#466: false leaves the undo history out, also where the settings save it.</param>
    public async Task<SavedLiberaFxProject> SaveAsync(Stream stream, GraphWorkspaceViewModel workspace, string? targetPath = null, bool withHistory = true)
    {
        ArgumentNullException.ThrowIfNull(stream);
        ArgumentNullException.ThrowIfNull(workspace);

        // #141: a saved asset always has an identity; the packages exported from it carry the same one.
        workspace.AssetId ??= Guid.NewGuid();
        var graph = workspace.CreateSnapshot();
        var history = workspace.History.CreateSnapshot(forSaving: true);
        var written = withHistory && UndoHistoryPreferences.EffectiveMaximumSavedEntries != UndoHistoryPreferences.SaveNone;
        graph = graph with { Lines = workspace.Lines };
        var (from, needed) = (workspace.ProjectFilePath, workspace.SavedDependencies);
        var (bytes, saved, names) = await Task.Run(() => Write(graph, history, written, from, targetPath, needed)).ConfigureAwait(false);
        await stream.WriteAsync(bytes).ConfigureAwait(false);
        workspace.Lines = names;
        return saved;
    }

    private static (byte[] Bytes, SavedLiberaFxProject Saved, EffectLines Lines) Write(GraphSnapshot graph, UndoRedoHistorySnapshot history, bool written, string? from, string? targetPath,
        ProjectDependencies? needed)
    {
        // #184: an Effect node saves only its reference and its interface; its content stays in its own file.
        var snapshot = EffectNodeAssets.StripCopies(graph);
        if (targetPath is not null)
        {
            // The history too (#353): a project whose graph is not its history's current state is refused when it opens.
            snapshot = EffectNodeAssets.RebaseLinks(snapshot, from, targetPath);
            if (!EffectNodeAssets.SameFolder(from, targetPath))
                history = history.Rewrite(state => EffectNodeAssets.RebaseLinks(state, from, targetPath), EffectNodeSchema.ParameterId);
        }
        GraphValidator.ValidateDocument(snapshot);
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        // Refused before anything is written: what the text cannot say stays in the last good file.
        var bytes = ProjectDocumentWriter.Project(snapshot, written ? history.Pack() : null,
            ProjectDependencyCollector.Collect(snapshot, needed), out var lines);
        return (bytes, new(snapshot, history) { HistoryWritten = written }, lines);
    }

    /// <remarks>Read beside the thread of the caller, as <see cref="SaveAsync"/> writes.</remarks>
    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream, bool withHistory = true) => Task.Run(() => ProjectDocumentReader.LoadAsync(stream, withHistory));
}
