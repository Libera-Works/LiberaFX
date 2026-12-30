using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia.Threading;
using LiberaFx.Services.Project;
using LiberaFx.Services.Recovery;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

/// <summary>
/// #575: keeps a copy of every open project with unsaved changes. The UI thread only takes hold of the project's content, which does
/// not change any more; one queue in the background writes and deletes, in order. A copy goes when its project is saved or closed,
/// or counts as saved again (<c>IsDirty</c>).
/// </summary>
internal sealed class RecoveryCopies : IDisposable
{
    private readonly MainViewModel _main;
    private readonly RecoveryStore _store;
    private readonly RecoverySettingsService _settings;
    private readonly DispatcherTimer _timer = new();
    private readonly Dictionary<GraphDocumentViewModel, Entry> _entries = [];
    private Task _queue = Task.CompletedTask;
    private bool _toldFailure;
    private bool _ended;

    private sealed class Entry
    {
        public string Id { get; } = Guid.NewGuid().ToString("N");
        public object? Written;       // the state that the copy holds
        public bool IsWriting;
        public int Round;             // goes up when the copy is deleted: a write from before says nothing any more
        public RecoveryCopy? Before;  // restored from this one, which stays until this editor has a copy of its own
    }

    public RecoveryCopies(MainViewModel main, RecoveryStore store, RecoverySettingsService settings)
    {
        (_main, _store, _settings) = (main, store, settings);
        _main.Documents.CollectionChanged += OnDocumentsChanged;
        foreach (var document in _main.Documents) Add(document);
        _settings.PropertyChanged += OnSettingsChanged;
        _timer.Tick += (_, _) => CopyChanged();
        ApplySettings();
        WriteOpenFiles();
    }

    public RecoveryStore Store => _store;

    /// <summary>Everything that was asked for until now is written or deleted.</summary>
    public async Task Settled()
    {
        // The end of one task may ask for the next: a new copy lets the one before go.
        for (Task? seen = null; seen != _queue;) await (seen = _queue);
    }

    /// <summary>A copy of each project that has unsaved changes and changed since its last copy.</summary>
    public void CopyChanged()
    {
        if (!_settings.IsOn) return;
        foreach (var document in _main.Documents.Where(document => document.IsDirty).ToArray()) Copy(document);
    }

    /// <summary><paramref name="document"/> was restored from <paramref name="copy"/>, which goes when a new copy is written. That
    /// happens now, also when the copies are switched off: the work would be nowhere else.</summary>
    public void Adopt(GraphDocumentViewModel document, RecoveryCopy copy)
    {
        _entries[document].Before = copy;
        Copy(document);
    }

    private void Copy(GraphDocumentViewModel document)
    {
        var entry = _entries[document];
        var history = document.Workspace.History;
        var state = (history.TimelineRevisionId, history.CurrentNodeId, document.Workspace.AssetId, document.FileKey);
        if (_ended || entry.IsWriting || state.Equals(entry.Written)) return;
        var (content, name, round) = (ProjectContent.Of(document.Workspace), document.FileName, entry.Round);
        entry.IsWriting = true;
        Enqueue(() => _store.Write(entry.Id, name, content.File, ProjectFileService.Write(content.InFolderOf(null)).Bytes), error =>
        {
            entry.IsWriting = false;
            if (error is not null || round != entry.Round) return;
            entry.Written = state;
            _toldFailure = false;
            DeleteBefore(entry);
        });
    }

    private void Forget(Entry entry)
    {
        entry.Round++;
        entry.Written = null;
        Enqueue(() => _store.Delete(entry.Id));
        DeleteBefore(entry);
    }

    private void DeleteBefore(Entry entry)
    {
        if (entry.Before is not { } before) return;
        entry.Before = null;
        Enqueue(() => _store.Delete(before));
    }

    // A failure never stops the editing: it is said once, and the next interval tries again.
    private void Enqueue(Action work, Action<Exception?>? done = null) => _queue = Run(_queue, work, done);

    private async Task Run(Task before, Action work, Action<Exception?>? done)
    {
        await before;
        Exception? failed = null;
        try { await Task.Run(work); }
        catch (Exception error) { failed = error; }
        if (failed is not null && !_toldFailure)
        {
            _toldFailure = true;
            _main.SayRecoveryFailed(failed.Message);
        }
        done?.Invoke(failed);
    }

    private void OnDocumentsChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        foreach (var document in _entries.Keys.Except(_main.Documents).ToArray())
        {
            document.PropertyChanged -= OnDocumentChanged;
            _entries.Remove(document, out var entry);
            Forget(entry!);
        }
        foreach (var document in _main.Documents.Where(document => !_entries.ContainsKey(document))) Add(document);
        WriteOpenFiles();
    }

    private void Add(GraphDocumentViewModel document)
    {
        _entries.Add(document, new());
        document.PropertyChanged += OnDocumentChanged;
    }

    private void OnDocumentChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (sender is not GraphDocumentViewModel document || _ended) return;
        if (e.PropertyName == nameof(GraphDocumentViewModel.IsDirty) && !document.IsDirty) Forget(_entries[document]);
        if (e.PropertyName == nameof(GraphDocumentViewModel.FileKey)) WriteOpenFiles();
    }

    private void WriteOpenFiles()
    {
        if (_ended) return;
        var files = _main.Documents.Select(document => document.Workspace.ProjectFilePath).OfType<string>().ToArray();
        Enqueue(() => _store.WriteOpenFiles(files));
    }

    private void OnSettingsChanged(object? sender, PropertyChangedEventArgs e) => ApplySettings();

    private void ApplySettings()
    {
        var turnedOff = _timer.IsEnabled && !_settings.IsOn;
        if (_timer.Interval != _settings.Interval) _timer.Interval = _settings.Interval;
        _timer.IsEnabled = _settings.IsOn;
        if (turnedOff) foreach (var entry in _entries.Values.Where(entry => entry.Before is null)) Forget(entry);
    }

    /// <summary>The editor ends in order: its projects are saved, or the author does not want them.</summary>
    public void CompleteCleanExit()
    {
        Stop();
        // The queue may still wait for this thread: what it has not begun is not wanted any more, and the store takes one call at a time.
        foreach (var before in _entries.Values.Select(entry => entry.Before).OfType<RecoveryCopy>()) TryNow(() => _store.Delete(before));
        TryNow(_store.CompleteCleanExit);

        static void TryNow(Action work)
        {
            try { work(); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException)
            { System.Diagnostics.Trace.TraceWarning("Could not remove recovery copies: {0}", error.Message); }
        }
    }

    private void Stop()
    {
        _ended = true;
        _timer.Stop();
        _main.Documents.CollectionChanged -= OnDocumentsChanged;
        _settings.PropertyChanged -= OnSettingsChanged;
        foreach (var document in _entries.Keys) document.PropertyChanged -= OnDocumentChanged;
    }

    public void Dispose()
    {
        Stop();
        _store.Dispose();
    }
}
