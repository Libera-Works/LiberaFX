using Avalonia.Media;
using Avalonia.Media.Imaging;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;

namespace LiberaFx.Services.Assets;

/// <summary>
/// #481: the pictures that connected engines have of their own assets, for the cards that name them. The editor draws none itself.
/// A picture is asked for when a card shows it, one at a time, and once for each connection. It stays when the engine
/// disconnects and when the graph closes, until the editor closes. Used on the UI thread only.
/// </summary>
internal sealed class EngineThumbnails
{
    public const int MaximumKept = 256, Side = 128;
    public static EngineThumbnails Shared { get; } = new();

    /// <summary>An engine that can send pictures now.</summary>
    public sealed record Connection(Guid Client, string Engine, Models.Resources.EngineProjectIdentity? Project = null);

    private sealed class Entry(Bitmap picture)
    {
        public Bitmap Picture = picture;
        public long Used;
    }

    private readonly Dictionary<(string Engine, string Asset), Entry> _pictures = [];
    private readonly HashSet<(Guid Client, string Asset)> _asked = [];
    private readonly Dictionary<object, EngineAssetUse[]> _wanted = [];
    private Func<IReadOnlyList<Connection>> _engines = () => [];
    private Func<Connection, string, Task<EngineAssetThumbnail>>? _fetch;
    private IReadOnlyList<Connection> _known = [];
    private object? _source;
    private long _use;
    private bool _running;

    /// <summary>A picture came, or another engine is connected.</summary>
    public event Action? Changed;

    /// <summary>The open editor says which engines are connected and how to ask one.</summary>
    public void Use(object source, Func<IReadOnlyList<Connection>> engines, Func<Connection, string, Task<EngineAssetThumbnail>> fetch) =>
        (_source, _engines, _fetch) = (source, engines, fetch);

    public void Leave(object source)
    {
        if (!ReferenceEquals(_source, source)) return;
        (_source, _engines, _fetch) = (null, () => [], null);
    }

    /// <summary>Engines connected or disconnected, or one told its project.</summary>
    public void EnginesChanged()
    {
        var engines = _engines();
        // The editor says this with every report of an engine; the cards care only about who is there.
        if (engines.SequenceEqual(_known)) return;
        _known = engines;
        var clients = engines.Select(engine => engine.Client).ToHashSet();
        _asked.RemoveWhere(item => !clients.Contains(item.Client));
        Changed?.Invoke();
    }

    /// <summary>The picture of a connected engine, else the one that an engine sent before; null when there is none.</summary>
    public IImage? Get(EngineAssetUse asset)
    {
        foreach (var engine in _engines())
            if (asset.In(engine.Engine, engine.Project) is { } name && Kept(engine.Engine, name) is { } picture) return picture;
        foreach (var engine in EngineTargets.Definitions)
            if (asset.In(engine.Id, null) is { } name && Kept(engine.Id, name) is { } picture) return picture;
        return null;
    }

    private Bitmap? Kept(string engine, string asset)
    {
        if (!_pictures.TryGetValue((engine, asset), out var entry)) return null;
        entry.Used = ++_use;
        return entry.Picture;
    }

    /// <summary>The assets that <paramref name="view"/> shows now; an empty list when it closes. It returns at once.</summary>
    public void Ask(object view, IEnumerable<EngineAssetUse> assets)
    {
        EngineAssetUse[] wanted = [.. assets];
        if (wanted.Length == 0) { _wanted.Remove(view); return; }
        _wanted[view] = wanted;
        if (_running || Next() is null) return;
        _running = true;
        _ = FetchAsync();
    }

    // The first connected engine that has the asset sends it; the next one is asked only when that one has no picture.
    private (Connection Engine, string Asset)? Next()
    {
        if (_fetch is null) return null;
        var engines = _engines();
        if (engines.Count == 0) return null;
        foreach (var asset in _wanted.Values.SelectMany(assets => assets))
            foreach (var engine in engines)
            {
                if (asset.In(engine.Engine, engine.Project) is not { } name) continue;
                if (!_asked.Contains((engine.Client, name))) return (engine, name);
                if (_pictures.ContainsKey((engine.Engine, name))) break;
            }
        return null;
    }

    private async Task FetchAsync()
    {
        try
        {
            // What is in view is looked up again for each picture: after scrolling, the old cards wait no longer.
            while (Next() is var (engine, asset) && _fetch is { } fetch)
            {
                _asked.Add((engine.Client, asset));
                Bitmap picture;
                try
                {
                    var sent = await fetch(engine, asset);
                    picture = await Task.Run(() =>
                    {
                        using var stream = new MemoryStream(sent.Image, writable: false);
                        return new Bitmap(stream);
                    });
                }
                // No picture of this asset, or no engine any more: the card keeps its icon.
                catch (Exception error) when (error is OperationCanceledException or IOException or InvalidDataException or InvalidOperationException or
                    ArgumentException or TimeoutException or FormatException or KeyNotFoundException) { continue; }
                // A card may still show the picture that is replaced or forgotten here, so it is left to the garbage collector.
                _pictures[(engine.Engine, asset)] = new(picture) { Used = ++_use };
                if (_pictures.Count > MaximumKept) Forget();
                Changed?.Invoke();
            }
        }
        finally { _running = false; }
    }

    private void Forget()
    {
        var oldest = _pictures.MinBy(item => item.Value.Used).Key;
        _pictures.Remove(oldest);
        _asked.RemoveWhere(item => item.Asset == oldest.Asset);
    }

    internal void Clear()
    {
        _pictures.Clear();
        _asked.Clear();
    }
}
