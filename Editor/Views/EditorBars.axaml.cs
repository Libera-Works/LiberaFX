using Avalonia.Markup.Xaml;
using Avalonia.Styling;

namespace LiberaFx.Views;

/// <summary>#628: the shared sizes of bars, their buttons and tabs, after EditorChrome.</summary>
public sealed partial class EditorBars : Styles
{
    public EditorBars() => AvaloniaXamlLoader.Load(this);
}
