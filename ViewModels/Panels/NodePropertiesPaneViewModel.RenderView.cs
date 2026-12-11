using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Panels;

// #127 step 6: the Render View each package scope draws into (effect root and Spawnable Groups; default Game).
public sealed partial class NodePropertiesPaneViewModel
{
    public string RootRenderView
    {
        get => _graph.RenderView;
        set
        {
            if (!CanEditRootWarmup) return;
            try { _graph.SetRootRenderView(value); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(RootRenderView));
        }
    }

    public string SpawnableRenderView
    {
        get => RenderViews.Effective(_node?.ChildGraph?.RenderView);
        set
        {
            if (!CanEditSpawnableWarmup || _node is not { } node) return;
            try { _graph.SetSpawnableRenderView(node, value); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(SpawnableRenderView));
        }
    }

    private void RaiseRenderViewChanged()
    {
        OnPropertyChanged(nameof(RootRenderView));
        OnPropertyChanged(nameof(SpawnableRenderView));
    }
}
