using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Assets;

// Merges the Core tag list shipped with Libra and the active project's
// Project.tags.json (in its group library folder). Reloaded at startup, when
// the active project changes, and when the project list file changes on disk.
public sealed class TagCatalog : IDisposable
{
    public const string ProjectFileName = "Project.tags.json";
    private static LibraTagRegistry _current = LoadCore(out _) is { } core ? LibraTagRegistry.Merge([core]) : LibraTagRegistry.Empty;
    private readonly TeamProfilesService _profiles;
    private FileSystemWatcher? _watcher;
    private string? _watchedDirectory;
    private int _refreshScheduled;
    private bool _disposed;

    // The editor's catalog (set by the first catalog created); pickers add tags through it.
    public static TagCatalog? Shared { get; private set; }

    // The registry the last created catalog loaded (Core only until then).
    public static LibraTagRegistry Current => Volatile.Read(ref _current);
    public LibraTagRegistry Registry { get; private set; } = Current;
    public string Warnings => string.Join(Environment.NewLine, Registry.Diagnostics);
    public string? ProjectFile => _profiles.Active.GroupDirectory is { Length: > 0 } directory ? Path.Combine(directory, ProjectFileName) : null;
    public event EventHandler? Changed;

    public TagCatalog(TeamProfilesService profiles)
    {
        _profiles = profiles;
        _profiles.Changed += OnProfilesChanged;
        Shared ??= this;
        Refresh();
    }

    public static LibraTagList LoadCore(out string source)
    {
        source = "Core.tags.json";
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Tags", source);
        try
        {
            if (File.Exists(path)) return LibraTagList.Parse(source, File.ReadAllBytes(path));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        using var stream = BuiltInAssets.Open("Tags", "Core.tags");
        using var memory = new MemoryStream();
        stream.CopyTo(memory);
        return LibraTagList.Parse(source, memory.ToArray());
    }

    public void Refresh()
    {
        if (_disposed) return;
        var lists = new List<LibraTagList> { LoadCore(out _) };
        var extra = new List<string>();
        if (ProjectFile is { } project && File.Exists(project))
        {
            try { lists.Add(LibraTagList.Parse(ProjectFileName, File.ReadAllBytes(project))); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { extra.Add($"{ProjectFileName}: {ex.Message}"); }
        }
        var registry = LibraTagRegistry.Merge(lists);
        if (extra.Count > 0) registry = LibraTagRegistry.Merge([.. lists, new LibraTagList(ProjectFileName, [], [], extra)]);
        Registry = registry;
        Volatile.Write(ref _current, registry);
        try { UpdateWatcher(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException) { }
        Changed?.Invoke(this, EventArgs.Empty);
    }

    // Adds a tag to the project list ("Add tag" in the picker). The tag is checked
    // before anything is written; Core tags never need adding.
    public void AddProjectTag(string tag, string description = "")
    {
        tag = tag ?? string.Empty;
        if (LibraTag.Error(tag) is { } error) throw new ArgumentException(error, nameof(tag));
        if (Registry.Contains(tag)) return;
        var file = ProjectFile ?? throw new InvalidOperationException("Set the project's group library folder before adding project tags.");
        var existing = File.Exists(file) ? LibraTagList.Parse(ProjectFileName, File.ReadAllBytes(file)) : new LibraTagList(ProjectFileName, [], [], []);
        if (existing.Diagnostics.Count > 0)
            throw new InvalidDataException("Fix the project tag list before adding tags: " + existing.Diagnostics[0]);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        var temporary = file + ".tmp";
        File.WriteAllText(temporary, LibraTagList.Serialize([.. existing.Tags, new LibraTagEntry(tag, description.Trim(), ProjectFileName)], existing.Redirects));
        File.Move(temporary, file, overwrite: true);
        Refresh();
    }

    private void OnProfilesChanged(object? sender, EventArgs e) => Refresh();

    private void UpdateWatcher()
    {
        var directory = _profiles.Active.GroupDirectory;
        if (string.IsNullOrWhiteSpace(directory) || !Directory.Exists(directory)) directory = null;
        if (string.Equals(directory, _watchedDirectory, StringComparison.OrdinalIgnoreCase)) return;
        _watcher?.Dispose();
        _watcher = null;
        _watchedDirectory = null;
        if (directory is null) return;
        var watcher = new FileSystemWatcher(directory, ProjectFileName)
        {
            NotifyFilter = NotifyFilters.FileName | NotifyFilters.LastWrite | NotifyFilters.Size
        };
        watcher.Changed += OnFileChanged;
        watcher.Created += OnFileChanged;
        watcher.Deleted += OnFileChanged;
        watcher.Renamed += OnFileChanged;
        watcher.EnableRaisingEvents = true;
        _watcher = watcher;
        _watchedDirectory = directory;
    }

    private void OnFileChanged(object sender, FileSystemEventArgs e)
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
        if (ReferenceEquals(Shared, this)) Shared = null;
        _profiles.Changed -= OnProfilesChanged;
        _watcher?.Dispose();
        _watcher = null;
    }
}
