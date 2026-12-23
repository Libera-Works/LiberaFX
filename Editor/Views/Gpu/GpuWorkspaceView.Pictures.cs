using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Layout;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Appearance;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Gpu;

// #363: the small picture of the Point Set that a node of a GPU stage chooses, as on the cards of the other graphs.
public partial class GpuWorkspaceView : UserControl
{
    private PointSetPicture AddPointSetPicture(GpuNode node, TextBlock title, Border header, StackPanel panel)
    {
        var kind = "Gpu." + node.Op;
        var picture = new PointSetPicture(() => Workspace is { } vm && vm.Kernel?.Nodes.FirstOrDefault(item => item.Id == node.Id) is { } now ? vm.Graph.ReferencedPointSet(now.Resource) : null)
        {
            HorizontalAlignment = HorizontalAlignment.Center
        };
        // Folding is for all nodes of the kind, and a node without a choice has no picture to fold.
        var row = new Border { Child = picture, Margin = new Thickness(0, 0, 0, 6), IsVisible = NodePictureSettingsService.Shared.IsOpen(kind, true) };
        var fold = new ToggleButton
        {
            Width = 24, Height = 24, MinWidth = 24, MinHeight = 24, Padding = default, Margin = new Thickness(6, 0, 0, 0), IsChecked = row.IsVisible,
            Content = new EditorIconView { Icon = EditorIcon.Image, Width = 14, Height = 14, Stretch = Avalonia.Media.Stretch.Uniform }
        };
        var name = LocalizationService.Shared.Get("PictureNodes.Reference.Fold");
        ToolTip.SetTip(fold, name);
        AutomationProperties.SetName(fold, name);
        fold.IsCheckedChanged += (_, _) =>
        {
            NodePictureSettingsService.Shared.SetOpen(kind, fold.IsChecked == true);
            foreach (var other in _nodeVisuals.Values.Where(other => other.Model.Op == node.Op)) other.ShowPointSet(fold.IsChecked == true);
        };
        DockPanel.SetDock(fold, Avalonia.Controls.Dock.Right);
        header.Child = null;
        header.Child = new DockPanel { Children = { fold, title } };
        panel.Children.Add(row);
        picture.Fold = fold;
        return picture;
    }
}
