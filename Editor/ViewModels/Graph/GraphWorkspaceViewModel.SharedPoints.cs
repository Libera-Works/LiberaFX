using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

// #218: the project's list of shared names changed; no edit of the effect.
public sealed partial class GraphWorkspaceViewModel
{
    internal void RefreshSharedPointNames()
    {
        RefreshOnEveryLevel(static node => node.RefreshSharedPointName());
        RefreshTypeDiagnostics();
        OnPropertyChanged(nameof(SharedPointNames)); // the cards of the layer flow
    }
}

public sealed partial class GraphNodeViewModel
{
    internal void RefreshSharedPointName()
    {
        if (!SharedPointCard.Is(BaseDefinition.Kind)) return;
        foreach (var parameter in InlineParameters) parameter.Refresh();
        OnPropertyChanged(nameof(Parameters));
    }
}
