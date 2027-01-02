using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Assets;

public sealed class NodeDefinitionCatalog : IDisposable
{
    private readonly TeamProfilesService _profiles;
    private readonly FolderWatch _watch;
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
        _watch = new("*", Refresh, withFolders: true, Concerns); // with the packs' folders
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
        try { _watch.Watch(_profiles.Active.NodeDirectory); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            warnings.Add(ex.Message);
        }
        Warnings = string.Join(Environment.NewLine, warnings);
        Changed?.Invoke(this, EventArgs.Empty);
        if (packsChanged) PacksChanged?.Invoke(this, EventArgs.Empty);
    }

    private void OnProfilesChanged(object? sender, EventArgs e) => Refresh();

    // A node definition, also one of a pack, a pack's file, or a whole pack folder or its "nodes" that was moved in, renamed or deleted.
    private static bool Concerns(FileSystemEventArgs e)
    {
        bool IsNodes(string? path) => string.Equals(Path.GetFileName(path), NodePackFile.NodesFolder, StringComparison.OrdinalIgnoreCase);
        var direct = Path.GetDirectoryName(e.Name) is null or "";
        return direct && (e.ChangeType != WatcherChangeTypes.Changed || string.Equals(Path.GetExtension(e.Name), ".json", StringComparison.OrdinalIgnoreCase)) ||
            string.Equals(Path.GetFileName(e.Name), NodePackFile.FileName, StringComparison.OrdinalIgnoreCase) ||
            IsNodes(Path.GetDirectoryName(e.Name)) || IsNodes(e.Name) && e.ChangeType != WatcherChangeTypes.Changed ||
            Path.GetExtension(e.Name)?.ToLowerInvariant() is ".lsl" or ".dll";
    }

    public void Dispose()
    {
        _disposed = true;
        _profiles.Changed -= OnProfilesChanged;
        _watch.Dispose();
    }
}
