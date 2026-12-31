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

    /// <summary>The editor's own schemes (#599). The first is the one of who never picked another.</summary>
    public const string SmokyQuartz = "LiberaFX - Smoky Quartz", Amethyst = "LiberaFX - Amethyst", Moonstone = "LiberaFX - Moonstone";
    private static readonly Dictionary<string, string> BuiltInFiles = new() { [SmokyQuartz] = "SmokyQuartz", [Amethyst] = "Amethyst", [Moonstone] = "Moonstone", ["System"] = "System" };
    // What two of them were called before, in a settings file and in a folder of an older editor.
    private static readonly Dictionary<string, string> FormerNames = new(StringComparer.Ordinal) { ["LiberaDark"] = Amethyst, ["LiberaLight"] = Moonstone };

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
                SmokyQuartz => 0,
                Amethyst => 1,
                Moonstone => 2,
                "System" => 3,
                _ => 4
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
                    if (FormerNames.ContainsKey(scheme!.Name!)) continue; // left by an older editor in the same folder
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

        foreach (var (builtin, file) in BuiltInFiles)
        {
            if (_schemes.ContainsKey(builtin)) continue;
            using var stream = AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/ColorSchemes/{file}.json"));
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

        foreach (var color in scheme.Controls?.All ?? []) ParseColor(color);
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
                var saved = File.ReadAllText(path);
                var settings = JsonSerializer.Deserialize<ThemeSettings>(saved, SerializerOptions);
                using var file = JsonDocument.Parse(saved);
                if (settings is not null && !file.RootElement.TryGetProperty(RevisionKey, out _))
                {
                    settings = Renew(settings);
                    if (_schemes.ContainsKey(settings.ColorScheme)) TrySave(settings);
                }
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
        return new ThemeSettings(SmokyQuartz, AccentPalette.SchemeDefault);
    }

    private const string RevisionKey = "Revision";
    private const int Revision = 2;
    private const double FormerDefaultFontSize = 14;

    /// <summary>
    /// The settings of an editor before #599. The file is there only when somebody changed something in the appearance, so its scheme stays,
    /// under the new name. A font size of 14 was the default, not a choice: it becomes the default of now.
    /// </summary>
    private static ThemeSettings Renew(ThemeSettings old) => old with
    {
        ColorScheme = FormerNames.GetValueOrDefault(old.ColorScheme ?? "", old.ColorScheme ?? ""),
        FontSize = old.FontSize == FormerDefaultFontSize ? ThemeSettings.DefaultFontSize : old.FontSize
    };

    private void TrySave(ThemeSettings settings)
    {
        try { Save(settings); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { Trace.TraceWarning("Could not renew appearance settings: {0}", ex.Message); }
    }

    private void Save(ThemeSettings settings)
    {
        var directory = Path.GetDirectoryName(_settingsPath)
            ?? throw new InvalidOperationException("The settings directory could not be resolved.");
        Directory.CreateDirectory(directory);
        var file = JsonSerializer.SerializeToNode(settings, SerializerOptions)!.AsObject();
        file[RevisionKey] = Revision;
        File.WriteAllText(_settingsPath, file.ToJsonString(SerializerOptions));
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
        // The theme writes text on a dark or light ground, a selected tab for one, in lighter and darker tones of the accent. Without these they are the blue of the system.
        for (var step = 1; step <= 3; step++)
        {
            foreach (var (tone, toward) in new[] { ("Light", Colors.White), ("Dark", Colors.Black) })
            {
                var key = $"SystemAccentColor{tone}{step}";
                if (accent is null) resources.Remove(key);
                else resources[key] = Mix(ParseColor(accent), toward, step * .15);
            }
        }
        ApplyControls(resources, settings.AccentPalette == AccentPalette.SchemeDefault || accent is null ? scheme.Controls : scheme.Controls?.With(ParseColor(accent), ParseColor(scheme.Palette!.Foreground)));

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
            ? FadedOpacity(ParseColor(scheme.Controls?.GraphCanvas ?? colors.Region), ParseColor(colors.Surface), ParseColor(colors.Foreground), EditorBrushes["NodeNotDrawn"].Color) : LeastFade;
        ApplyFonts(resources, settings);
        EditorColorsChanged?.Invoke(this, EventArgs.Empty);
    }

    private static Color Mix(Color from, Color to, double part)
    {
        byte Part(byte a, byte b) => (byte)Math.Round(a + (b - a) * part);
        return Color.FromRgb(Part(from.R, to.R), Part(from.G, to.G), Part(from.B, to.B));
    }

    // The colours of the inputs, the buttons, the graph's ground and the line between two rows. A scheme without them has the theme's.
    private static void ApplyControls(Avalonia.Controls.IResourceDictionary resources, Controls? controls)
    {
        void Set(string? color, params string[] keys)
        {
            foreach (var key in keys)
            {
                if (color is null) resources.Remove(key);
                else resources[key] = new SolidColorBrush(ParseColor(color));
            }
        }
        Set(controls?.InputFill, "TextControlBackground", "TextControlBackgroundPointerOver", "TextControlBackgroundFocused", "ComboBoxBackground", "ComboBoxBackgroundPointerOver",
            "CheckBoxCheckBackgroundFillUnchecked", "CheckBoxCheckBackgroundFillUncheckedPointerOver");
        Set(controls?.InputBorder, "TextControlBorderBrush", "ComboBoxBorderBrush", "CheckBoxCheckBackgroundStrokeUnchecked");
        Set(controls?.InputBorderHover, "TextControlBorderBrushPointerOver", "ComboBoxBorderBrushPointerOver", "CheckBoxCheckBackgroundStrokeUncheckedPointerOver");
        Set(controls?.ButtonFill, "ButtonBackground", "RepeatButtonBackground", "ToggleButtonBackground");
        // A button is seen as one on every grey (#628): its fill alone is near the panels. Quieter than the border of an input. Tools without a ground set their own.
        Set(controls is { ButtonFill: { } fill, InputBorder: { } border } ? Mix(ParseColor(fill), ParseColor(border), .6).ToString() : null, "ButtonBorderBrush", "RepeatButtonBorderBrush", "ToggleButtonBorderBrush");
        Set(controls?.InputBorderHover, "ButtonBorderBrushPointerOver", "RepeatButtonBorderBrushPointerOver", "ToggleButtonBorderBrushPointerOver");
        Set(controls?.GraphCanvas, "EditorGraphCanvasBrush");
        Set(controls?.RowLine, "EditorRowLineBrush");
        Set(controls?.InputHint, "TextControlPlaceholderForeground", "TextControlPlaceholderForegroundPointerOver", "TextControlPlaceholderForegroundFocused");
        if (controls?.InputHint is null) resources.Remove("EditorInputHintOpacity"); else resources["EditorInputHintOpacity"] = 1d;
        // What is active, on or selected. The lighter tone is the one under the pointer, the darker one the pressed one.
        void Tones(string? color, string[] keys, string[] over, string[] pressed)
        {
            Set(color, keys);
            Set(color is null ? null : Mix(ParseColor(color), Colors.White, .12).ToString(), over);
            Set(color is null ? null : Mix(ParseColor(color), Colors.Black, .15).ToString(), pressed);
        }
        Tones(controls?.CheckedFill,
            ["ToggleButtonBackgroundChecked", "CheckBoxCheckBackgroundFillChecked", "CheckBoxCheckBackgroundFillIndeterminate", "RadioButtonOuterEllipseCheckedFill", "ToggleSwitchFillOn"],
            ["ToggleButtonBackgroundCheckedPointerOver", "CheckBoxCheckBackgroundFillCheckedPointerOver", "CheckBoxCheckBackgroundFillIndeterminatePointerOver", "RadioButtonOuterEllipseCheckedFillPointerOver", "ToggleSwitchFillOnPointerOver"],
            ["ToggleButtonBackgroundCheckedPressed", "CheckBoxCheckBackgroundFillCheckedPressed", "CheckBoxCheckBackgroundFillIndeterminatePressed", "RadioButtonOuterEllipseCheckedFillPressed", "ToggleSwitchFillOnPressed"]);
        // The fill alone is near the grey around it: the line says that a button is on.
        Set(controls?.CheckedBorder, "ToggleButtonBorderBrushChecked", "ToggleButtonBorderBrushCheckedPointerOver", "ToggleButtonBorderBrushCheckedPressed", "RadioButtonOuterEllipseCheckedStroke", "ToggleSwitchStrokeOn");
        Tones(controls?.SelectedRow,
            ["SystemControlHighlightListAccentLowBrush", "ComboBoxItemBackgroundSelected", "TreeViewItemBackgroundSelected"],
            ["SystemControlHighlightListAccentMediumBrush", "ComboBoxItemBackgroundSelectedPointerOver", "TreeViewItemBackgroundSelectedPointerOver"],
            ["SystemControlHighlightListAccentHighBrush", "ComboBoxItemBackgroundSelectedPressed", "TreeViewItemBackgroundSelectedPressed"]);
        Set(controls?.TitleText, "EditorToolTitleForegroundBrush");
        Set(controls?.ActiveTitleText, "DockApplicationAccentForegroundBrush");
        if (controls is { ActiveTitle: { } title, ActiveTitleLine: { } line }) resources["DockSurfaceHeaderActiveBrush"] = Lined(ParseColor(title), ParseColor(line));
        else resources.Remove("DockSurfaceHeaderActiveBrush");
    }

    // A ground with a line of 2 px at its top: no part of a view for it, and nothing moves.
    private static LinearGradientBrush Lined(Color ground, Color line) => new()
    {
        StartPoint = new(0, 0, Avalonia.RelativeUnit.Absolute), EndPoint = new(0, 2, Avalonia.RelativeUnit.Absolute),
        GradientStops = { new(line, 0), new(line, 1), new(ground, 1) }
    };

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
        resources["EditorInputPadding"] = InputPadding.For(family, size);
        resources["EditorAxisPadding"] = InputPadding.OfAxis(InputPadding.For(family, size));
        resources["EditorInputGrownHeight"] = InputPadding.HeightFor(family, size);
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
        public Controls? Controls { get; set; }
        public Dictionary<string, string>? EditorColors { get; set; }
        public Dictionary<string, string>? AccentColors { get; set; }
    }

    private sealed class Controls
    {
        public string? InputFill { get; set; }
        public string? InputBorder { get; set; }
        public string? InputBorderHover { get; set; }
        public string? ButtonFill { get; set; }
        public string? GraphCanvas { get; set; }
        public string? RowLine { get; set; }
        public string? InputHint { get; set; }
        public string? ActiveTitle { get; set; }
        public string? ActiveTitleLine { get; set; }
        public string? ActiveTitleText { get; set; }
        public string? TitleText { get; set; }
        public string? CheckedFill { get; set; }
        public string? CheckedBorder { get; set; }
        public string? SelectedRow { get; set; }

        /// <summary>The same with another accent: what is active, on or selected has its colour, as dark as in the scheme or darker, so that the text on it can be read.</summary>
        public Controls With(Color accent, Color text)
        {
            string? Darker(string? own, double part)
            {
                if (own is null) return null;
                var color = Mix(accent, Colors.Black, part);
                while (Contrast(text, color) < 4.5 && part < .9) color = Mix(accent, Colors.Black, part += .04);
                return color.ToString();
            }
            var other = (Controls)MemberwiseClone();
            other.ActiveTitleLine = ActiveTitleLine is null ? null : accent.ToString();
            other.CheckedBorder = CheckedBorder is null ? null : accent.ToString();
            other.CheckedFill = Darker(CheckedFill, .32);
            other.SelectedRow = Darker(SelectedRow, .44);
            return other;
        }

        [JsonIgnore] public IEnumerable<string> All => new[] { InputFill, InputBorder, InputBorderHover, ButtonFill, GraphCanvas, RowLine, InputHint, ActiveTitle, ActiveTitleLine, ActiveTitleText, TitleText, CheckedFill, CheckedBorder, SelectedRow }.OfType<string>();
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
