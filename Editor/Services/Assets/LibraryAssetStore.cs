using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Services.Assets;

/// <summary>What every library asset carries (docs/design/shared-libraries.md §1.1).</summary>
public interface ILibraryAsset
{
    int FormatVersion { get; }
    Guid Id { get; }
    string Name { get; }
    long Revision { get; }
    bool Locked { get; }
}

/// <summary>How a kind writes its assets when it is not plain JSON.</summary>
/// <param name="Noun">What the messages call it.</param>
public sealed record LibraryAssetForm<TAsset>(string Noun, Func<TAsset, byte[]> Serialize, Func<Stream, TAsset> Read);

/// <summary>
/// #215/#227: the library store of every kind, Graph Groups too: one file per asset
/// named <c>&lt;id:N&gt;&lt;extension&gt;</c> in the library folder, saves checked against the expected revision, the
/// previous revision archived under <c>.versions/&lt;id&gt;/</c> and never replaced by another one, whole files only
/// (<see cref="WholeFile"/>) under a lock file, and a locked asset is read-only.
/// </summary>
public sealed class LibraryAssetStore<TAsset> where TAsset : class, ILibraryAsset
{
    private const long MaxFileBytes = 16 * 1024 * 1024;
    private readonly string _directory;
    private readonly string _extension;
    private readonly Action<TAsset> _validate;
    private readonly Func<TAsset, long, bool, TAsset> _withRevision;
    private readonly LibraryAssetForm<TAsset>? _form;
    private readonly string _noun;
    internal static readonly JsonSerializerOptions Options = new()
    {
        Converters = { new JsonStringEnumConverter() },
        WriteIndented = true
    };

    /// <param name="withRevision">A copy of the asset with the given revision and lock state.</param>
    /// <param name="form">Null: the asset as JSON.</param>
    public LibraryAssetStore(string directory, string extension, Action<TAsset> validate, Func<TAsset, long, bool, TAsset> withRevision,
        LibraryAssetForm<TAsset>? form = null)
    {
        if (string.IsNullOrWhiteSpace(directory) || !Path.IsPathFullyQualified(directory))
            throw new ArgumentException("An absolute library directory is required.", nameof(directory));
        _directory = Path.GetFullPath(directory);
        _extension = extension;
        _validate = validate;
        _withRevision = withRevision;
        _form = form;
        _noun = form?.Noun ?? "library";
    }

    public string LibraryDirectory => _directory;

    /// <summary>Loads from the first of the folders that has the asset, each asset once; throws when none has it.</summary>
    internal static Func<Guid, TAsset?> Loader(IEnumerable<string> directories, Func<string, LibraryAssetStore<TAsset>> open, string kind)
    {
        var stores = directories.Where(directory => !string.IsNullOrWhiteSpace(directory)).Select(directory => open(Path.GetFullPath(directory))).ToArray();
        var cache = new Dictionary<Guid, TAsset>();
        return id =>
        {
            if (cache.TryGetValue(id, out var found)) return found;
            foreach (var store in stores)
                if (store.Exists(id)) return cache[id] = store.Load(id);
            throw new InvalidDataException($"{kind} library asset {id} was not found. Set the library folder, or use the embedded copies.");
        };
    }

    public IReadOnlyList<TAsset> LoadAll(out IReadOnlyList<string> warnings)
    {
        var assets = new List<TAsset>();
        var errors = new List<string>();
        if (Directory.Exists(_directory))
        {
            foreach (var path in Directory.EnumerateFiles(_directory, "*" + _extension,
                         new EnumerationOptions { AttributesToSkip = FileAttributes.ReparsePoint })
                     .OrderBy(path => path, StringComparer.OrdinalIgnoreCase))
            {
                try
                {
                    var asset = Read(path);
                    if (!Path.GetFileName(path).Equals(asset.Id.ToString("N") + _extension, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("Filename does not match the asset ID.");
                    assets.Add(asset);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException or ArgumentException)
                {
                    errors.Add($"{Path.GetFileName(path)}: {ex.Message}");
                }
            }
        }
        warnings = errors.AsReadOnly();
        return assets.AsReadOnly();
    }

    public bool Exists(Guid id) => id != Guid.Empty && File.Exists(PathFor(id));

    public TAsset Load(Guid id)
    {
        var asset = Read(PathFor(id));
        if (asset.Id != id) throw new InvalidDataException($"The ID of the {_noun} asset does not match the filename.");
        return asset;
    }

    public TAsset LoadRevision(Guid id, long revision)
    {
        if (revision < 1) throw new ArgumentOutOfRangeException(nameof(revision));
        var current = Load(id);
        if (current.Revision == revision) return current;
        var archived = Read(Path.Combine(_directory, ".versions", id.ToString("N"), $"{revision}{_extension}"));
        if (archived.Id != id || archived.Revision != revision)
            throw new InvalidDataException($"The archived {_noun} revision does not match the requested ID.");
        return archived;
    }

    /// <summary>Writes a new asset (revision 1). Its id must be new.</summary>
    public TAsset Create(TAsset asset)
    {
        if (asset.Id == Guid.Empty || asset.Revision != 1 || asset.Locked) throw new ArgumentException("A new library asset has a new ID and revision 1.");
        _validate(asset);
        using var guard = Lock(asset.Id);
        if (File.Exists(PathFor(asset.Id))) throw new InvalidOperationException("A library asset with this ID already exists.");
        Write(asset, false);
        return asset;
    }

    /// <summary>Saves <paramref name="updated"/> (its revision is ignored) over the current asset as the next revision.</summary>
    /// <param name="keep">What the next revision takes over from the current one.</param>
    public TAsset Save(TAsset updated, long expectedRevision, Func<TAsset, TAsset, TAsset>? keep = null)
    {
        using var guard = Lock(updated.Id);
        var current = Load(updated.Id);
        if (current.Locked) throw new InvalidOperationException($"The {_noun} asset is locked.");
        if (current.Revision != expectedRevision) throw new InvalidOperationException($"The {_noun} asset changed; reload it first.");
        var next = _withRevision(updated, checked(current.Revision + 1), false);
        if (keep is not null) next = keep(current, next);
        _validate(next);
        Archive(current);
        Write(next, true);
        return next;
    }

    public TAsset SetLocked(Guid id, bool locked)
    {
        using var guard = Lock(id);
        var current = Load(id);
        if (current.Locked == locked) return current;
        var updated = _withRevision(current, current.Revision, locked);
        Write(updated, true);
        return updated;
    }

    public byte[] Serialize(TAsset asset)
    {
        if (_form is not null) return _form.Serialize(asset);
        _validate(asset);
        var bytes = JsonSerializer.SerializeToUtf8Bytes(asset, Options);
        if (bytes.LongLength > MaxFileBytes) throw new InvalidDataException("Library asset is too large.");
        return bytes;
    }

    private TAsset Read(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (_form is not null) return _form.Read(stream);
        if (stream.Length > MaxFileBytes) throw new InvalidDataException("Library asset is too large.");
        TAsset asset;
        try
        {
            var bytes = new byte[stream.Length];
            stream.ReadExactly(bytes);
            asset = JsonSerializer.Deserialize<TAsset>(Project.FileConversion.Convert(bytes).Bytes.Span, Options) ?? throw new InvalidDataException("Library asset is empty.");
        }
        catch (JsonException ex)
        {
            throw new InvalidDataException("Library asset contains invalid JSON.", ex);
        }
        _validate(asset);
        return asset;
    }

    private void Write(TAsset asset, bool overwrite) => WholeFile.Write(PathFor(asset.Id), Serialize(asset), overwrite, safe: true);

    private void Archive(TAsset asset)
    {
        var path = Path.Combine(_directory, ".versions", asset.Id.ToString("N"), $"{asset.Revision}{_extension}");
        if (File.Exists(path))
        {
            // Archived by an earlier save that then failed. Another content with this number comes from another history: it must not get lost.
            // Compared as they are saved: in memory some ids, those of curve keys, are new after each reading.
            if (!Serialize(Read(path)).AsSpan().SequenceEqual(Serialize(asset)))
                throw new InvalidDataException($"The saved {_noun} revision conflicts with the current asset.");
            return;
        }
        WholeFile.Write(path, Serialize(asset), false, safe: true);
    }

    private FileStream Lock(Guid id)
    {
        if (id == Guid.Empty) throw new ArgumentException("A library asset ID is required.", nameof(id));
        Directory.CreateDirectory(_directory);
        return new FileStream(Path.Combine(_directory, $".{id:N}.lock"), FileMode.OpenOrCreate,
            FileAccess.ReadWrite, FileShare.None);
    }

    internal string PathFor(Guid id)
    {
        if (id == Guid.Empty) throw new ArgumentException("A library asset ID is required.", nameof(id));
        return Path.Combine(_directory, id.ToString("N") + _extension);
    }
}
