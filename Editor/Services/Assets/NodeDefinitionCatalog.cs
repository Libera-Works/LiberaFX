using Avalonia.Threading;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Assets;

public sealed class NodeDefinitionCatalog : IDisposable
{
    private readonly TeamProfilesService _profiles;
    private FileSystemWatcher? _watcher;
    private string? _watchedDirectory;
    private int _refreshScheduled;
    private bool _disposed;

    public IReadOnlyList<GraphNodeDefinition> AvailableDefinitions { get; private set; } = GraphNodeDefinition.AuthoringCore;
    public string ProjectName => _profiles.Active.Name;
    public string Warnings { get; private set; } = string.Empty;
    public event EventHandler? Changed;
    /// <summary>#323: an operator of a project's pack may be different now. What was made with it, such as the preview, is old.</summary>
    public event EventHandler? PacksChanged;

    /// <summary>#325: the DLLs of packs that this user allows to run. Call <see cref="Refresh"/> after a change.</summary>
    public NodePackTrustStore Trust { get; }

    public NodeDefinitionCatalog(TeamProfilesService profiles, NodePackTrustStore? trust = null)
    {
        Trust = trust ?? new();
        _profiles = profiles;
        _profiles.Changed += OnProfilesChanged;
        Refresh();
    }

    public void Refresh()
    {
        if (_disposed) return;
        IReadOnlyList<GraphNodeDefinition> active = [];
        var warnings = new List<string>();
        foreach (var profile in _profiles.Profiles.OrderByDescending(profile => profile.Id == _profiles.Active.Id))
        {
            if (string.IsNullOrWhiteSpace(profile.NodeDirectory)) continue;
            try
            {
                var definitions = GraphNodeDefinition.LoadDirectory(profile.NodeDirectory, out var errors);
                if (profile.Id == _profiles.Active.Id) active = definitions;
                warnings.AddRange(errors.Select(error => $"{profile.Name}: {error}"));
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
            {
                warnings.Add($"{profile.Name}: {ex.Message}");
            }
        }
        var packsChanged = ProjectNodePacks.Use(string.IsNullOrWhiteSpace(_profiles.Active.NodeDirectory) || !Directory.Exists(_profiles.Active.NodeDirectory) ? [] : [_profiles.Active.NodeDirectory],
            _profiles.Active.Settings?.Owner, _profiles.Active.Settings?.NodePacksOff, Trust.Read());
        var made = PackNodes.Load(active, out var packWarnings);
        warnings.AddRange(packWarnings);
        AvailableDefinitions = Array.AsReadOnly<GraphNodeDefinition>([.. GraphNodeDefinition.AuthoringCore, .. active, .. made]);
        try { UpdateWatcher(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            warnings.Add(ex.Message);
        }
        Warnings = string.Join(Environment.NewLine, warnings);
        Changed?.Invoke(this, EventArgs.Empty);
        if (packsChanged) PacksChanged?.Invoke(this, EventArgs.Empty);
    }

    private void OnProfilesChanged(object? sender, EventArgs e) => Refresh();

    private void UpdateWatcher()
    {
        var directory = _profiles.Active.NodeDirectory;
        if (string.IsNullOrWhiteSpace(directory) || !Directory.Exists(directory)) directory = null;
        if (string.Equals(directory, _watchedDirectory, StringComparison.OrdinalIgnoreCase)) return;
        _watcher?.Dispose();
        _watcher = null;
        _watchedDirectory = null;
        if (directory is null) return;
        var watcher = new FileSystemWatcher(directory)
        {
            IncludeSubdirectories = true, // the packs' folders
            NotifyFilter = NotifyFilters.FileName | NotifyFilters.DirectoryName | NotifyFilters.LastWrite | NotifyFilters.Size
        };
        watcher.Changed += OnFilesChanged;
        watcher.Created += OnFilesChanged;
        watcher.Deleted += OnFilesChanged;
        watcher.Renamed += OnFilesChanged;
        watcher.Error += (_, _) => ScheduleRefresh(); // too many changes at once: some were not reported
        try { watcher.EnableRaisingEvents = true; }
        catch
        {
            watcher.Dispose();
            throw;
        }
        _watcher = watcher;
        _watchedDirectory = directory;
    }

    private void OnFilesChanged(object sender, FileSystemEventArgs e)
    {
        // A node definition, a pack's file, or a whole pack folder that was moved in, renamed or deleted.
        var direct = Path.GetDirectoryName(e.Name) is null or "";
        if (!(direct && (e.ChangeType != WatcherChangeTypes.Changed || Path.GetExtension(e.Name) is { } extension && extension.Equals(".json", StringComparison.OrdinalIgnoreCase))) &&
            !string.Equals(Path.GetFileName(e.Name), NodePackFile.FileName, StringComparison.OrdinalIgnoreCase) &&
            Path.GetExtension(e.Name)?.ToLowerInvariant() is not (".lsl" or ".dll")) return;
        ScheduleRefresh();
    }

    private void ScheduleRefresh()
    {
        if (Interlocked.Exchange(ref _refreshScheduled, 1) != 0) return;
        Dispatcher.UIThread.Post(() => DispatcherTimer.RunOnce(() =>
        {
            Interlocked.Exchange(ref _refreshScheduled, 0);
            Refresh();
        }, TimeSpan.FromMilliseconds(300)));
    }

    public void Dispose()
    {
        _disposed = true;
        _profiles.Changed -= OnProfilesChanged;
        _watcher?.Dispose();
        _watcher = null;
    }
}
