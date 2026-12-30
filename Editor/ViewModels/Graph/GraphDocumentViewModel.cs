using Dock.Model.Mvvm.Controls;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed class GraphDocumentViewModel : Document, IDisposable
{
    private GraphSnapshot _savedSnapshot;
    private Guid? _savedHistoryRevisionId;
    private Guid? _savedHistoryNodeId;
    private string _fileName = LocalizationService.Shared.Get("Messages.Untitled");
    private bool _isDirty;
    private bool _disposed;

    public GraphWorkspaceViewModel Workspace { get; }

    public string? FileKey { get; private set; }

    public string FileName => _fileName;

    /// <summary>The empty document of a new editor. Untouched, it gives its place to the first effect that is opened.</summary>
    internal bool IsPlaceholder { get; init; }

    public bool IsDirty
    {
        get => _isDirty;
        private set
        {
            if (SetProperty(ref _isDirty, value))
            {
                UpdateTitle();
            }
        }
    }

    public GraphDocumentViewModel(GraphWorkspaceViewModel workspace)
    {
        Workspace = workspace;
        Workspace.SetDocumentName(_fileName);
        _savedSnapshot = workspace.CreateSnapshot();
        _savedHistoryRevisionId = workspace.History.TimelineRevisionId;
        _savedHistoryNodeId = workspace.History.CurrentNodeId;
        Workspace.History.StateChanged += OnHistoryStateChanged;
        MessageLocalization.Observe(this, static document => document.RefreshLocalizedTitle());
        UpdateTitle();
    }

    internal bool ToldHistoryNotSaved { get; set; }

    /// <summary>#417: what opening said about undo steps that were left out; null once the document is saved.</summary>
    internal string? HistoryNote { get; set; }

    /// <summary>#564: what opening converted from an earlier version; null when nothing, and once the document is saved. The file still
    /// has the old form, so the document counts as changed.</summary>
    internal LiberaFx.Conversion.ConvertedFile? Converted
    {
        get => _converted;
        set { _converted = value; UpdateDirtyState(); }
    }
    private LiberaFx.Conversion.ConvertedFile? _converted;

    /// <summary>#395: what was wrong in the text of the file when it was opened.</summary>
    internal IReadOnlyList<LiberaFx.Converter.Language.EffectProblem> FileProblems { get; set; } = [];

    public void MarkSaved(
        string fileName,
        string fileKey,
        GraphSnapshot savedSnapshot,
        UndoRedoHistorySnapshot? savedHistory)
    {
        _isRestored = false;
        RestoredFrom = null;
        _converted = null;
        _savedSnapshot = savedSnapshot;
        _savedHistoryRevisionId = savedHistory?.TimelineRevisionId;
        _savedHistoryNodeId = savedHistory?.CurrentNodeId;
        SetFile(fileName, fileKey);
    }

    /// <summary>#575: this is work of an editor that ended without saving it. It counts as changed until it is saved, whatever is undone.</summary>
    /// <param name="fileKey">The file it belongs to; null: its first save asks for a name.</param>
    /// <param name="original">The file it came from, also when it does not belong to it any more.</param>
    internal void MarkRestored(string fileName, string? fileKey, string? original)
    {
        _isRestored = true;
        RestoredFrom = original;
        SetFile(fileName, fileKey);
    }

    private bool _isRestored;

    internal string? RestoredFrom { get; private set; }

    /// <summary>#141, #575: restored work that is saved beside the file it came from is another effect for the games.</summary>
    internal void RenewAssetIdBeside(string? target)
    {
        if (FileKey is null && RestoredFrom is { } original && File.Exists(original) &&
            !string.Equals(original, target, StringComparison.OrdinalIgnoreCase)) RenewAssetId();
    }

    private void SetFile(string fileName, string? fileKey)
    {
        var oldName = _fileName;
        var oldKey = FileKey;
        _fileName = string.IsNullOrWhiteSpace(fileName) ? LocalizationService.Shared.Get("Messages.Untitled") : fileName;
        FileKey = fileKey;
        Workspace.ProjectFileKey = fileKey;
        Workspace.SetDocumentName(_fileName);
        if (oldName != _fileName) OnPropertyChanged(nameof(FileName));
        if (oldKey != FileKey) OnPropertyChanged(nameof(FileKey));
        UpdateDirtyState();
        UpdateTitle();
    }

    /// <summary>#290: the project's list of globals changed. The effect follows it and has no change of its own by that.</summary>
    public IReadOnlyList<string> RefreshGlobals()
    {
        if (Workspace.IsRegisteringGlobal) return []; // this effect's own edit comes next
        var problems = Workspace.RefreshGlobals();
        _savedSnapshot = GlobalGameIoLowering.Refresh(_savedSnapshot, out _);
        UpdateDirtyState();
        UpdateTitle();
        return problems;
    }

    private void RefreshLocalizedTitle()
    {
        if (FileKey is not null || _isRestored)
        {
            return;
        }
        _fileName = LocalizationService.Shared.Get("Messages.Untitled");
        Workspace.SetDocumentName(_fileName);
        OnPropertyChanged(nameof(FileName));
        UpdateTitle();
    }

    private void OnHistoryStateChanged(object? sender, EventArgs e)
    {
        UpdateDirtyState();
    }

    // #141: gives the document its asset identity if it has none yet (an export before the first save); the
    // document then needs saving so the identity the packages carry is kept.
    public Guid EnsureAssetId()
    {
        if (Workspace.AssetId is { } existing) return existing;
        var created = Guid.NewGuid();
        Workspace.AssetId = created;
        UpdateDirtyState();
        return created;
    }

    // #141: Save As makes a new asset, so it gets its own identity (a copy must not override the original in games).
    public void RenewAssetId()
    {
        Workspace.AssetId = Guid.NewGuid();
        UpdateDirtyState();
    }

    private void UpdateDirtyState()
    {
        var current = Workspace.CreateSnapshot();
        IsDirty = _isRestored || _converted is not null ||
            !GraphSnapshotsEqual(_savedSnapshot, current) ||
            _savedSnapshot.AssetId != current.AssetId ||
            _savedHistoryRevisionId != Workspace.History.TimelineRevisionId ||
            _savedHistoryNodeId != Workspace.History.CurrentNodeId;
    }

    // #184: an Effect node's content is its file's, so only its saved form (the interface) counts as a change here.
    private static bool GraphSnapshotsEqual(GraphSnapshot left, GraphSnapshot right) =>
        GraphSnapshot.ContentEquals(Services.Assets.EffectNodeAssets.StripCopies(left),
            Services.Assets.EffectNodeAssets.StripCopies(right));

    private void UpdateTitle()
    {
        Title = IsDirty ? $"{_fileName} *" : _fileName;
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        Workspace.History.StateChanged -= OnHistoryStateChanged;
        Workspace.Dispose();
    }
}
