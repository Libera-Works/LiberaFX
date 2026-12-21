using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

// A font name drawn in its own face; the empty name is the default font, labelled Fallback or "(Default)".
public sealed class FontNameText : TextBlock
{
    public static readonly StyledProperty<string?> FontNameProperty =
        AvaloniaProperty.Register<FontNameText, string?>(nameof(FontName));
    public static readonly StyledProperty<string?> FallbackProperty =
        AvaloniaProperty.Register<FontNameText, string?>(nameof(Fallback));

    public string? FontName { get => GetValue(FontNameProperty); set => SetValue(FontNameProperty, value); }
    public string? Fallback { get => GetValue(FallbackProperty); set => SetValue(FallbackProperty, value); }

    protected override Type StyleKeyOverride => typeof(TextBlock);

    public FontNameText()
    {
        AttachedToVisualTree += (_, _) =>
        {
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            Refresh();
        };
        DetachedFromVisualTree += (_, _) => LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => Refresh();

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == FontNameProperty || change.Property == FallbackProperty) Refresh();
    }

    private void Refresh()
    {
        var name = FontName ?? "";
        Text = name.Length == 0 ? Fallback ?? LocalizationService.Shared.Get("Editor.FontDefault") : name;
        if (name.Length == 0) ClearValue(FontFamilyProperty);
        else FontFamily = new FontFamily(name);
    }
}
