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
public static class NotDrawnSurface
{
    private static readonly string[] TextKeys = ["EffectMutedForegroundBrush", "EffectForegroundBrush"];

    public static readonly AttachedProperty<bool> IsGreyProperty = AvaloniaProperty.RegisterAttached<Border, bool>("IsGrey", typeof(NotDrawnSurface));

    static NotDrawnSurface() => IsGreyProperty.Changed.AddClassHandler<Border>((card, change) => Set(card, change.GetNewValue<bool>()));

    public static bool GetIsGrey(Border card) => card.GetValue(IsGreyProperty);
    public static void SetIsGrey(Border card, bool value) => card.SetValue(IsGreyProperty, value);

    private static void Set(Border card, bool grey)
    {
        card.Classes.Set("not-drawn", grey);
        if (grey)
        {
            foreach (var key in TextKeys) card.Resources[key] = ThemeSettingsService.NotDrawnText;
            card.SetValue(TextElement.ForegroundProperty, ThemeSettingsService.NotDrawnText);
        }
        else
        {
            foreach (var key in TextKeys) card.Resources.Remove(key);
            card.ClearValue(TextElement.ForegroundProperty);
        }
    }
}
