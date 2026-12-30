using Avalonia;
using Avalonia.Controls;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views;

/// <summary>The texts of a view that is built in code: written now, and again with each new language while the view is on the screen.</summary>
internal static class LanguageTexts
{
    public static void Follow(Visual view, Action write)
    {
        var localization = LocalizationService.Shared;
        var written = (localization.SelectedLanguage, localization.SelectedNodeLanguage);
        void Changed(object? sender, EventArgs e)
        {
            written = (localization.SelectedLanguage, localization.SelectedNodeLanguage);
            write();
        }
        void Begin()
        {
            localization.LanguageChanged += Changed;
            if (written != (localization.SelectedLanguage, localization.SelectedNodeLanguage))
                Changed(null, EventArgs.Empty);
        }
        void End() => localization.LanguageChanged -= Changed;
        if (view is Window window)
        {
            window.Opened += (_, _) => Begin();
            window.Closed += (_, _) => End();
        }
        else
        {
            view.AttachedToVisualTree += (_, _) => Begin();
            view.DetachedFromVisualTree += (_, _) => End();
        }
        write();
    }
}
