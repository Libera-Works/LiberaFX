using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Project;

/// <summary>What a project file is written from, as it was at one moment.</summary>
/// <param name="File">The project's file; its Effect node paths are relative to that folder. Null: they are absolute.</param>
/// <param name="SavedEntries">The undo steps that the settings keep.</param>
internal sealed record ProjectContent(GraphSnapshot Graph, UndoRedoHistorySnapshot History, string? File, ProjectDependencies? Dependencies, int SavedEntries)
{
    public static ProjectContent Of(GraphWorkspaceViewModel workspace) => new(workspace.CreateSnapshot() with { Lines = workspace.Lines }, workspace.History.CreateSnapshot(),
        workspace.ProjectFilePath, workspace.SavedDependencies, UndoHistoryPreferences.EffectiveMaximumSavedEntries);

    /// <summary>With the paths of its Effect nodes for a file at <paramref name="target"/>; null makes them absolute.</summary>
    public ProjectContent InFolderOf(string? target) => EffectNodeAssets.SameFolder(File, target) ? this : this with
    {
        Graph = EffectNodeAssets.RebaseLinks(Graph, File, target),
        // The history too (#353): a project whose graph is not its history's current state is refused when it opens.
        History = History.Rewrite(state => EffectNodeAssets.RebaseLinks(state, File, target), EffectNodeSchema.ParameterId),
        File = target
    };
}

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
        var content = ProjectContent.Of(workspace);
        var (bytes, saved, names) = await Task.Run(() => Write(targetPath is null ? content : content.InFolderOf(targetPath), withHistory)).ConfigureAwait(false);
        await stream.WriteAsync(bytes).ConfigureAwait(false);
        workspace.Lines = names;
        return saved;
    }

    /// <summary>The bytes of the project file. For any thread: the content was taken on the UI thread and does not change any more.</summary>
    internal static (byte[] Bytes, SavedLiberaFxProject Project, EffectLines Lines) Write(ProjectContent content, bool withHistory = true)
    {
        // #184: an Effect node saves only its reference and its interface; its content stays in its own file.
        var snapshot = EffectNodeAssets.StripCopies(content.Graph);
        var history = UndoRedoManager.LimitSavedHistory(content.History, content.SavedEntries);
        GraphValidator.ValidateDocument(snapshot);
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        var written = withHistory && content.SavedEntries != UndoHistoryPreferences.SaveNone;
        // Refused before anything is written: what the text cannot say stays in the last good file.
        var bytes = ProjectDocumentWriter.Project(snapshot, written ? history.Pack() : null,
            ProjectDependencyCollector.Collect(snapshot, content.Dependencies), out var lines);
        return (bytes, new(snapshot, history) { HistoryWritten = written }, lines);
    }

    /// <remarks>Read beside the thread of the caller, as <see cref="SaveAsync"/> writes.</remarks>
    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream, bool withHistory = true) => Task.Run(() => ProjectDocumentReader.LoadAsync(stream, withHistory));
}
