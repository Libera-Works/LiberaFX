using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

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

    /// <summary>#125: Game, then every view name this effect and the other effects of its project use.</summary>
    public Task<IReadOnlyList<string>> RenderViewNamesAsync()
    {
        var graph = _graph.Document.CreateSnapshot();
        var files = _graph.Document.EffectCatalogFiles();
        return Task.Run(() => ProjectRenderViews.Names(graph, files));
    }

    private void RaiseRenderViewChanged()
    {
        OnPropertyChanged(nameof(RootRenderView));
        OnPropertyChanged(nameof(SpawnableRenderView));
    }
}
