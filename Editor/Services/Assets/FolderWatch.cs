using Avalonia.Threading;

namespace LiberaFx.Services.Assets;

/// <summary>
/// Tells a catalog that files in its folder changed, once for many changes at a time and in the editor's own thread. Too many changes at once,
/// or a folder that went away and came back, lose reports: then the catalog reads everything again too, and the folder is watched anew.
/// </summary>
internal sealed class FolderWatch(string filter, Action refresh, bool withFolders = false, Func<FileSystemEventArgs, bool>? concerns = null) : IDisposable
{
    private FileSystemWatcher? _watcher;
    private volatile FileSystemWatcher? _failed;
    private string? _folder;
    private int _scheduled;
    private bool _disposed;

    /// <summary>Call it in every refresh. Null, empty or a folder that does not exist: nothing is watched.</summary>
    public void Watch(string? folder)
    {
        if (_disposed) return;
        if (string.IsNullOrWhiteSpace(folder) || !Directory.Exists(folder)) folder = null;
        var failed = _watcher is not null && ReferenceEquals(_failed, _watcher);
        if (!failed && string.Equals(folder, _folder, StringComparison.OrdinalIgnoreCase)) return;
        _watcher?.Dispose();
        (_watcher, _folder, _failed) = (null, null, null);
        if (folder is null) return;
        var watcher = new FileSystemWatcher(folder, filter)
        {
            IncludeSubdirectories = withFolders,
            NotifyFilter = NotifyFilters.FileName | NotifyFilters.LastWrite | NotifyFilters.Size | (withFolders ? NotifyFilters.DirectoryName : 0)
        };
        watcher.Changed += Report;
        watcher.Created += Report;
        watcher.Deleted += Report;
        watcher.Renamed += Report;
        watcher.Error += (_, _) => { _failed = watcher; Schedule(); };
        try { watcher.EnableRaisingEvents = true; }
        catch { watcher.Dispose(); throw; }
        (_watcher, _folder) = (watcher, folder);
    }

    private void Report(object sender, FileSystemEventArgs e)
    {
        if (concerns?.Invoke(e) ?? true) Schedule();
    }

    private void Schedule()
    {
        if (Interlocked.Exchange(ref _scheduled, 1) != 0) return;
        Dispatcher.UIThread.Post(() => DispatcherTimer.RunOnce(() =>
        {
            Interlocked.Exchange(ref _scheduled, 0);
            if (!_disposed) refresh();
        }, TimeSpan.FromMilliseconds(300)));
    }

    public void Dispose()
    {
        _disposed = true;
        _watcher?.Dispose();
        _watcher = null;
    }
}
