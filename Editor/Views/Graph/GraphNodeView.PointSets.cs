using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.PointSets;

namespace LiberaFx.Views.Graph;

public partial class GraphNodeView
{
    // Double-clicking a Point Set Output opens its spreadsheet and 3D view.
    private void OpenPointSetViewer(GraphNodeViewModel node) => PointSetViewerLauncher.Open(this, node);
}
