using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;

namespace LiberaFx.Services.Settings;

/// <summary>#575: whether the editor keeps copies of unsaved work, and how often, for this user in every project.</summary>
public sealed class RecoverySettingsService : ObservableObject
{
    public static RecoverySettingsService Shared { get; } = new(Path.Combine(AppDataDirectory.Root, "LiberaFx", "recovery.json"));

    /// <summary>The choices of the settings page, in its order.</summary>
    private static readonly int[] Intervals = [30, 60, 120, 300, 600];
    private readonly string _path;
    private Settings _settings = new();

    internal RecoverySettingsService(string path)
    {
        _path = path;
        try
        {
            if (File.Exists(_path) && new FileInfo(_path).Length <= 4096 &&
                JsonSerializer.Deserialize<Settings>(File.ReadAllText(_path)) is { } settings)
                _settings = settings with { Seconds = Intervals.Contains(settings.Seconds) ? settings.Seconds : new Settings().Seconds };
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        { System.Diagnostics.Trace.TraceWarning("Could not read the recovery settings: {0}", error.Message); }
    }

    public bool IsOn { get => _settings.On; set => Save(_settings with { On = value }); }
    public TimeSpan Interval => TimeSpan.FromSeconds(_settings.Seconds);

    /// <summary>The interval as a place in the list of the settings page.</summary>
    public int IntervalChoice
    {
        get => Array.IndexOf(Intervals, _settings.Seconds);
        set { if (value >= 0 && value < Intervals.Length) Save(_settings with { Seconds = Intervals[value] }); }
    }

    public string Status { get; private set; } = "";

    // What cannot be saved is not used either: the status says why.
    private void Save(Settings settings)
    {
        if (settings == _settings) return;
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(_path)!);
            File.WriteAllText(_path + ".tmp", JsonSerializer.Serialize(settings));
            File.Move(_path + ".tmp", _path, overwrite: true);
            (_settings, Status) = (settings, "");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { Status = error.Message; }
        OnPropertyChanged(nameof(IsOn));
        OnPropertyChanged(nameof(IntervalChoice));
        OnPropertyChanged(nameof(Status));
    }

    private sealed record Settings(bool On = true, int Seconds = 60);
}
