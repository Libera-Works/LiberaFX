using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #257: the effect's "End automatically when idle" flag, shown in the root inspector (click empty space in the root graph).
public sealed partial class NodePropertiesPaneViewModel
{
    public bool RootAutoDestroyWhenIdle
    {
        get => _graph.AutoDestroyWhenIdle;
        set
        {
            if (!CanEditRootWarmup || value == _graph.AutoDestroyWhenIdle) return;
            _graph.AutoDestroyWhenIdle = value;
            RaiseRootLifecycleChanged();
        }
    }

    // Off and without a Life Time of its own: the effect keeps living (and receiving Signals) until the game stops it.
    public bool ShowRootLifecycleStaysHint => _graph.StaysUntilStopped;

    /// <summary>#290: the GPU particles at the effect root with no known longest lifetime, or null.</summary>
    public string? RootUnboundedGpuHint
    {
        get
        {
            if (!ShowRootEffectSettings || GpuRootLifetime.Of(_graph.CreateSnapshot()) is not { Unbounded.Count: > 0 } life) return null;
            return string.Format(LocalizationService.Shared.Get("Editor.FinishUnboundedGpu"),
                string.Join(", ", life.Unbounded.Select(item => item.Name)));
        }
    }
    public bool ShowRootUnboundedGpuHint => RootUnboundedGpuHint is not null;

    private void RaiseRootLifecycleChanged()
    {
        OnPropertyChanged(nameof(RootUnboundedGpuHint));
        OnPropertyChanged(nameof(ShowRootUnboundedGpuHint));
        OnPropertyChanged(nameof(RootAutoDestroyWhenIdle));
        OnPropertyChanged(nameof(ShowRootLifecycleStaysHint));
    }
}
