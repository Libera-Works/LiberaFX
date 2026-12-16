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

    // Off: the effect keeps living (and receiving Signals) until the game stops it.
    public bool ShowRootLifecycleStaysHint => !_graph.AutoDestroyWhenIdle;

    private void RaiseRootLifecycleChanged()
    {
        OnPropertyChanged(nameof(RootAutoDestroyWhenIdle));
        OnPropertyChanged(nameof(ShowRootLifecycleStaysHint));
    }
}
