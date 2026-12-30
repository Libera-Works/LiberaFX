using Avalonia.Threading;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Project;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Recovery;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    // One file is opened or saved after the other, in the order in which they were asked for.
    private readonly SemaphoreSlim _projectPathGate = new(1, 1);
    private readonly Dictionary<GraphDocumentViewModel, Task<bool>> _waitingSaves = [];

    /// <summary>#395: completes when no save runs any more. The program does not end before.</summary>
    public async Task FinishSavesAsync()
    {
        await _projectPathGate.WaitAsync();
        _projectPathGate.Release();
    }

    /// <summary>A save that waits for the one before it takes what the document has when its turn comes, so it stands for every further one that is asked for until then.</summary>
    private Task<bool> SaveInTurnAsync(GraphDocumentViewModel document, Func<Task<bool>> save)
    {
        if (_projectPathGate.CurrentCount > 0) return save();
        if (_waitingSaves.TryGetValue(document, out var next)) return next;
        var task = Run();
        if (!task.IsCompleted) _waitingSaves[document] = task;
        return task;

        async Task<bool> Run()
        {
            try { return await save(); }
            finally { _waitingSaves.Remove(document); }
        }
    }

    internal async Task OpenStartupProjectAsync(string path)
    {
        try { await OpenLocalProjectAsync(path); }
        catch (Exception ex) { SetFileStatus("Messages.OpenProjectFailed", ex.Message); }
    }

    public async Task<GraphDocumentViewModel> OpenLocalProjectAsync(string path)
    {
        Dispatcher.UIThread.VerifyAccess();
        path = ValidateLocalProjectPath(path);
        await _projectPathGate.WaitAsync();
        try
        {
            var key = new Uri(path).AbsoluteUri;
            if (FindProjectDocument(key) is { } existing)
            {
                ActivateDocument(existing);
                return existing;
            }
            await using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read,
                81920, FileOptions.Asynchronous | FileOptions.SequentialScan);
            var project = await _projectFiles.LoadAsync(stream);
            return AddLoadedProject(project, Path.GetFileName(path), key);
        }
        finally { _projectPathGate.Release(); }
    }

    public Task<GraphDocumentViewModel> SaveLocalProjectAsync(string path, bool overwrite = false) =>
        SaveLocalProjectAsync(ActiveDocument ?? throw new InvalidOperationException("There is no active project."), path, overwrite);

    private async Task<GraphDocumentViewModel> SaveLocalProjectAsync(GraphDocumentViewModel document, string path, bool overwrite)
    {
        Dispatcher.UIThread.VerifyAccess();
        path = ValidateLocalProjectPath(path);
        await _projectPathGate.WaitAsync();
        _waitingSaves.Remove(document);
        try
        {
            await ConvertHistoryForMoveAsync(document, path);
            if (!Documents.Contains(document))
                throw new InvalidOperationException("The selected document has closed.");
            var key = new Uri(path).AbsoluteUri;
            void CheckTarget()
            {
                if (FindProjectDocument(key) is { } other && !ReferenceEquals(other, document))
                    throw new IOException("The destination belongs to another open document.");
                if (!overwrite && File.Exists(path))
                    throw new IOException("The destination already exists. Set overwrite=true to replace it.");
            }
            CheckTarget();
            document.RenewAssetIdBeside(path);
            using var buffer = new MemoryStream();
            var previousPath = document.Workspace.ProjectFilePath;
            var saved = await _projectFiles.SaveAsync(buffer, document.Workspace, path);
            KeepOriginal(document, path);
            await WriteLocalFileAtomicallyAsync(path, buffer.ToArray(), overwrite, CheckTarget);
            if (!Documents.Contains(document)) return document; // closed meanwhile; the file has what was to be saved
            var oldKey = document.FileKey;
            document.MarkSaved(Path.GetFileName(path), key, saved.Graph, saved.History);
            AfterProjectSaved(document, previousPath, saved.HistoryWritten);
            if (oldKey is not null && oldKey != key &&
                !Documents.Any(other => other != document && other.FileKey == oldKey))
                ReleaseStorageFile(oldKey);
            SetFileStatus("Messages.ProjectSaved", document.FileName);
            return document;
        }
        finally { _projectPathGate.Release(); }
    }

    internal static string ValidateLocalProjectPath(string path)
    {
        if (string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path) ||
            path.StartsWith(@"\\", StringComparison.Ordinal) ||
            !Path.GetExtension(path).Equals(".lfxproj", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Supply an absolute local .lfxproj path, not a relative path, URI or network share.");
        var full = Path.GetFullPath(path);
        if (new Uri(full).IsUnc)
            throw new ArgumentException("Network shares are not local project paths.");
        if (OperatingSystem.IsWindows() && full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
            throw new ArgumentException("Alternate data streams are not project files.");
        return full;
    }

    private GraphDocumentViewModel? FindProjectDocument(string key) =>
        Documents.FirstOrDefault(document => string.Equals(document.FileKey, key,
            OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal));

    /// <param name="key">The file it is saved to; null only for restored work that has none.</param>
    /// <param name="restored">#575: the copy it was read from.</param>
    private GraphDocumentViewModel AddLoadedProject(LoadedLiberaFxProject project, string name, string? key, RecoveryCopy? restored = null)
    {
        if (key is not null && FindProjectDocument(key) is { } existing)
        {
            ActivateDocument(existing);
            return existing;
        }
        var workspace = CreateWorkspace();
        // #290: names, types and initial values of global cards as the project's list has them now; a name that was
        // registered meanwhile has its id from here on, and the file keeps it at its next save.
        var graph = GlobalGameIoLowering.Refresh(project.Graph, out var globalProblems);
        workspace.InitializeFromSnapshot(graph);
        foreach (var problem in globalProblems) Log.Add("Project", $"{name}: {problem}");
        if (project.History is not null)
        {
            try { workspace.History.LoadSnapshot(project.History); }
            catch (InvalidDataException) // its entries do not fit together; the graph is there already
            {
                project = project with { History = null, LostHistoryEntries = project.History.Entries.Count };
            }
        }
        // #117: say what the project needs that is not installed here (it still opens).
        workspace.SavedDependencies = project.Dependencies;
        foreach (var issue in ProjectDependencyCollector.Check(project.Dependencies, id =>
                 {
                     try { return GroupAssets.Load(id).Revision; }
                     catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException or UnauthorizedAccessException or InvalidOperationException) { return null; }
                 }))
            Log.Add("Project", LocalizationService.Shared.Get("Messages.ProjectDependencyIssue", name, issue));
        var unknown = UnknownNodes.Find(project.Graph).Count(node => !UnknownNodes.IsSealed(node.Kind) && !UnknownNodes.IsUnreadLine(node.Kind));
        if (unknown > 0) Log.Add("Project", LocalizationService.Shared.Get("Messages.ProjectUnknownNodes", name, unknown));
        var operators = GpuParticleEditorService.MissingOperators(project.Graph).Select(item => GpuOperatorNames.FullName(item.Node.Op)).ToArray();
        if (operators.Length > 0)
            Log.Add("Project", LocalizationService.Shared.Get("Messages.ProjectMissingOperators", name, operators.Length, string.Join(", ", operators.Distinct())));
        LogMissingAssets(project.Graph, name);
        _ = LogNotDrawn(graph, name);
        var document = new GraphDocumentViewModel(workspace)
        {
            Id = Guid.NewGuid().ToString("N"),
            CanClose = false
        };
        if (restored is not null) document.MarkRestored(name, key, restored.Original);
        else document.MarkSaved(name, key!, graph, project.History ?? workspace.History.CreateSnapshot()); // what the list changed is no edit of this effect
        Documents.Add(document);
        _dockFactory.DocumentsDock.AddDocument(document);
        ActivateDocument(document);
        ClosePlaceholder();
        SetFileStatus(restored is null ? "Messages.ProjectOpened" : "Messages.ProjectRestored", name);
        if (project.LostHistoryEntries > 0)
        {
            var message = project.HistoryInOldForm ? "Messages.ProjectHistoryOldForm"
                : project.History is null ? "Messages.ProjectHistoryUnreadable" : "Messages.ProjectHistoryDamaged";
            SetFileStatus(message, name, project.LostHistoryEntries);
            document.HistoryNote = LocalizationService.Shared.Get(message, name, project.LostHistoryEntries);
            Log.Add("Project", document.HistoryNote);
        }
        if (project.Conversion is { Result.Changed: true } conversion) TellConversion(document, conversion);
        if (project.Problems.Count > 0) TellProblems(document, project.Problems);
        return document;
    }
}
