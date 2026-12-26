using System.Text.Json;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Recovery;

/// <summary>#575: a copy of an unsaved project that an editor left behind.</summary>
/// <param name="Original">The project's file; null when it was never saved.</param>
/// <param name="OriginalTime">When that file was last written, at the time of the copy; null when there was none.</param>
/// <param name="Time">When the copy was written.</param>
public sealed record RecoveryCopy(string Folder, string Id, string Name, string? Original, DateTime? OriginalTime, DateTime Time)
{
    public string File => Path.Combine(Folder, Id + RecoveryStore.CopyExtension);
}

/// <summary>
/// #575: the copies of unsaved work, in the app data folder and never beside the author's files. Each running editor has a folder of
/// its own and holds a file in it open, so another editor sees which folders are left over from one that ended. For any thread.
/// </summary>
public sealed class RecoveryStore(string root) : IDisposable
{
    internal const string CopyExtension = ".lfxproj";
    private const string LockName = "in-use";
    private const string OpenName = "open.json";
    private static readonly StringComparer PathComparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
    private readonly object _sync = new();
    private readonly Dictionary<string, FileStream> _leftovers = new(StringComparer.Ordinal); // folders of ended editors, held so that one editor asks
    private string? _folder;
    private FileStream? _lock;
    private bool _closed; // what is still in the queue of an editor that ends must not make a new folder

    public static string DefaultRoot => Path.Combine(AppDataDirectory.Root, "LiberaFx", "Recovery");

    /// <summary>Replaces the copy <paramref name="id"/>. Ending in the middle leaves the copy before.</summary>
    public void Write(string id, string name, string? original, ReadOnlySpan<byte> project)
    {
        lock (_sync)
        {
            if (_closed) return;
            var folder = Open();
            var about = new About(name, original, TimeOf(original));
            Replace(Path.Combine(folder, id + ".json"), JsonSerializer.SerializeToUtf8Bytes(about));
            Replace(Path.Combine(folder, id + CopyExtension), project);
        }
    }

    public void Delete(string id)
    {
        lock (_sync)
            if (_folder is { } folder) DeleteFiles(folder, id);
    }

    /// <summary>Says which project files this editor has open.</summary>
    public void WriteOpenFiles(IReadOnlyCollection<string> files)
    {
        lock (_sync)
            if (!_closed) Replace(Path.Combine(Open(), OpenName), JsonSerializer.SerializeToUtf8Bytes(files));
    }

    /// <summary>The project files that other running editors have open.</summary>
    public IReadOnlySet<string> OpenElsewhere()
    {
        var files = new HashSet<string>(PathComparer);
        lock (_sync)
            foreach (var folder in Folders())
            {
                if (_leftovers.ContainsKey(folder)) continue;
                using var free = TryLock(folder);
                if (free is not null) continue;
                try { files.UnionWith(JsonSerializer.Deserialize<string[]>(File.ReadAllBytes(Path.Combine(folder, OpenName))) ?? []); }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException) { }
            }
        return files;
    }

    /// <summary>The copies of editors that ended without cleaning up, newest first. They stay with this editor until it ends.</summary>
    public IReadOnlyList<RecoveryCopy> TakeLeftovers()
    {
        var copies = new List<RecoveryCopy>();
        lock (_sync)
            foreach (var folder in Folders())
                try
                {
                    if (!_leftovers.ContainsKey(folder))
                    {
                        if (TryLock(folder) is not { } held) continue;
                        _leftovers.Add(folder, held);
                    }
                    var found = Directory.GetFiles(folder, "*" + CopyExtension).Select(file => Read(folder, file)).ToArray();
                    if (found.Length == 0) RemoveLeftover(folder);
                    copies.AddRange(found);
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                { System.Diagnostics.Trace.TraceWarning("Could not read recovery copies: {0}", error.Message); }
        return copies.OrderByDescending(copy => copy.Time).ToArray();
    }

    /// <summary>Deletes a copy of <see cref="TakeLeftovers"/>, and its folder with the last one.</summary>
    public void Delete(RecoveryCopy copy)
    {
        lock (_sync)
        {
            if (!_leftovers.ContainsKey(copy.Folder)) return;
            DeleteFiles(copy.Folder, copy.Id);
            if (!Directory.EnumerateFiles(copy.Folder, "*" + CopyExtension).Any()) RemoveLeftover(copy.Folder);
        }
    }

    /// <summary>The editor ends in order: nothing of it is left to restore.</summary>
    public void CompleteCleanExit()
    {
        lock (_sync)
        {
            _closed = true;
            if (_folder is not { } folder) return;
            _lock?.Dispose();
            (_folder, _lock) = (null, null);
            RemoveFolder(folder);
        }
    }

    public void Dispose()
    {
        lock (_sync)
        {
            _closed = true;
            _lock?.Dispose();
            (_folder, _lock) = (null, null);
            foreach (var held in _leftovers.Values) held.Dispose();
            _leftovers.Clear();
        }
    }

    internal static DateTime? TimeOf(string? file) => file is not null && File.Exists(file) ? File.GetLastWriteTimeUtc(file) : null;

    private string Open()
    {
        if (_folder is not null && Directory.Exists(_folder)) return _folder;
        _lock?.Dispose();
        (_folder, _lock) = (null, null);
        // Another editor that looks for leftovers can take the folder in the moment before it is locked: then a new one is made.
        for (var attempt = 0; ; attempt++)
        {
            var folder = Path.Combine(root, Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(folder);
            if (TryLock(folder) is { } held)
            {
                (_folder, _lock) = (folder, held);
                return folder;
            }
            if (attempt == 5) throw new IOException($"The recovery folder cannot be used: {root}");
        }
    }

    private IEnumerable<string> Folders()
    {
        try { return Directory.Exists(root) ? Directory.GetDirectories(root).Where(folder => folder != _folder).ToArray() : []; }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return []; }
    }

    // Null while another editor holds it.
    private static FileStream? TryLock(string folder)
    {
        try { return new FileStream(Path.Combine(folder, LockName), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return null; }
    }

    private static RecoveryCopy Read(string folder, string file)
    {
        var id = Path.GetFileNameWithoutExtension(file);
        About? about = null;
        try { about = JsonSerializer.Deserialize<About>(File.ReadAllBytes(Path.Combine(folder, id + ".json"))); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException) { }
        return new(folder, id, about?.Name ?? Path.GetFileName(file), about?.Original, about?.OriginalTime, File.GetLastWriteTimeUtc(file));
    }

    private static void Replace(string file, ReadOnlySpan<byte> bytes)
    {
        var temporary = file + ".tmp";
        using (var stream = new FileStream(temporary, FileMode.Create, FileAccess.Write, FileShare.None))
        {
            stream.Write(bytes);
            stream.Flush(flushToDisk: true);
        }
        File.Move(temporary, file, overwrite: true);
    }

    private static void DeleteFiles(string folder, string id)
    {
        File.Delete(Path.Combine(folder, id + CopyExtension));
        File.Delete(Path.Combine(folder, id + ".json"));
    }

    private void RemoveLeftover(string folder)
    {
        if (_leftovers.Remove(folder, out var held)) held.Dispose();
        RemoveFolder(folder);
    }

    private static void RemoveFolder(string folder)
    {
        try { Directory.Delete(folder, recursive: true); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        { System.Diagnostics.Trace.TraceWarning("Could not remove a recovery folder: {0}", error.Message); }
    }

    private sealed record About(string Name, string? Original, DateTime? OriginalTime);
}
