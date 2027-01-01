using System.Collections.ObjectModel;
using System.Text.Json;
using Avalonia.Platform.Storage;
using CommunityToolkit.Mvvm.Input;
using Dock.Model.Controls;
using Dock.Model.Core;
using Dock.Model.Mvvm.Controls;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel : ViewModelBase
{
    private readonly DockFactory _dockFactory;
    private readonly ThemeSettingsService _themeSettings = new();
    private readonly ProjectFileService _projectFiles = new();
    private readonly Dictionary<string, IStorageFile> _storageFiles = new(StringComparer.Ordinal);
    private IStorageProvider? _storageProvider;
    private GraphDocumentViewModel? _activeDocument;
    private string _mcpStatus = LocalizationService.Shared.Get("Messages.Starting");
    private string _fileStatus = LocalizationService.Shared.Get("Messages.Ready");
    private string _appearanceStatus = string.Empty;
    private string _previewStatus = LocalizationService.Shared.Get("Messages.Starting");
    private int _previewClientCount;
    private string? _mcpStatusKey = "Messages.Starting";
    private object?[] _mcpStatusArgs = [];
    private string? _previewStatusKey = "Messages.Starting";
    private object?[] _previewStatusArgs = [];
    private string? _fileStatusKey = "Messages.Ready";
    private object?[] _fileStatusArgs = [];
    private string? _appearanceStatusKey;
    private object?[] _appearanceStatusArgs = [];

    public EditorLog Log { get; } = new();
    public UndoHistorySettingsService HistorySettings { get; } = UndoHistorySettingsService.Shared;
    public ProjectHistorySettings ProjectHistory { get; }
    public ProjectMathSettings ProjectMath { get; }
    public NodePictureSettingsService NodePictureSettings { get; } = NodePictureSettingsService.Shared;
    public PreviewTelemetryStore PreviewTelemetry { get; } = new();
    public PreviewAssetStore PreviewAssets { get; }
    public AssetMetadataStore AssetMetadata { get; } = new();
    public string PreviewConnectionSummary
    {
        get
        {
            var peers = PreviewTelemetry.Clients();
            if (peers.Count == 0) return LocalizationService.Shared.Get("Connections.Disconnected");
            var syncing = LocalizationService.Shared.Get("Connections.Syncing");
            return string.Join(" | ", peers.Select(peer =>
            {
                var label = $"{peer.Engine ?? "?"} / {peer.Role ?? "?"} / {peer.ViewerName ?? peer.ClientId.ToString("D")[..8]}";
                return peer.AwaitingProgramAcknowledgement ? $"{label} ({syncing})" : label;
            }));
        }
    }
    /// <summary>#263: warnings from the connected engines' statistics of the previewed effect (empty when none).</summary>
    public string PreviewWarning => PreviewStatisticsWarnings.Summary(PreviewTelemetry.Clients());
    public void RefreshPreviewConnections()
    {
        OnPropertyChanged(nameof(PreviewConnectionSummary));
        OnPropertyChanged(nameof(PreviewWarning));
        RefreshPreviewReport();
        // #413: only the shown document is previewed; what was drawn of another one names nodes that it does not have.
        ActiveDocument?.Workspace.SetDrawnBoxes([.. PreviewTelemetry.Clients().SelectMany(peer => peer.Statistics?.Boxes ?? [])]);
    }
    public string McpEndpoint { get; }
    /// <summary>Where engines connect; it follows the setting "Allow preview from other computers" (#339).</summary>
    public string PreviewEndpoint
    {
        get => _previewEndpoint;
        set { if (SetProperty(ref _previewEndpoint, value)) OnPropertyChanged(nameof(PreviewEndpointHelp)); }
    }
    private string _previewEndpoint;
    public string PreviewEndpointHelp => LocalizationService.Shared.Get(
        PreviewEndpoint.Contains("<editor-ip>", StringComparison.Ordinal) ? "Panels.PreviewEndpointHelp" : "Panels.PreviewEndpointThisPcHelp");
    public string PreviewAccessToken { get; }
    public string PreviewFingerprint { get; }
    public string PreviewPublicCertificatePem { get; init; } = "";
    public string PreviewStatus
    {
        get => _previewStatus;
        set
        {
            _previewStatusKey = null;
            _previewStatusArgs = [];
            if (SetProperty(ref _previewStatus, value)) Log.Add("Preview", value);
        }
    }
    // #113: armed while no engine is connected; the first engine that introduces itself (hello) starts the timeline,
    // so the effect plays there at once. Later engines keep whatever the user chose (a pause stays a pause). Waiting
    // for the hello, not the socket, keeps the first Program from being sent twice.
    private bool _autoPlayArmed = true;

    /// <summary>Whether the first engine to connect starts the timeline (on by default; the test host turns it off).</summary>
    public static bool AutoPlayOnEngineConnect { get; set; } = true;

    public void OnPreviewEngineGreeted()
    {
        if (!_autoPlayArmed || !AutoPlayOnEngineConnect) return;
        _autoPlayArmed = false;
        Playback.Play();
    }

    public int PreviewClientCount
    {
        get => _previewClientCount;
        set
        {
            if (!SetProperty(ref _previewClientCount, value)) return;
            Log.Add("Preview", LocalizationService.Shared.Get("Messages.ConnectedClients", value));
            if (value == 0) _autoPlayArmed = true;
        }
    }

    public ShortcutService Shortcuts => ShortcutService.Shared;
    public ServerSettingsService ServerSettings { get; }
    public TeamProfilesService TeamProfiles { get; } = new();
    /// <summary>Shows the settings at a page (the name of its tab); set by the main window.</summary>
    public Action<string?>? OpenSettings { get; set; }
    public GroupAssetCatalog GroupAssets { get; }
    public NodeDefinitionCatalog NodeDefinitions { get; }
    public TagCatalog Tags { get; }
    public LocalizationService Localization => LocalizationService.Shared;
    public InspectorPluginService InspectorPlugins => InspectorPluginService.Shared;
    public EditorExtensionHost Extensions { get; }
    public EditorPlayback Playback { get; } = new();

    public string McpAccessToken { get; }

    public string McpStatus
    {
        get => _mcpStatus;
        set
        {
            _mcpStatusKey = null;
            _mcpStatusArgs = [];
            if (SetProperty(ref _mcpStatus, value)) Log.Add("MCP", value);
        }
    }

    public void SetMcpStatus(string key, params object?[] args)
    {
        McpStatus = LocalizationService.Shared.Get(key, args);
        _mcpStatusKey = key;
        _mcpStatusArgs = args;
    }

    public void SetPreviewStatus(string key, params object?[] args)
    {
        PreviewStatus = LocalizationService.Shared.Get(key, args);
        _previewStatusKey = key;
        _previewStatusArgs = args;
    }

    private void RefreshLocalizedStatuses()
    {
        OnPropertyChanged(nameof(PreviewConnectionSummary));
        OnPropertyChanged(nameof(PreviewEndpointHelp));
        if (_mcpStatusKey is { } mcpKey)
            SetProperty(ref _mcpStatus, LocalizationService.Shared.Get(mcpKey, _mcpStatusArgs), nameof(McpStatus));
        if (_previewStatusKey is { } previewKey)
            SetProperty(ref _previewStatus, LocalizationService.Shared.Get(previewKey, _previewStatusArgs), nameof(PreviewStatus));
        if (_fileStatusKey is { } fileKey)
            SetProperty(ref _fileStatus, LocalizationService.Shared.Get(fileKey, _fileStatusArgs), nameof(FileStatus));
        if (_appearanceStatusKey is { } appearanceKey)
            SetProperty(ref _appearanceStatus, LocalizationService.Shared.Get(appearanceKey, _appearanceStatusArgs), nameof(AppearanceStatus));
    }

    private void SetFileStatus(string key, params object?[] args)
    {
        FileStatus = LocalizationService.Shared.Get(key, args);
        _fileStatusKey = key;
        _fileStatusArgs = args;
    }

    private void SetAppearanceStatus(string key, params object?[] args)
    {
        AppearanceStatus = LocalizationService.Shared.Get(key, args);
        _appearanceStatusKey = key;
        _appearanceStatusArgs = args;
    }

    public string FileStatus
    {
        get => _fileStatus;
        private set
        {
            _fileStatusKey = null;
            _fileStatusArgs = [];
            if (SetProperty(ref _fileStatus, value)) Log.Add("File", value);
        }
    }

    public IRootDock Layout { get; }

    public DocumentDock DocumentsDock => _dockFactory.DocumentsDock;

    public ObservableCollection<GraphDocumentViewModel> Documents { get; } = [];

    public GraphDocumentViewModel? ActiveDocument
    {
        get => _activeDocument;
        private set
        {
            if (!SetProperty(ref _activeDocument, value))
            {
                return;
            }

            OnPropertyChanged(nameof(Graph));
            UndoCommand?.NotifyCanExecuteChanged();
            RedoCommand?.NotifyCanExecuteChanged();
        }
    }

    // Bindable: null while no document is open (a throwing getter would break bindings and reflection).
    public GraphWorkspaceViewModel? Graph => ActiveDocument is not null ? ActiveGraphProvider.Graph : null;

    /// <summary>The active graph for commands that cannot run without one.</summary>
    /// <exception cref="InvalidOperationException">No document is open.</exception>
    public GraphWorkspaceViewModel RequireGraph() =>
        Graph ?? throw new InvalidOperationException("There is no active document.");

    public ActiveGraphProvider ActiveGraphProvider { get; }

    public IRelayCommand NewDocumentCommand { get; }
    public IRelayCommand<string> NewFromTemplateCommand { get; }
    public IRelayCommand ForceRefreshPreviewCommand { get; }

    public IRelayCommand UndoCommand { get; }

    public IRelayCommand RedoCommand { get; }

    public IAsyncRelayCommand OpenProjectCommand { get; }

    public IAsyncRelayCommand SaveProjectCommand { get; }

    public IAsyncRelayCommand SaveProjectAsCommand { get; }

    public IAsyncRelayCommand ExportVfxCommand { get; }
    public IAsyncRelayCommand ExportArchiveCommand { get; }

    public IReadOnlyList<string> ColorSchemes => _themeSettings.ColorSchemes;
    public string AppearanceWarnings => _themeSettings.LoadWarnings;
    public string AppearanceStatus
    {
        get => _appearanceStatus;
        private set
        {
            _appearanceStatusKey = null;
            _appearanceStatusArgs = [];
            SetProperty(ref _appearanceStatus, value);
        }
    }

    public IReadOnlyList<AccentPalette> AccentPalettes { get; } =
        Enum.GetValues<AccentPalette>();

    public string SelectedColorScheme
    {
        get => _themeSettings.Current.ColorScheme;
        set => ChangeThemeSettings(_themeSettings.Current with { ColorScheme = value });
    }

    public AccentPalette SelectedAccentPalette
    {
        get => _themeSettings.Current.AccentPalette;
        set => ChangeThemeSettings(_themeSettings.Current with { AccentPalette = value });
    }

    // Settings → Appearance. The first font entry is "" (the default font).
    private IReadOnlyList<string>? _fontFamilies;
    public IReadOnlyList<string> FontFamilies => _fontFamilies ??=
        new[] { "" }.Concat(ThemeSettingsService.InstalledFontFamilies()).ToArray();
    public string SelectedFontFamily
    {
        get => _themeSettings.Current.FontFamily;
        set => ChangeThemeSettings(_themeSettings.Current with { FontFamily = value ?? "" });
    }
    public double SelectedFontSize
    {
        get => _themeSettings.Current.FontSize;
        set => ChangeThemeSettings(_themeSettings.Current with
            { FontSize = Math.Clamp(Math.Round(value), ThemeSettings.MinimumFontSize, ThemeSettings.MaximumFontSize) });
    }
    public string SelectedCommentFontFamily
    {
        get => _themeSettings.Current.CommentFontFamily;
        set => ChangeThemeSettings(_themeSettings.Current with { CommentFontFamily = value ?? "" });
    }
    public double SelectedCommentFontSize
    {
        get => _themeSettings.Current.CommentFontSize;
        set => ChangeThemeSettings(_themeSettings.Current with
            { CommentFontSize = Math.Clamp(Math.Round(value), ThemeSettings.MinimumCommentFontSize, ThemeSettings.MaximumCommentFontSize) });
    }
    public void ResetFonts() => ChangeThemeSettings(_themeSettings.Current with
    {
        FontFamily = "", FontSize = ThemeSettings.DefaultFontSize,
        CommentFontFamily = "", CommentFontSize = ThemeSettings.DefaultCommentFontSize
    });

    public MainViewModel(string mcpAccessToken = "", string previewAccessToken = "", string previewFingerprint = "",
        string mcpEndpoint = McpHost.Endpoint, string previewEndpoint = PreviewHost.Endpoint,
        ServerSettingsService? serverSettings = null)
    {
        ServerSettings = serverSettings ?? new ServerSettingsService();
        _ = InspectorPluginService.Shared;
        PreviewAssets = new PreviewAssetStore(PreviewTelemetry);
        ProjectHistory = new ProjectHistorySettings(TeamProfiles);
        ProjectMath = new ProjectMathSettings(TeamProfiles);
        GroupAssets = new GroupAssetCatalog(TeamProfiles);
        NodeDefinitions = new NodeDefinitionCatalog(TeamProfiles);
        NodeDefinitions.PacksChanged += OnNodePacksChanged;
        Tags = new TagCatalog(TeamProfiles);
        TeamProfiles.Changed += OnGlobalGameIoListChanged;
        TeamProfiles.Changed += OnSharedPointNamesChanged;
        TeamProfiles.Changed += OnMathPrecisionChanged;
        TeamProfiles.Changed += (_, _) => { RefreshNotDrawn(); QualityView.RefreshLevels(); };
        QualityView.Changed += OnQualityViewChanged;
        Log.Add("Application", LocalizationService.Shared.Get("Messages.EditorStarted"));
        LiberaFx.Services.PointSets.EngineMeshPreviews.BasisWarning += OnEngineMeshBasisWarning;
        McpAccessToken = mcpAccessToken;
        PreviewAccessToken = previewAccessToken;
        PreviewFingerprint = previewFingerprint;
        McpEndpoint = mcpEndpoint;
        _previewEndpoint = previewEndpoint;
        var initialWorkspace = CreateWorkspace(initializeNew: true);
        var initialDocument = new GraphDocumentViewModel(initialWorkspace)
        {
            IsPlaceholder = true,
            Id = Guid.NewGuid().ToString("N"),
            CanClose = false
        };
        ActiveGraphProvider = new ActiveGraphProvider(initialWorkspace);
        ActiveGraphProvider.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(ActiveGraphProvider.Graph)) OnPropertyChanged(nameof(Graph));
        };
        Extensions = new EditorExtensionHost(ActiveGraphProvider);
        _dockFactory = new DockFactory(ActiveGraphProvider, initialDocument, this);
        Layout = _dockFactory.CreateLayout();
        _dockFactory.InitLayout(Layout);
        Documents.CollectionChanged += OnDocumentsCollectionChanged;
        Documents.Add(initialDocument);
        _dockFactory.DocumentsDock.PropertyChanged += OnDocumentsDockPropertyChanged;
        SetActiveDocument(initialDocument);

        NewDocumentCommand = new RelayCommand(CreateDocument);
        NewFromTemplateCommand = new RelayCommand<string>(CreateFromTemplate);
        ForceRefreshPreviewCommand = new RelayCommand(RequestForcePreviewRefresh, () => ActiveDocument is not null);
        UndoCommand = new RelayCommand(
            () => ActiveDocument?.Workspace.History.Undo(),
            () => ActiveDocument?.Workspace.History.CanUndo == true);
        RedoCommand = new RelayCommand(
            () => ActiveDocument?.Workspace.History.Redo(),
            () => ActiveDocument?.Workspace.History.CanRedo == true);
        OpenProjectCommand = new AsyncRelayCommand(OpenProjectsAsync);
        SaveProjectCommand = new AsyncRelayCommand(
            () => SaveActiveProjectAsync(saveAs: false),
            () => ActiveDocument is not null, AsyncRelayCommandOptions.AllowConcurrentExecutions); // one that comes during a save waits for its turn
        SaveProjectAsCommand = new AsyncRelayCommand(
            () => SaveActiveProjectAsync(saveAs: true),
            () => ActiveDocument is not null);
        ExportVfxCommand = new AsyncRelayCommand(ExportVfxAsync, () => ActiveDocument is not null);
        ExportArchiveCommand = new AsyncRelayCommand(ExportArchiveAsync, () => ActiveDocument is not null);
        _themeSettings.SettingsChanged += OnThemeSettingsChanged;
        MessageLocalization.Observe(this, static main => main.RefreshLocalizedStatuses());
    }

    public void SetStorageProvider(IStorageProvider storageProvider)
    {
        _storageProvider = storageProvider ?? throw new ArgumentNullException(nameof(storageProvider));
    }

    public void ActivateDocument(GraphDocumentViewModel document)
    {
        ArgumentNullException.ThrowIfNull(document);
        if (!Documents.Contains(document))
        {
            throw new InvalidOperationException("The document is not open.");
        }

        _dockFactory.DocumentsDock.ActiveDockable = document;
        SetActiveDocument(document);
    }

    public void ExecuteEdit(IUndoableCommand command)
    {
        RequireGraph().History.Execute(command);
    }

    private void OnDocumentsDockPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(DocumentDock.ActiveDockable) &&
            _dockFactory.DocumentsDock.ActiveDockable is GraphDocumentViewModel document)
        {
            SetActiveDocument(document);
        }
    }

    private void SetActiveDocument(GraphDocumentViewModel document)
    {
        var previousRangeDocument = ActiveDocument?.Workspace.Document;
        if (ActiveDocument is not null)
        {
            ActiveDocument.Workspace.History.StateChanged -= OnHistoryStateChanged;
        }

        ActiveDocument = document;
        ObservePreviewRange(previousRangeDocument, document.Workspace.Document);
        ObservePreviewMotion(previousRangeDocument, document.Workspace.Document);
        ActiveGraphProvider.SetGraph(document.Workspace.ActiveEditingWorkspace);
        document.Workspace.History.StateChanged += OnHistoryStateChanged;
        UndoCommand?.NotifyCanExecuteChanged();
        RedoCommand?.NotifyCanExecuteChanged();
        SaveProjectCommand?.NotifyCanExecuteChanged();
        SaveProjectAsCommand?.NotifyCanExecuteChanged();
        ExportVfxCommand?.NotifyCanExecuteChanged();
        ExportArchiveCommand?.NotifyCanExecuteChanged();
        ForceRefreshPreviewCommand?.NotifyCanExecuteChanged();
        _ = CheckAssetPresenceAsync();
        RefreshEffectNodes(document);
    }

    // #184: after a save, the saved project keeps its Effect node paths relative to its (maybe new) folder, and every
    // other open effect that plays the saved file takes its new content now.
    private void AfterProjectSaved(GraphDocumentViewModel document, string? previousPath, bool historyWritten)
    {
        // #417: said once, before someone who opens the file again looks for the undo steps.
        if (!historyWritten && !document.ToldHistoryNotSaved && document.Workspace.History.GetStats().TotalEntries > 1)
        {
            document.ToldHistoryNotSaved = true;
            Log.Add("Project", LocalizationService.Shared.Get("Messages.ProjectHistoryNotSaved", document.FileName));
        }
        document.HistoryNote = null;
        document.Workspace.RebaseEffectLinks(previousPath);
        foreach (var open in Documents) _ = open.Workspace.LookForEffectFilesAsync();
        foreach (var other in Documents.Where(other => !ReferenceEquals(other, document)).ToArray())
            RefreshEffectNodes(other);
        ScheduleDependencyRefresh();
    }

    // #180/#184: Effect nodes play their files; coming back to a document picks up effects saved meanwhile.
    private void RefreshEffectNodes(GraphDocumentViewModel document)
    {
        try { document.Workspace.RefreshEffectNodes(); }
        catch (Exception ex) when (ex is InvalidDataException or IOException or InvalidOperationException or UnauthorizedAccessException)
        {
            Log.Add("Project", LocalizationService.Shared.Get("Effect.Note", ex.Message));
        }
    }

    private async Task OpenEffectAsync(string path)
    {
        try { await OpenProjectPathAsync(path); }
        catch (Exception ex) when (ex is IOException or ArgumentException or InvalidOperationException or UnauthorizedAccessException)
        {
            Log.Add("Project", LocalizationService.Shared.Get("Effect.Note", ex.Message));
        }
    }

    // #323: no edit of the document, so nothing else tells the preview that it plays the old formula.
    private void OnNodePacksChanged(object? sender, EventArgs e)
    {
        // A card whose pack is switched off, gone or repaired says so at once, not at the next edit.
        foreach (var document in Documents)
        {
            document.Workspace.RefreshTypeDiagnostics();
            if (document.Workspace.ActiveEditingWorkspace is { } inside && inside != document.Workspace) inside.RefreshTypeDiagnostics();
        }
        ActiveDocument?.Workspace.RequestPreviewRefresh();
        ScheduleEffectLength(force: true, reset: false);
    }

    public void RequestForcePreviewRefresh()
    {
        if (ActiveDocument is not { } document) return;
        document.Workspace.RequestPreviewRefresh();
        PreviewStatus = LocalizationService.Shared.Get("Procedural.RefreshPreviewRequested");
    }

    private GraphWorkspaceViewModel CreateWorkspace(bool initializeNew = false)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager(), GroupAssets, NodeDefinitions)
        {
            PreviewVisibility = PreviewVisibility,
            QualityView = QualityView
        };
        if (initializeNew)
        {
            workspace.InitializeFromSnapshot(GraphDefaults.CreateEffect());
        }
        workspace.StartAtRootOverview();
        workspace.RegisterGlobalGameIo = RegisterGlobalGameIo;
        workspace.History.ActionPerformed += message => Log.Add("Edit", message);
        workspace.OpenEffectRequested += path => _ = OpenEffectAsync(path);
        workspace.EditingWorkspaceActivated += (_, editing) =>
        {
            if (ReferenceEquals(ActiveDocument?.Workspace, workspace))
                ActiveGraphProvider.SetGraph(editing);
        };
        workspace.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(GraphWorkspaceViewModel.ConnectionStatus) && !workspace.IsRefreshingLocalizedText)
                Log.Add("Graph", workspace.ConnectionStatus);
        };
        return workspace;
    }

    private static string GetFileKey(IStorageFile file) => file.Path.AbsoluteUri;

    private void OnDocumentsCollectionChanged(object? sender, System.Collections.Specialized.NotifyCollectionChangedEventArgs e)
    {
        ScheduleDependencyRefresh();
        if (e.OldItems is null) return;
        foreach (var item in e.OldItems)
        {
            if (item is GraphDocumentViewModel document && !Documents.Contains(document))
            {
                document.Dispose();
            }
        }
    }

    // #204: a connected engine sent a mesh in another basis than its engine definition.
    private void OnEngineMeshBasisWarning(LiberaFx.Services.PointSets.EngineMeshPreview preview) =>
        Avalonia.Threading.Dispatcher.UIThread.Post(() => Log.Add("Engine", LocalizationService.Shared.Get(
            "Messages.EngineMeshBasisMismatch", preview.BasisWarning!.Engine, preview.Identity, preview.BasisWarning.Sent,
            preview.BasisWarning.Defined)));

    public void DisposeStorageFiles()
    {
        foreach (var document in Documents.ToArray())
        {
            document.Dispose();
        }
        foreach (var inspector in _dockFactory.Tools.OfType<NodePropertiesPaneViewModel>())
        {
            inspector.Dispose();
        }
        foreach (var spriteEditor in _dockFactory.Tools.OfType<SpriteEditorPaneViewModel>())
        {
            spriteEditor.Dispose();
        }
        foreach (var historyPane in _dockFactory.Tools.OfType<HistoryPaneViewModel>())
        {
            historyPane.Dispose();
        }
        _executionDebugger?.Dispose();
        foreach (var pane in _dockFactory.Tools.OfType<EditorWorkPaneViewModel>())
        {
            pane.ReleaseView();
        }
        DisposeAssetBrowser();
        LiberaFx.Services.PointSets.EngineMeshPreviews.BasisWarning -= OnEngineMeshBasisWarning;
        Extensions.Dispose();
        _lengthMeasurement?.Cancel();
        Playback.Dispose();
        GroupAssets.Dispose();
        NodeDefinitions.Dispose();
        Tags.Dispose();
        var disposed = new HashSet<IStorageFile>(ReferenceEqualityComparer.Instance);
        foreach (var file in _storageFiles.Values)
        {
            if (disposed.Add(file))
            {
                file.Dispose();
            }
        }

        _storageFiles.Clear();
    }

    private void StoreStorageFile(string fileKey, IStorageFile file)
    {
        if (_storageFiles.TryGetValue(fileKey, out var previous) &&
            !ReferenceEquals(previous, file))
        {
            previous.Dispose();
        }

        _storageFiles[fileKey] = file;
    }

    private void ReleaseStorageFile(string fileKey)
    {
        if (_storageFiles.Remove(fileKey, out var file))
        {
            file.Dispose();
        }
    }

    private static bool IsFileOperationException(Exception exception) =>
        exception is IOException or
            UnauthorizedAccessException or
            NotSupportedException or
            InvalidDataException or
            JsonException;

    private void ChangeThemeSettings(ThemeSettings settings)
    {
        if (settings == _themeSettings.Current)
        {
            return;
        }

        try
        {
            _themeSettings.Apply(settings);
            AppearanceStatus = string.Empty;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            SetAppearanceStatus("Messages.SaveAppearanceFailed", ex.Message);
            OnThemeSettingsChanged(this, EventArgs.Empty);
        }
    }

    private void OnHistoryStateChanged(object? sender, EventArgs e)
    {
        UndoCommand?.NotifyCanExecuteChanged();
        RedoCommand?.NotifyCanExecuteChanged();
    }

    private void OnThemeSettingsChanged(object? sender, EventArgs e)
    {
        OnPropertyChanged(nameof(SelectedColorScheme));
        OnPropertyChanged(nameof(SelectedAccentPalette));
        OnPropertyChanged(nameof(SelectedFontFamily));
        OnPropertyChanged(nameof(SelectedFontSize));
        OnPropertyChanged(nameof(SelectedCommentFontFamily));
        OnPropertyChanged(nameof(SelectedCommentFontSize));
    }

    private static FilePickerFileType ProjectFileType => new(LocalizationService.Shared.Get("Messages.ProjectFileType"))
    {
        Patterns = [$"*{ProjectFileService.FileExtension}"],
        MimeTypes = ["application/json"]
    };

    private static FilePickerFileType VfxBinaryFileType => new(LocalizationService.Shared.Get("Messages.BinaryFileType"))
    {
        Patterns = ["*.lfxp"]
    };

    // #244: the effect and the soft Point Set libraries it reads in one file, Name.<engine>.lfxbundle.
    private static FilePickerFileType VfxBundleFileType => new(LocalizationService.Shared.Get("Messages.BundleFileType"))
    {
        Patterns = ["*.lfxbundle"]
    };

    /// <summary>
    /// Stages writes through a sibling temporary file when a local path is available so failed exports never expose partial output.
    /// </summary>
    internal static async Task WriteStorageFileAtomicallyAsync(IStorageFile file, ReadOnlyMemory<byte> bytes)
    {
        var localPath = file.TryGetLocalPath();
        if (!string.IsNullOrWhiteSpace(localPath) && Path.IsPathFullyQualified(localPath))
        {
            await WriteLocalFileAtomicallyAsync(localPath, bytes);
            return;
        }

        await using var stream = await file.OpenWriteAsync();
        if (stream.CanSeek)
        {
            stream.SetLength(0);
            stream.Position = 0;
        }
        await stream.WriteAsync(bytes);
        await stream.FlushAsync();
    }

    internal static async Task WriteLocalFileAtomicallyAsync(string localPath, ReadOnlyMemory<byte> bytes,
        bool overwrite = true, Action? beforeReplacing = null)
    {
        var directory = Path.GetDirectoryName(localPath)
            ?? throw new IOException("Destination directory could not be determined.");
        var temporary = Path.Combine(directory, $".liberafx-{Guid.NewGuid():N}.tmp");
        try
        {
            // Beside the window, as a disk can take its time.
            await Task.Run(() =>
            {
                using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096))
                {
                    stream.Write(bytes.Span);
                    stream.Flush(flushToDisk: true); // before the old file goes, also when the power does
                }

                // #395: the old file goes only when the new one is on the disk as it was meant.
                if (!File.ReadAllBytes(temporary).AsSpan().SequenceEqual(bytes.Span))
                    throw new IOException("The file on the disk is not what was written. The old file was left as it is.");
            });
            beforeReplacing?.Invoke();
            File.Move(temporary, localPath, overwrite);
            temporary = null;
        }
        finally
        {
            if (temporary is not null)
            {
                try { File.Delete(temporary); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { } // best-effort cleanup of the temporary file; the write itself reports its result
            }
        }
    }
}
