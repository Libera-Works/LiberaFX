using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;

namespace LiberaFx.Services.Settings;

/// <summary>#357: how the small pictures on nodes look at first, for this user in every project.</summary>
public sealed class NodePictureSettingsService : ObservableObject
{
    public static NodePictureSettingsService Shared { get; } = new(Path.Combine(AppDataDirectory.Root, "LiberaFx", "node-pictures.json"));
    private readonly string _path;
    private bool _opaque = true;
    private string _status = "";

    internal NodePictureSettingsService(string path)
    {
        _path = path;
        try
        {
            if (File.Exists(_path) && new FileInfo(_path).Length <= 4096 &&
                JsonSerializer.Deserialize<Settings>(File.ReadAllText(_path)) is { } settings) _opaque = settings.OpaqueSingleValues;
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
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(_path)!);
                File.WriteAllText(_path + ".tmp", JsonSerializer.Serialize(new Settings(value)));
                File.Move(_path + ".tmp", _path, overwrite: true);
                (_opaque, _status) = (value, "");
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { _status = error.Message; }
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

    private sealed record Settings(bool OpaqueSingleValues = true);
}
