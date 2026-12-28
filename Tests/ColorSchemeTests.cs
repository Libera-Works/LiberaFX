using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Models.Appearance;
using LiberaFx.Services;
using LiberaFx.Services.Settings;

/// <summary>#599: the editor's own color schemes, their contrast, and what becomes of the settings of an older editor.</summary>
internal static class ColorSchemeTests
{
    public static void Run()
    {
        Settings();
        Contrast();
        Console.WriteLine("Color schemes: names, default, old settings and contrast are right.");
    }

    private static void Settings()
    {
        var path = System.IO.Path.Combine(AppDataDirectory.Root, "LiberaFx", "settings.json");
        Directory.CreateDirectory(System.IO.Path.GetDirectoryName(path)!);
        var before = File.Exists(path) ? File.ReadAllText(path) : null;
        try
        {
            File.Delete(path);
            var fresh = new ThemeSettingsService();
            Require(fresh.Current == new ThemeSettings(ThemeSettingsService.SmokyQuartz, AccentPalette.SchemeDefault) && fresh.Current.FontSize == 13 && !File.Exists(path),
                $"Who never picked anything has {fresh.Current}.");
            Require(fresh.ColorSchemes.Take(3).SequenceEqual([ThemeSettingsService.SmokyQuartz, ThemeSettingsService.Amethyst, ThemeSettingsService.Moonstone]), "The editor's own schemes are not first.");
            foreach (var (scheme, size, wanted, wantedSize) in new[] { ("LiberaDark", 14.0, ThemeSettingsService.Amethyst, 13.0), ("LiberaLight", 14.0, ThemeSettingsService.Moonstone, 13.0),
                ("Dracula", 14.0, "Dracula", 13.0), ("LiberaDark", 16.0, ThemeSettingsService.Amethyst, 16.0) })
            {
                File.WriteAllText(path, JsonSerializer.Serialize(new { ColorScheme = scheme, AccentPalette = "Teal", FontFamily = "", FontSize = size, CommentFontFamily = "", CommentFontSize = 15.0 }));
                var renewed = new ThemeSettingsService().Current;
                Require(renewed == new ThemeSettings(wanted, AccentPalette.Teal, FontSize: wantedSize, CommentFontSize: 15), $"{scheme} with {size} became {renewed}.");
                Require(File.ReadAllText(path).Contains(wanted, StringComparison.Ordinal) && new ThemeSettingsService().Current == renewed, "The renewed settings were not kept.");
            }
            // Once: a size of 14 that is picked now stays.
            var service = new ThemeSettingsService();
            service.Apply(service.Current with { FontSize = 14 });
            Require(new ThemeSettingsService().Current.FontSize == 14, "A size of 14 that was picked is changed again.");
            File.WriteAllText(path, """{"ColorScheme":"GoneScheme","AccentPalette":"SchemeDefault"}""");
            Require(new ThemeSettingsService().Current.ColorScheme == ThemeSettingsService.SmokyQuartz, "An unknown scheme does not give the default.");
        }
        finally
        {
            if (before is null) File.Delete(path); else File.WriteAllText(path, before);
            _ = new ThemeSettingsService();
        }
    }

    private static void Contrast()
    {
        var service = new ThemeSettingsService();
        var resources = Application.Current!.Resources;
        var first = service.Current;
        try
        {
            foreach (var scheme in service.ColorSchemes.Take(3))
            {
                service.Apply(first with { ColorScheme = scheme, AccentPalette = AccentPalette.SchemeDefault });
                Color Of(string key) => resources[key] switch { Color color => color, ISolidColorBrush brush => brush.Color, var other => throw new InvalidOperationException($"{scheme}: {key} is {other}.") };
                var (panel, card, fill) = (Of("SystemRegionColor"), Of("SystemAltHighColor"), Of("TextControlBackground"));
                var title = resources.TryGetValue("DockSurfaceHeaderActiveBrush", out var lined) && lined is LinearGradientBrush ground ? ground.GradientStops : null;
                var quartz = scheme == ThemeSettingsService.SmokyQuartz;
                Require(quartz == title is not null && quartz == resources.ContainsKey("ToggleButtonBackgroundChecked"), $"{scheme}: only Smoky Quartz has quiet colours of its own for what is active.");
                foreach (var (what, front, back, least) in new[]
                {
                    ("text on the panel", Of("SystemBaseHighColor"), panel, 4.5), ("text on a card", Of("SystemBaseHighColor"), card, 4.5), ("text in an input", Of("SystemBaseHighColor"), fill, 4.5),
                    ("text on a button", Of("SystemBaseHighColor"), Of("ButtonBackground"), 4.5),
                    ("names on the panel", Of("SystemBaseMediumColor"), panel, 4.5), ("names on a card", Of("SystemBaseMediumColor"), card, 4.5),
                    ("accent text on the panel", Of("SystemAccentColor"), panel, 4.5),
                    ("the border of an input on the panel", Of("TextControlBorderBrush"), panel, 3), ("the border of an input on a card", Of("TextControlBorderBrush"), card, 3), ("the border of an input under the pointer", Of("TextControlBorderBrushPointerOver"), panel, 3), ("the border of an input to its ground", Of("TextControlBorderBrush"), fill, 3),
                    ("the border of a selected node", Of("EffectNodeSelectedBorderBrush"), Of("EditorGraphCanvasBrush"), 3)
                })
                {
                    var contrast = ThemeSettingsService.Contrast(front, back);
                    Require(contrast >= least, $"{scheme}: {what} has a contrast of {contrast:F2}, not {least}.");
                }
                Require(quartz == resources.TryGetValue("EditorInputHintOpacity", out var whole) && (!quartz || whole is 1d), $"{scheme}: the hint of an input is drawn at half strength where the scheme has a colour for it, or whole where it has none.");
                if (title is not null)
                    foreach (var palette in Enum.GetValues<AccentPalette>())
                    {
                        service.Apply(first with { ColorScheme = scheme, AccentPalette = palette });
                        var line = ((LinearGradientBrush)resources["DockSurfaceHeaderActiveBrush"]!).GradientStops[0].Color;
                        var (text, bar) = (Of("SystemBaseHighColor"), title[^1].Color);
                        foreach (var (what, front, back, least) in new[]
                        {
                            ("the title of the active window", Of("DockApplicationAccentForegroundBrush"), bar, 4.5), ("the title of another window", Of("EditorToolTitleForegroundBrush"), panel, 4.5),
                            ("the line of the active window", line, bar, 3), ("the hint in an empty input", Of("TextControlPlaceholderForeground"), fill, 4.5), ("the mark of a ticked box", Colors.White, Of("CheckBoxCheckBackgroundFillChecked"), 4.5),
                            ("text on a button that is on", text, Of("ToggleButtonBackgroundChecked"), 4.5), ("the line of a button that is on", Of("ToggleButtonBorderBrushChecked"), card, 3),
                            ("text on a selected row", text, Of("SystemControlHighlightListAccentLowBrush"), 4.5)
                        })
                            Require(ThemeSettingsService.Contrast(front, back) >= least, $"{scheme}, {palette}: {what} has a contrast of {ThemeSettingsService.Contrast(front, back):F2}, not {least}.");
                        Require(ThemeSettingsService.Contrast(Of("DockApplicationAccentForegroundBrush"), bar) > ThemeSettingsService.Contrast(Of("EditorToolTitleForegroundBrush"), panel) * 1.3, "The title of the active window is not clearly brighter.");
                    }
                service.Apply(first with { ColorScheme = scheme, AccentPalette = AccentPalette.SchemeDefault });
                // No tone of the accent is the blue of the system.
                var hue = Of("SystemAccentColor").ToHsv().H;
                foreach (var tone in new[] { "Light1", "Light2", "Light3", "Dark1", "Dark2", "Dark3" })
                    Require(Math.Abs(Of("SystemAccentColor" + tone).ToHsv().H - hue) < 4, $"{scheme}: the tone {tone} of the accent has another hue.");
            }
        }
        finally { service.Apply(first); }
    }

    private static void Require(bool good, string problem)
    {
        if (!good) throw new InvalidOperationException(problem);
    }
}
