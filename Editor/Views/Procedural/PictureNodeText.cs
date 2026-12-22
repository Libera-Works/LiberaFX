using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Procedural;

/// <summary>The texts of the controls for picture nodes; they follow the language while the control is shown.</summary>
internal static class PictureNodeText
{
    public static string Get(string key, params object?[] args) => LocalizationService.Shared.Get("PictureNodes." + key, args);

    /// <summary>Calls <paramref name="refresh"/> when the control appears and when the language changes while it is shown.</summary>
    public static void Follow(Control control, Action refresh)
    {
        void Changed(object? sender, EventArgs e) => refresh();
        control.AttachedToVisualTree += (_, _) =>
        {
            LocalizationService.Shared.LanguageChanged += Changed;
            refresh();
        };
        control.DetachedFromVisualTree += (_, _) => LocalizationService.Shared.LanguageChanged -= Changed;
    }

    /// <summary>One text for the pointer and for a screen reader.</summary>
    public static void Describe(Control control, string name, string? help = null)
    {
        AutomationProperties.SetName(control, name);
        AutomationProperties.SetHelpText(control, help);
        ToolTip.SetTip(control, help is null ? name : help);
    }
}
