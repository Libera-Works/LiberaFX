using System.Globalization;
using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Models.Commands;

namespace LiberaFx.Services.Settings;

public sealed class UndoHistorySettingsService : ObservableObject
{
    public const int MinimumMemoryBudgetMegabytes = 16;
    public const int MaximumMemoryBudgetMegabytes = 65536;

    public static UndoHistorySettingsService Shared { get; } = new();
    private readonly string _path = Path.Combine(AppDataDirectory.Root, "LiberaFx", "undo-history.json");
    private int _maximum;
    private int _last = 200; // the number the box shows while another choice is on
    private int _memoryBudgetMegabytes = UndoHistoryPreferences.DefaultMemoryBudgetMegabytes;
    private string _status = "";
    // #417: the three choices for a saved project. A radio button that goes off says nothing: the one that goes on does.
    public bool SaveAll { get => _maximum == 0; set { if (value) Apply(0, _memoryBudgetMegabytes); } }
    public bool SaveLast { get => _maximum > 0; set { if (value) Apply(_last, _memoryBudgetMegabytes); } }
    public bool SaveNone
    {
        get => _maximum == UndoHistoryPreferences.SaveNone;
        set { if (value) Apply(UndoHistoryPreferences.SaveNone, _memoryBudgetMegabytes); }
    }
    public string MaximumText
    {
        get => _last.ToString(CultureInfo.CurrentCulture);
        set
        {
            if (TryReadCount(value, out var count)) Apply(count, _memoryBudgetMegabytes);
            else { _status = LocalizationService.Shared.Get("History.InvalidLimit"); OnPropertyChanged(nameof(Status)); }
        }
    }
    internal static bool TryReadCount(string? text, out int count) =>
        int.TryParse(text, NumberStyles.Integer, CultureInfo.CurrentCulture, out count) && count is >= 1 and <= UndoHistoryPreferences.MostSavedEntries;
    public bool UnlimitedMemory
    {
        get => _memoryBudgetMegabytes == 0;
        set => Apply(_maximum, value ? 0 : (_memoryBudgetMegabytes == 0 ? UndoHistoryPreferences.DefaultMemoryBudgetMegabytes : _memoryBudgetMegabytes));
    }
    public string MemoryBudgetMegabytesText
    {
        get => (_memoryBudgetMegabytes == 0 ? UndoHistoryPreferences.DefaultMemoryBudgetMegabytes : _memoryBudgetMegabytes).ToString(CultureInfo.CurrentCulture);
        set
        {
            if (int.TryParse(value, NumberStyles.Integer, CultureInfo.CurrentCulture, out var mb) &&
                mb is >= MinimumMemoryBudgetMegabytes and <= MaximumMemoryBudgetMegabytes)
            {
                Apply(_maximum, mb);
            }
            else
            {
                _status = LocalizationService.Shared.Get("History.InvalidMemoryBudget");
                OnPropertyChanged(nameof(Status));
            }
        }
    }
    public int MemoryBudgetMegabytes => _memoryBudgetMegabytes;
    public string Status => _status;
    private UndoHistorySettingsService()
    {
        try
        {
            if (File.Exists(_path) && new FileInfo(_path).Length <= 4096)
            {
                var settings = JsonSerializer.Deserialize<Settings>(File.ReadAllText(_path));
                if (settings?.MaximumSavedEntries is >= UndoHistoryPreferences.SaveNone and <= UndoHistoryPreferences.MostSavedEntries) _maximum = settings.MaximumSavedEntries;
                if (_maximum > 0) _last = _maximum;
                if (settings?.MemoryBudgetMegabytes is { } mb &&
                    (mb == 0 || mb is >= MinimumMemoryBudgetMegabytes and <= MaximumMemoryBudgetMegabytes))
                {
                    _memoryBudgetMegabytes = mb;
                }
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        { System.Diagnostics.Trace.TraceWarning("Could not read undo history settings: {0}", error.Message); }
        UndoHistoryPreferences.MaximumSavedEntries = _maximum;
        UndoHistoryPreferences.MemoryBudgetBytes = _memoryBudgetMegabytes * 1024L * 1024L;
    }
    private void Apply(int maximum, int memoryBudgetMegabytes)
    {
        if (maximum == _maximum && memoryBudgetMegabytes == _memoryBudgetMegabytes) return;
        var budgetChanged = memoryBudgetMegabytes != _memoryBudgetMegabytes;
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(_path)!);
            var temporary = _path + ".tmp";
            File.WriteAllText(temporary, JsonSerializer.Serialize(new Settings(maximum, memoryBudgetMegabytes)));
            File.Move(temporary, _path, overwrite: true);
            _maximum = maximum;
            if (maximum > 0) _last = maximum;
            _memoryBudgetMegabytes = memoryBudgetMegabytes;
            UndoHistoryPreferences.MaximumSavedEntries = maximum;
            UndoHistoryPreferences.MemoryBudgetBytes = memoryBudgetMegabytes * 1024L * 1024L;
            _status = "";
            if (budgetChanged)
            {
                UndoHistoryPreferences.NotifyBudgetChanged();
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { _status = error.Message; }
        OnPropertyChanged(nameof(SaveAll));
        OnPropertyChanged(nameof(SaveLast));
        OnPropertyChanged(nameof(SaveNone));
        OnPropertyChanged(nameof(MaximumText));
        OnPropertyChanged(nameof(UnlimitedMemory));
        OnPropertyChanged(nameof(MemoryBudgetMegabytesText));
        OnPropertyChanged(nameof(MemoryBudgetMegabytes));
        OnPropertyChanged(nameof(Status));
    }
    private sealed record Settings(int MaximumSavedEntries, int? MemoryBudgetMegabytes = null);
}
