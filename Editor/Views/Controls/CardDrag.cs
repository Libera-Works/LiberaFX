using Avalonia;
using Avalonia.Controls;

namespace LiberaFx.Views.Controls;

/// <summary>The look of a card while it is dragged. It goes over the card's own opacity (a style, #391), which comes back at the end.</summary>
internal static class CardDrag
{
    internal const double Dragged = 0.55;

    internal static void Begin(Control card, double strength = Dragged)
    {
        End(card);
        card.Opacity *= strength;
    }

    internal static void End(Control card) => card.ClearValue(Visual.OpacityProperty);
}
