using LiberaFx.Models.Graph;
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

    /// <summary>#393: with the switch on, whether the effect ends by itself; <see cref="RootGoesOn"/> names what keeps it.</summary>
    public string? RootEndHint => !ShowRootEffectSettings ? null :
        _graph.CreateSnapshot().Nodes.Any(node => node.Kind.Value == "LifeTime") ? LocalizationService.Shared.Get("Editor.EffectEndsWithLifeTime") :
        !_graph.AutoDestroyWhenIdle ? null : LocalizationService.Shared.Get(RootGoesOn.Count == 0 ? "Editor.EffectEndsByItself" : "Editor.EffectGoesOn");
    public bool ShowRootEndHint => RootEndHint is not null;

    public IReadOnlyList<RootGoesOnItem> RootGoesOn { get; private set; } = [];

    private void ReadRootGoesOn()
    {
        var root = ShowRootEffectSettings && _graph.AutoDestroyWhenIdle ? _graph.CreateSnapshot() : null;
        RootGoesOn = root is null || root.Nodes.Any(node => node.Kind.Value == "LifeTime") ? [] :
            [.. IdleEndHints.GoesOn(root).Select(item => new RootGoesOnItem(item.ParentPath, item.Node.Id,
                LocalizationService.Shared.Get("Editor.GoesOn." + item.Cause, item.Node.Name)))];
    }

    public void ShowGoesOn(RootGoesOnItem item) => _graph.NavigateToNode(item.ParentPath, item.NodeId);

    /// <summary>#290: the GPU particles at the effect root with no known longest lifetime, or null.</summary>
    public string? RootUnboundedGpuHint
    {
        get
        {
            if (!ShowRootEffectSettings || GpuRootLifetime.InEditor(_graph.CreateSnapshot()) is not { Unbounded.Count: > 0 } life) return null;
            return string.Format(LocalizationService.Shared.Get("Editor.FinishUnboundedGpu"),
                string.Join(", ", life.Unbounded.Select(item => item.Name)));
        }
    }
    public bool ShowRootUnboundedGpuHint => RootUnboundedGpuHint is not null;

    private void RaiseRootLifecycleChanged()
    {
        ReadRootGoesOn();
        OnPropertyChanged(nameof(RootGoesOn));
        OnPropertyChanged(nameof(RootEndHint));
        OnPropertyChanged(nameof(ShowRootEndHint));
        OnPropertyChanged(nameof(RootUnboundedGpuHint));
        OnPropertyChanged(nameof(ShowRootUnboundedGpuHint));
        OnPropertyChanged(nameof(RootAutoDestroyWhenIdle));
        OnPropertyChanged(nameof(ShowRootLifecycleStaysHint));
    }
}

/// <summary>#393: one node that may go on, shown beside the switch; a click goes to it.</summary>
public sealed record RootGoesOnItem(IReadOnlyList<Guid> ParentPath, Guid NodeId, string Text);
