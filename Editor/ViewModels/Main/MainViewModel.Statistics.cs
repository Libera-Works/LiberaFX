using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

/// <summary>A limit of the registry as the Preview panel lists it.</summary>
public sealed record LimitRowViewModel(string Id, string ClassTitle, string Title, string Value, string Description);

// #128 limits and costs (docs/design/limits-and-costs.md): the Preview panel's Statistics card. Measure plays the
// effect from zero on the native runtime and lists CPU time, particles, bytes and every drop with the limit behind it.
// #271: then the CPU cost on this machine, on one thread and on several (EffectCpuCostMeasurement).
public partial class MainViewModel
{
    private string _statisticsStatus = "";
    private bool _measuringStatistics;
    private double _statisticsSeconds = 2;

    public ObservableCollection<string> StatisticsLines { get; } = [];

    private string _statisticsBudgetProfile = "";

    /// <summary>#233: optional .lfxprofile path; Measure then plays the effect under its budget (empty: unlimited).</summary>
    public string StatisticsBudgetProfile
    {
        get => _statisticsBudgetProfile;
        set => SetProperty(ref _statisticsBudgetProfile, value ?? "");
    }

    public string StatisticsStatus
    {
        get => _statisticsStatus;
        private set => SetProperty(ref _statisticsStatus, value);
    }

    /// <summary>How long Measure plays the effect (0.1 to 60 seconds).</summary>
    public double StatisticsSeconds
    {
        get => _statisticsSeconds;
        set => SetProperty(ref _statisticsSeconds, Math.Clamp(double.IsFinite(value) ? value : 2, 0.1, EffectStatisticsMeasurement.MaximumSeconds));
    }

    /// <summary>The last measurement (also read by the MCP tool libera_statistics).</summary>
    public EffectStatisticsReport? LastStatistics { get; private set; }

    public IReadOnlyList<LimitRowViewModel> LimitRows { get; } = LimitRegistry.Limits
        .OrderBy(limit => limit.Class switch { LimitRegistry.Constraint => 0, LimitRegistry.Temporary => 1, _ => 2 })
        .Select(limit => new LimitRowViewModel(limit.Id, LimitRegistry.ClassOf(limit).Title, limit.Title, limit.Value,
            limit.Description)).ToArray();

    private IAsyncRelayCommand? _measureStatisticsCommand;
    public IAsyncRelayCommand MeasureStatisticsCommand => _measureStatisticsCommand ??= new AsyncRelayCommand(async () =>
    {
        // The status line shows the error; the command itself never throws into the UI.
        try { await MeasureStatisticsAsync(); }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or NotSupportedException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException or IOException or UnauthorizedAccessException) { }
    });

    public async Task<EffectStatisticsReport> MeasureStatisticsAsync()
    {
        if (_measuringStatistics) throw new InvalidOperationException("A measurement is already running.");
        _measuringStatistics = true;
        StatisticsStatus = LocalizationService.Shared.Get("Panels.StatisticsMeasuring");
        // #271: the CPU cost runs on a quiet editor: the shared timeline (and the engine previews it drives) holds
        // still until the measurement ends, and the transport says so.
        IDisposable? hold = null;
        GraphSnapshot? root = null;
        try
        {
            hold = Playback.Hold("Timeline.HoldMeasuring");
            root = RequireGraph().Document.CreateSnapshot();
            var seconds = StatisticsSeconds;
            var library = PreviewNativeLibrary.ResolveLibraryPath();
            var path = StatisticsBudgetProfile.Trim().Trim('"');
            var profile = path.Length == 0 ? null : await File.ReadAllTextAsync(path);
            var report = await Task.Run(() => EffectStatisticsMeasurement.Measure(root, library, seconds, 60, profile, cpuCost: true));
            LastStatistics = report;
            StatisticsLines.Clear();
            foreach (var line in report.Lines()) StatisticsLines.Add(line);
            StatisticsStatus = LocalizationService.Shared.Get(report.HasDrops ? "Panels.StatisticsDrops" : "Panels.StatisticsNoDrops");
            return report;
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or NotSupportedException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException or IOException or UnauthorizedAccessException)
        {
            StatisticsStatus = DescribePlayError(ex, root);
            throw;
        }
        finally
        {
            hold?.Dispose();
            _measuringStatistics = false;
        }
    }
}
