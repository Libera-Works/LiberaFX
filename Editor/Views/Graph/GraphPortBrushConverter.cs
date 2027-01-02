using System.Globalization;
using Avalonia;
using Avalonia.Data.Converters;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>The colour of a pin on a card, from the pin and its node. A third value says when the node has other types.</summary>
public sealed class GraphPortBrushConverter : IMultiValueConverter
{
    public object Convert(IList<object?> values, Type targetType, object? parameter, CultureInfo culture) => values switch
    {
        [GraphInputPortDefinition pin, GraphNodeViewModel node, ..] => node.PinBrush(pin.Category, pin.PortType),
        [GraphOutputPortDefinition pin, GraphNodeViewModel node, ..] => node.PinBrush(pin.Category, pin.PortType),
        _ => AvaloniaProperty.UnsetValue
    };
}
