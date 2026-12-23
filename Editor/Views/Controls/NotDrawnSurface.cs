using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #391: makes a card grey (class "not-drawn"). The muted text colour of a scheme is too weak on the grey, and so is the normal one of a few
/// schemes: all text on such a card has <see cref="ThemeSettingsService.NotDrawnText"/>, a brush that follows the scheme. Secondary text still
/// differs by its size.
/// </summary>
/// <remarks>
/// <see cref="IsFadedProperty"/> makes a card, or a row of the Outliner, half transparent (class "faded"): drawn at none of the checked quality
/// levels. Secondary text then has the normal text colour, because the muted one would vanish. A card can be both.
/// </remarks>
public static class NotDrawnSurface
{
    private static readonly string[] TextKeys = ["EffectMutedForegroundBrush", "EffectForegroundBrush"];

    public static readonly AttachedProperty<bool> IsGreyProperty = AvaloniaProperty.RegisterAttached<Border, bool>("IsGrey", typeof(NotDrawnSurface));

    public static readonly AttachedProperty<bool> IsFadedProperty = AvaloniaProperty.RegisterAttached<Control, bool>("IsFaded", typeof(NotDrawnSurface));

    static NotDrawnSurface()
    {
        IsGreyProperty.Changed.AddClassHandler<Border>((card, _) => Set(card));
        IsFadedProperty.Changed.AddClassHandler<Control>((card, _) => Set(card));
    }

    public static bool GetIsGrey(Border card) => card.GetValue(IsGreyProperty);
    public static void SetIsGrey(Border card, bool value) => card.SetValue(IsGreyProperty, value);
    public static bool GetIsFaded(Control card) => card.GetValue(IsFadedProperty);
    public static void SetIsFaded(Control card, bool value) => card.SetValue(IsFadedProperty, value);

    private static void Set(Control card)
    {
        var grey = card.GetValue(IsGreyProperty);
        var faded = card.GetValue(IsFadedProperty);
        card.Classes.Set("not-drawn", grey);
        card.Classes.Set("faded", faded);
        if (grey)
        {
            foreach (var key in TextKeys) card.Resources[key] = ThemeSettingsService.NotDrawnText;
            card.SetValue(TextElement.ForegroundProperty, ThemeSettingsService.NotDrawnText);
        }
        else
        {
            foreach (var key in TextKeys) card.Resources.Remove(key);
            if (faded) card.Resources[TextKeys[0]] = ThemeSettingsService.FadedText;
            card.ClearValue(TextElement.ForegroundProperty);
        }
    }
}
