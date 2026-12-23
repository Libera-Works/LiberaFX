using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;

namespace LiberaFx.Services.Settings;

/// <summary>#357: how the small pictures on nodes look at first, for this user in every project.</summary>
public sealed class NodePictureSettingsService : ObservableObject
{
    public static NodePictureSettingsService Shared { get; } = new(Path.Combine(AppDataDirectory.Root, "LiberaFx", "node-pictures.json"));
    private readonly string _path;
    private bool _opaque = true;
    private Dictionary<string, bool> _open = new(StringComparer.Ordinal);
    private string _status = "";

    internal NodePictureSettingsService(string path)
    {
        _path = path;
        try
        {
            if (File.Exists(_path) && new FileInfo(_path).Length <= 65536 &&
                JsonSerializer.Deserialize<Settings>(File.ReadAllText(_path)) is { } settings)
                (_opaque, _open) = (settings.OpaqueSingleValues, new(settings.Open ?? [], StringComparer.Ordinal));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        { System.Diagnostics.Trace.TraceWarning("Could not read the node picture settings: {0}", error.Message); }
    }

    /// <summary>A single value is an opaque grey, 0 black and 1 white; false: the smaller it is, the more transparent.</summary>
    public bool OpaqueSingleValues
    {
        get => _opaque;
        set
        {
            if (value == _opaque) return;
            Save(new(value, _open));
            OnPropertyChanged(nameof(OpaqueSingleValues));
            OnPropertyChanged(nameof(SingleValueLook));
            OnPropertyChanged(nameof(Status));
        }
    }

    /// <summary>The same as a place in the list of the settings page: 0 opaque, 1 transparent.</summary>
    public int SingleValueLook
    {
        get => _opaque ? 0 : 1;
        set { if (value is 0 or 1) OpaqueSingleValues = value == 0; }
    }

    public string Status => _status;

    /// <summary>#363: whether cards of this kind show the picture of what they refer to; <paramref name="first"/> until the user folds or opens one.</summary>
    public bool IsOpen(string kind, bool first) => _open.GetValueOrDefault(kind, first);

    /// <summary>Folds or opens the pictures of all cards of this kind.</summary>
    public void SetOpen(string kind, bool open)
    {
        if (_open.TryGetValue(kind, out var known) && known == open) return;
        Save(new(_opaque, new(_open, StringComparer.Ordinal) { [kind] = open }));
        OnPropertyChanged(OpenPictures);
        OnPropertyChanged(nameof(Status));
    }

    /// <summary>The name in PropertyChanged when a kind of card was folded or opened.</summary>
    public const string OpenPictures = nameof(OpenPictures);

    // What cannot be saved is not used either: the status says why.
    private void Save(Settings settings)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(_path)!);
            File.WriteAllText(_path + ".tmp", JsonSerializer.Serialize(settings));
            File.Move(_path + ".tmp", _path, overwrite: true);
            (_opaque, _open, _status) = (settings.OpaqueSingleValues, settings.Open ?? [], "");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { _status = error.Message; }
    }

    private sealed record Settings(bool OpaqueSingleValues = true, Dictionary<string, bool>? Open = null);
}
