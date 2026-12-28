using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

/// <summary>
/// One parameter in one row, in every inspector: the name (cut with an ellipsis, never on two lines), the input, the small
/// buttons. A quiet line is below it. The buttons of class "quiet" keep their place and are drawn only while the pointer or
/// the keyboard focus is in the row, while the row is selected (a tap, for a pen or a finger), or while they are "on".
/// </summary>
public sealed class ParameterRow : Border
{
    public const double Gap = 8;
    /// <summary>What a name keeps in the narrowest inspector: its first letters.</summary>
    public const double LeastLabel = 56;
    /// <summary>What one number box keeps, so that five characters are read; and the space between two of them.</summary>
    public const double LeastPart = 48, PartGap = 3;

    public ParameterRow(params Control[] children)
    {
        Body = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("124,*,Auto"), ColumnSpacing = Gap, RowSpacing = 2, MinHeight = InputSize.Height
        };
        Body.Children.AddRange(children);
        Body.ColumnDefinitions[0].Bind(ColumnDefinition.WidthProperty, this.GetObservable(ParameterEditorHost.LabelColumnWidthProperty));
        Child = Body;
        Classes.Add("parameter-row");
        AddHandler(PointerPressedEvent, (_, _) => Select(), RoutingStrategies.Tunnel, handledEventsToo: true);
    }

    protected override Type StyleKeyOverride => typeof(Border);

    public Grid Body { get; }

    /// <summary>The width of the input of a value with so many numbers, at the least.</summary>
    public static double LeastInput(int parts) => parts * LeastPart + (parts - 1) * PartGap;

    /// <summary>
    /// The width of the column of the names: what the person chose, but the name gives way before a box of numbers gets
    /// narrower than it needs. All rows of a panel have the same column.
    /// </summary>
    public static double LabelWidth(double wanted, double available, int parts, int buttons)
    {
        var comfortable = Math.Max(120, parts * 64 + (parts - 1) * PartGap);
        return Math.Clamp(available - comfortable - buttons * InputSize.Height - 2 * Gap, LeastLabel, Math.Max(LeastLabel, wanted));
    }

    /// <summary>Keeps <see cref="LabelWidth"/> for the rows in a panel that a view fills itself.</summary>
    public static void FitNames(Control panel, int parts, int buttons)
    {
        void Fit() => panel.SetValue(ParameterEditorHost.LabelColumnWidthProperty, new GridLength(LabelWidth(124, panel.Bounds.Width, parts, buttons)));
        panel.SizeChanged += (_, _) => Fit();
    }

    public static TextBlock Label(string? name = null, string? tip = null)
    {
        var label = new TextBlock
        {
            Text = name, TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center
        };
        label.Classes.Add("parameter-name");
        if (tip is not null) ToolTip.SetTip(label, tip);
        return label;
    }

    /// <summary>A row for an input that a view makes itself; the name and its hint are the texts of the key.</summary>
    public static ParameterRow For(string key, Control input, params Control[] buttons)
    {
        var text = LocalizationService.Shared;
        return Named(text.Get(key), text.GetHint(key), input, buttons);
    }

    public static ParameterRow Named(string name, string? hint, Control input, params Control[] buttons)
    {
        AutomationProperties.SetName(input, name);
        if (hint is not null) AutomationProperties.SetHelpText(input, hint);
        input.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch;
        Grid.SetColumn(input, 1);
        var row = new ParameterRow(Label(name, ParameterNames.Full(name, hint)), input);
        if (buttons.Length == 0) Grid.SetColumnSpan(input, 2);
        else
        {
            var side = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 4, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
            side.Children.AddRange(buttons);
            Grid.SetColumn(side, 2);
            row.Body.Children.Add(side);
        }
        return row;
    }

    private void Select()
    {
        if (this.GetVisualAncestors().OfType<ItemsControl>().FirstOrDefault() is { } list)
            foreach (var other in list.GetVisualDescendants().OfType<ParameterRow>()) other.Classes.Set("selected", other == this);
        else Classes.Set("selected", true);
    }
}
