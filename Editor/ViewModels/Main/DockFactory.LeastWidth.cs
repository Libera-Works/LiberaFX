using Dock.Model.Controls;
using Dock.Model.Core;
using LiberaFx.ViewModels.Panels;
using Orientation = Dock.Model.Core.Orientation;

namespace LiberaFx.ViewModels.Main;

// #599: an Inspector is never narrower than a row of four numbers needs, docked or in its own window, and it does not push the graph away.
public sealed partial class DockFactory
{
    /// <summary>The names keep 56, four number boxes 48 each, five small buttons 20 each; with the spaces and the frame of the pane.</summary>
    public const double LeastInspectorWidth = 400;
    public const double LeastDocumentWidth = 320;

    /// <summary>Gives every dock the smallest width of what is in it. The panel that shares out the width keeps to it.</summary>
    internal void RefreshLeastWidths()
    {
        foreach (var root in Roots())
        {
            var least = Least(root);
            if (root.Window?.Host is Avalonia.Controls.Window window && !ReferenceEquals(root, _layoutRoot)) window.MinWidth = least + 4;
            if (root.Window is { } model && double.IsFinite(model.Width) && model.Width < least) model.Width = least + 4;
        }
    }

    private static double Least(IDockable item)
    {
        var children = item is IDock { VisibleDockables: { } all } ? all.Where(child => child is not IProportionalDockSplitter).Select(Least).ToArray() : [];
        var least = item switch
        {
            NodePropertiesPaneViewModel => LeastInspectorWidth,
            IDocumentDock => LeastDocumentWidth,
            IProportionalDock { Orientation: Orientation.Horizontal } => children.Sum() + Math.Max(0, children.Length - 1) * 4,
            _ => children.DefaultIfEmpty(0).Max()
        };
        var width = least > 0 ? least : double.NaN;
        if (!item.MinWidth.Equals(width)) item.MinWidth = width;
        return least;
    }

    private void KeepLeastWidths()
    {
        DockableAdded += (_, _) => RefreshLeastWidths();
        DockableRemoved += (_, _) => RefreshLeastWidths();
        DockableMoved += (_, _) => RefreshLeastWidths();
        DockableDocked += (_, _) => RefreshLeastWidths();
        DockableUndocked += (_, _) => RefreshLeastWidths();
        WindowOpened += (_, _) => RefreshLeastWidths();
    }
}
