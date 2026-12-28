using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Serialization;
using Avalonia;
using Avalonia.Media;
using Avalonia.Media.Immutable;
using Avalonia.Platform;
using Avalonia.Styling;
using LiberaFx.Models.Appearance;

namespace LiberaFx.Services.Settings;

public sealed class ThemeSettingsService
{
    private static readonly JsonSerializerOptions SerializerOptions = new()
    {
        PropertyNameCaseInsensitive = true,
        Converters = { new JsonStringEnumConverter() },
        WriteIndented = true
    };

    private static readonly string[] EditorColorKeys =
    [
        "GraphMinorGrid", "GraphMajorGrid", "GraphParameter", "GraphSignal",
        "NodeBorder", "NodeSelectedBorder", "NodeNotDrawn", "SelectionFill", "SelectionBorder",
        "CurveBackground", "CurveGrid", "CurveAxis", "CurveLine", "CurveHandle",
        "CurveKey", "CurveSelected", "CurveLabel"
    ];

    private static readonly Dictionary<string, SolidColorBrush> EditorBrushes =
        EditorColorKeys.ToDictionary(key => key, _ => new SolidColorBrush());
    private static readonly Dictionary<string, ImmutableSolidColorBrush> EditorRenderBrushes =
        EditorColorKeys.ToDictionary(key => key, _ => new ImmutableSolidColorBrush(Colors.Transparent));

    private readonly Dictionary<string, SchemeFile> _schemes = new(StringComparer.Ordinal);
    private readonly string _settingsPath = Path.Combine(
        AppDataDirectory.Root, "LiberaFx", "settings.json");
    private readonly string _legacySettingsPath = Path.Combine(
        AppDataDirectory.Root, "EffectTool", "settings.json");

    public ThemeSettings Current { get; private set; }
    public IReadOnlyList<string> ColorSchemes { get; }
    private readonly List<string> _warnings = [];
    public string LoadWarnings => string.Join(Environment.NewLine, _warnings);
    public event EventHandler? SettingsChanged;
    public static event EventHandler? EditorColorsChanged;

    public static IBrush EditorBrush(string name) => EditorBrushes[name];
    /// <summary>#391: the text on a grey card: the scheme's own, or white or black when that one is too weak on the grey.</summary>
    public static IBrush NotDrawnText => NotDrawnTextBrush;
    private static readonly SolidColorBrush NotDrawnTextBrush = new();
    /// <summary>#391: all text on a half transparent card: the scheme's normal text colour.</summary>
    public static IBrush FadedText => FadedTextBrush;
    private static readonly SolidColorBrush FadedTextBrush = new();
    internal static IBrush EditorRenderBrush(string name) => EditorRenderBrushes[name];

    public ThemeSettingsService()
    {
        LoadSchemes();
        ColorSchemes = _schemes.Keys
            .OrderBy(name => name switch
            {
                "LiberaDark" => 0,
                "LiberaLight" => 1,
                "System" => 2,
                _ => 3
            })
            .ThenBy(name => name, StringComparer.OrdinalIgnoreCase)
            .ToArray();
        Current = LoadSettings();
        ApplyToApplication(Current);
    }

    public void Apply(ThemeSettings settings)
    {
        ValidateSettings(settings);
        Save(settings);
        ApplyToApplication(settings);
        Current = settings;
        SettingsChanged?.Invoke(this, EventArgs.Empty);
    }

    private void LoadSchemes()
    {
        var directory = Path.Combine(AppContext.BaseDirectory, "Assets", "ColorSchemes");
        if (Directory.Exists(directory))
        {
            foreach (var path in Directory.EnumerateFiles(directory, "*.json").OrderBy(path => path, StringComparer.Ordinal))
            {
                try
                {
                    var scheme = JsonSerializer.Deserialize<SchemeFile>(File.ReadAllText(path), SerializerOptions);
                    ValidateScheme(scheme);
                    if (!_schemes.TryAdd(scheme!.Name!, scheme))
                    {
                        Trace.TraceWarning("Duplicate color scheme: {0}", path);
                        _warnings.Add($"{Path.GetFileName(path)}: duplicate scheme name.");
                    }
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException or FormatException or ArgumentException)
                {
                    Trace.TraceWarning("Ignoring invalid color scheme {0}: {1}", path, ex.Message);
                    _warnings.Add($"{Path.GetFileName(path)}: {ex.Message}");
                }
            }
        }

        foreach (var builtin in new[] { "LiberaDark", "LiberaLight", "System" })
        {
            if (_schemes.ContainsKey(builtin)) continue;
            using var stream = AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/ColorSchemes/{builtin}.json"));
            var fallback = JsonSerializer.Deserialize<SchemeFile>(stream, SerializerOptions);
            ValidateScheme(fallback);
            _schemes.Add(builtin, fallback!);
        }
    }

    private static void ValidateScheme(SchemeFile? scheme)
    {
        if (scheme is null || scheme.SchemaVersion != 1 || string.IsNullOrWhiteSpace(scheme.Name) ||
            scheme.Variant is not ("System" or "Light" or "Dark") ||
            scheme.EditorColors is null || scheme.AccentColors is null)
            throw new InvalidDataException("Invalid color scheme header.");

        if (scheme.Variant != "System")
        {
            if (scheme.Palette is null) throw new InvalidDataException("A light or dark scheme requires a palette.");
            foreach (var color in new[] { scheme.Palette.Region, scheme.Palette.Surface, scheme.Palette.Foreground,
                         scheme.Palette.MutedForeground, scheme.Palette.Border, scheme.Palette.Accent })
                ParseColor(color);
        }

        foreach (var key in EditorColorKeys)
            ParseColor(scheme.EditorColors.GetValueOrDefault(key));
        foreach (var accent in Enum.GetNames<AccentPalette>().Where(name => name != nameof(AccentPalette.SchemeDefault)))
            ParseColor(scheme.AccentColors.GetValueOrDefault(accent));
    }

    private static Color ParseColor(string? value) =>
        string.IsNullOrWhiteSpace(value) ? throw new InvalidDataException("Missing color.") : Color.Parse(value);

    private ThemeSettings LoadSettings()
    {
        try
        {
            var path = File.Exists(_settingsPath) ? _settingsPath : _legacySettingsPath;
            if (File.Exists(path))
            {
                var settings = JsonSerializer.Deserialize<ThemeSettings>(File.ReadAllText(path), SerializerOptions);
                if (settings is not null && _schemes.ContainsKey(settings.ColorScheme) &&
                    Enum.IsDefined(settings.AccentPalette))
                {
                    try { ValidateSettings(settings); return settings; }
                    catch (InvalidDataException)
                    {
                        return settings with { FontFamily = "", FontSize = ThemeSettings.DefaultFontSize,
                            CommentFontFamily = "", CommentFontSize = ThemeSettings.DefaultCommentFontSize };
                    }
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentException)
        {
            Trace.TraceWarning("Could not load appearance settings: {0}", ex.Message);
        }
        var defaultScheme = _schemes.ContainsKey("LiberaDark") ? "LiberaDark" : "System";
        return new ThemeSettings(defaultScheme, AccentPalette.SchemeDefault);
    }

    private void Save(ThemeSettings settings)
    {
        var directory = Path.GetDirectoryName(_settingsPath)
            ?? throw new InvalidOperationException("The settings directory could not be resolved.");
        Directory.CreateDirectory(directory);
        File.WriteAllText(_settingsPath, JsonSerializer.Serialize(settings, SerializerOptions));
    }

    private void ValidateSettings(ThemeSettings settings)
    {
        ArgumentNullException.ThrowIfNull(settings);
        if (settings.ColorScheme is null || !_schemes.ContainsKey(settings.ColorScheme) ||
            !Enum.IsDefined(settings.AccentPalette))
            throw new InvalidDataException("Theme settings contain an unknown option.");
        if (settings.FontFamily is null || settings.CommentFontFamily is null ||
            !(settings.FontSize >= ThemeSettings.MinimumFontSize && settings.FontSize <= ThemeSettings.MaximumFontSize) ||
            !(settings.CommentFontSize >= ThemeSettings.MinimumCommentFontSize && settings.CommentFontSize <= ThemeSettings.MaximumCommentFontSize))
            throw new InvalidDataException("Font settings are out of range.");
    }

    private void ApplyToApplication(ThemeSettings settings)
    {
        var application = Application.Current
            ?? throw new InvalidOperationException("The Avalonia application is not initialized.");
        var scheme = _schemes[settings.ColorScheme];
        application.RequestedThemeVariant = scheme.Variant switch
        {
            "System" => ThemeVariant.Default,
            "Light" => ThemeVariant.Light,
            _ => ThemeVariant.Dark
        };
        var resources = application.Resources;
        var keys = new[] { "SystemRegionColor", "SystemBaseHighColor", "SystemBaseMediumColor",
            "SystemBaseMediumLowColor", "SystemAltHighColor" };
        foreach (var key in keys) resources.Remove(key);
        if (scheme.Variant != "System")
        {
            var palette = scheme.Palette!;
            var values = new[] { palette.Region, palette.Foreground, palette.MutedForeground, palette.Border, palette.Surface };
            for (var i = 0; i < keys.Length; i++) resources[keys[i]] = ParseColor(values[i]);
        }
        var accent = settings.AccentPalette == AccentPalette.SchemeDefault
            ? scheme.Variant == "System" ? null : scheme.Palette!.Accent
            : scheme.AccentColors![settings.AccentPalette.ToString()];
        if (accent is null) resources.Remove("SystemAccentColor");
        else resources["SystemAccentColor"] = ParseColor(accent);

        foreach (var key in EditorColorKeys)
        {
            var color = ParseColor(scheme.EditorColors![key]);
            EditorBrushes[key].Color = color;
            EditorRenderBrushes[key] = new ImmutableSolidColorBrush(color);
            resources["Effect" + key + "Brush"] = EditorBrushes[key];
        }
        NotDrawnTextBrush.Color = TextOn(EditorBrushes["NodeNotDrawn"].Color, scheme.Palette?.Foreground is { } text ? ParseColor(text) : null);
        resources["EffectNodeNotDrawnTextBrush"] = NotDrawnTextBrush;
        FadedTextBrush.Color = scheme.Palette?.Foreground is { } normal ? ParseColor(normal)
            : application.ActualThemeVariant == ThemeVariant.Light ? Colors.Black : Colors.White;
        resources["EffectFadedOpacity"] = scheme.Palette is { } colors
            ? FadedOpacity(ParseColor(colors.Region), ParseColor(colors.Surface), ParseColor(colors.Foreground), EditorBrushes["NodeNotDrawn"].Color) : LeastFade;
        ApplyFonts(resources, settings);
        EditorColorsChanged?.Invoke(this, EventArgs.Empty);
    }

    internal static Color TextOn(Color background, Color? own) => own is { } color && Contrast(color, background) >= 4.5 ? color
        : Contrast(Colors.White, background) >= Contrast(Colors.Black, background) ? Colors.White : Colors.Black;

    internal const double LeastFade = .5, MostFade = .8, FadedContrast = 3;

    /// <summary>
    /// #391: how strong a half transparent card is: half, or as much more as its text needs for a contrast of 3 : 1, on a normal and on a grey card.
    /// </summary>
    internal static double FadedOpacity(Color canvas, Color card, Color text, Color grey)
    {
        var greyText = TextOn(grey, text);
        for (var step = 0; ; step++)
        {
            var opacity = Math.Round(LeastFade + step * .01, 2);
            if (opacity >= MostFade || Readable(text, card) && Readable(greyText, grey)) return opacity;
            bool Readable(Color front, Color back) => Contrast(Over(front, opacity), Over(back, opacity)) >= FadedContrast;
        }

        Color Over(Color color, double opacity)
        {
            byte Mix(byte top, byte below) => (byte)Math.Round(top * opacity + below * (1 - opacity));
            return Color.FromRgb(Mix(color.R, canvas.R), Mix(color.G, canvas.G), Mix(color.B, canvas.B));
        }
    }

    /// <summary>The contrast of two opaque colours, 1 to 21 (WCAG).</summary>
    internal static double Contrast(Color a, Color b)
    {
        var (first, second) = (Luminance(a), Luminance(b));
        return (Math.Max(first, second) + .05) / (Math.Min(first, second) + .05);

        static double Luminance(Color color) => .2126 * Linear(color.R) + .7152 * Linear(color.G) + .0722 * Linear(color.B);
        static double Linear(byte value) => value / 255.0 is var part && part <= .04045 ? part / 12.92 : Math.Pow((part + .055) / 1.055, 2.4);
    }

    // Font sizes are resources so every text style follows them: body, title (+2), caption (-2),
    // small (-3) and tiny (-4, node captions). None is below 10, unless the body is.
    public static void ApplyFonts(Avalonia.Controls.IResourceDictionary resources, ThemeSettings settings)
    {
        var size = settings.FontSize;
        resources["EditorBodyFontSize"] = size;
        resources["EditorTitleFontSize"] = size + 2;
        resources["EditorCaptionFontSize"] = Caption(2);
        resources["EditorSmallFontSize"] = Caption(3);
        resources["EditorTinyFontSize"] = Caption(4);
        double Caption(double less) => Math.Max(size - less, Math.Min(size, ThemeSettings.LeastCaptionSize));
        var family = string.IsNullOrWhiteSpace(settings.FontFamily) ? FontFamily.Default : new FontFamily(settings.FontFamily);
        resources["EditorFontFamily"] = family;
        resources["EditorInputPadding"] = InputSize.PaddingFor(family, size);
        resources["EditorAxisPadding"] = InputSize.AxisPadding(InputSize.PaddingFor(family, size));
        resources["EditorInputGrownHeight"] = InputSize.HeightFor(family, size);
        resources["EditorCommentFontFamily"] = string.IsNullOrWhiteSpace(settings.CommentFontFamily)
            ? family : new FontFamily(settings.CommentFontFamily);
        resources["EditorCommentFontSize"] = settings.CommentFontSize;
    }

    // Installed font family names, sorted, for the font pickers.
    public static IReadOnlyList<string> InstalledFontFamilies()
    {
        try
        {
            return FontManager.Current.SystemFonts.Select(font => font.Name)
                .Where(name => !string.IsNullOrWhiteSpace(name) && !name.StartsWith('$'))
                .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.CurrentCultureIgnoreCase).ToArray();
        }
        catch (Exception ex) when (ex is InvalidOperationException or NotSupportedException)
        {
            return [];
        }
    }

    private sealed class SchemeFile
    {
        public int SchemaVersion { get; set; }
        public string? Name { get; set; }
        public string? Variant { get; set; }
        public Palette? Palette { get; set; }
        public Dictionary<string, string>? EditorColors { get; set; }
        public Dictionary<string, string>? AccentColors { get; set; }
    }

    private sealed class Palette
    {
        public string? Region { get; set; }
        public string? Surface { get; set; }
        public string? Foreground { get; set; }
        public string? MutedForeground { get; set; }
        public string? Border { get; set; }
        public string? Accent { get; set; }
    }
}
