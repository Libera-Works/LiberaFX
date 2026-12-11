using System.Collections.Concurrent;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Assets;

/// <summary>
/// #117 (docs/design/missing-assets.md): what connected engines said about engine asset paths. The editor cannot see
/// an engine's content on its own, so an engine path is Unverified until an engine of that kind answers: asset
/// details for the path (present) or an error reply (missing). Answers last for the editor session; a path is asked
/// again when <see cref="Forget"/> clears it (after a reassign or a reconnect).
/// </summary>
public sealed class EngineAssetPresence
{
    public static EngineAssetPresence Shared { get; } = new();

    private readonly ConcurrentDictionary<string, bool> _answers = new(StringComparer.Ordinal);

    public event EventHandler? Changed;

    public bool? Lookup(string path) => _answers.TryGetValue(path, out var present) ? present : null;

    public void Record(string path, bool present)
    {
        if (_answers.TryGetValue(path, out var known) && known == present) return;
        _answers[path] = present;
        Changed?.Invoke(this, EventArgs.Empty);
    }

    public void Forget()
    {
        if (_answers.IsEmpty) return;
        _answers.Clear();
        Changed?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>
    /// Whether an engine could hold <paramref name="path"/>: its definition's path prefix matches, or it has none and
    /// no other engine's prefix matches.
    /// </summary>
    public static bool MayHold(EngineDefinition engine, string path) =>
        engine.PathPrefix is { } prefix
            ? path.StartsWith(prefix, StringComparison.Ordinal)
            : !EngineTargets.Definitions.Any(other => other.PathPrefix is { } otherPrefix &&
                                                      path.StartsWith(otherPrefix, StringComparison.Ordinal));

    /// <summary>
    /// Asks the connected engines about the engine paths not answered yet. Present when any engine that may hold the
    /// path has it; missing when every such engine replied with an error; a timeout or disconnect leaves it unverified.
    /// </summary>
    public async Task CheckAsync(PreviewAssetStore assets, IReadOnlyList<(Guid ClientId, string Engine)> peers,
        IEnumerable<string> paths, CancellationToken cancellation = default)
    {
        foreach (var path in paths.Where(MissingAssets.IsEnginePath).Distinct(StringComparer.Ordinal).Take(256).ToArray())
        {
            if (Lookup(path) is not null) continue;
            var asked = 0;
            var refused = 0;
            foreach (var peer in peers)
            {
                if (EngineTargets.Find(peer.Engine) is not { } engine || !MayHold(engine, path)) continue;
                asked++;
                try
                {
                    await assets.DetailsAsync(path, peer.ClientId, cancellation);
                    Record(path, true);
                    break;
                }
                catch (InvalidOperationException) { refused++; }
                catch (Exception exception) when (exception is TimeoutException or IOException or InvalidDataException or ArgumentException) { } // this peer could not answer: ask the next one
            }
            if (asked > 0 && refused == asked) Record(path, false);
        }
    }
}
