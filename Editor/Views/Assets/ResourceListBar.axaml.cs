using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Interactivity;
using LiberaFx.ViewModels.Assets;

namespace LiberaFx.Views.Assets;

public partial class ResourceListBar : UserControl
{
    public ResourceListBar() => InitializeComponent();

    private void OnShow(object? sender, RoutedEventArgs e)
    {
        if (sender is not ToggleButton { Tag: ResourceListForm form } button || DataContext is not ResourceListViewModel view) return;
        view.ShowCommand.Execute(form);
        // A click on the form that is shown would switch its button off.
        button.SetCurrentValue(ToggleButton.IsCheckedProperty, view.Form == form);
    }
}
