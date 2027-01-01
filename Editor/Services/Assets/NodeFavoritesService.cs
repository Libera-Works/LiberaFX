using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Assets;

public sealed class NodeFavoritesService
{
    public static NodeFavoritesService Shared { get; } = new(Path.Combine(AppDataDirectory.Root, "LiberaFx", "node-favorites.json"));
    private readonly string _path;
    private readonly HashSet<string> _favorites = new(StringComparer.Ordinal);
    public event EventHandler? Changed;
    public NodeFavoritesService(string path)
    {
        _path = path;
        _favorites.UnionWith((WholeFile.ReadJson<string[]>(path, 512 * 1024) ?? [])
            .Where(id => !string.IsNullOrWhiteSpace(id) && id.Length <= 512).Take(4096));
    }
    public bool Contains(string id) => _favorites.Contains(id);
    public void Toggle(string id)
    {
        var updated = _favorites.ToHashSet(StringComparer.Ordinal);
        if (!updated.Remove(id)) updated.Add(id);
        WholeFile.WriteJson(_path, updated.Order(StringComparer.Ordinal));
        _favorites.Clear();
        _favorites.UnionWith(updated);
        Changed?.Invoke(this, EventArgs.Empty);
    }
}
