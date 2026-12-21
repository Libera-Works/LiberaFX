using Avalonia;
using Avalonia.Controls;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

public sealed class LocalizedOptionText : TextBlock
{
    public static readonly StyledProperty<object?> ValueProperty =
        AvaloniaProperty.Register<LocalizedOptionText, object?>(nameof(Value));

    /// <summary>Where the names of the values are in the translations.</summary>
    public string KeyPrefix { get; init; } = "Editor.Option.";
    public object? Value { get => GetValue(ValueProperty); set => SetValue(ValueProperty, value); }

    protected override Type StyleKeyOverride => typeof(TextBlock);

    public LocalizedOptionText()
    {
        AttachedToVisualTree += (_, _) =>
        {
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            RefreshText();
        };
        DetachedFromVisualTree += (_, _) => LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == ValueProperty) RefreshText();
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => RefreshText();

    private void RefreshText()
    {
        var value = Value?.ToString() ?? string.Empty;
        var key = KeyPrefix + value;
        var translated = LocalizationService.Shared.Get(key);
        Text = translated == key ? value : translated;
    }
}
