using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Platform;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Settings;

public sealed record EditorLanguage(string Id, string Name);

public sealed class LocalizationService : ObservableObject
{
    private static readonly Uri TranslationsUri = new("avares://LiberaFx/Assets/Translations");
    private readonly Dictionary<string, Dictionary<string, string>> _translations = new(StringComparer.Ordinal);
    /// <summary>The Japanese name that a label had before it was renamed (#460), by its key: the search still finds it, nothing shows it.</summary>
    private readonly Dictionary<string, string> _formerWords;
    private readonly string _settingsPath;
    private readonly Application _application;
    private readonly Dictionary<string, ResourceDictionary> _resourceDictionaries = new(StringComparer.Ordinal);
    private ResourceDictionary? _activeResources;
    private bool _canSave = true;
    private EditorLanguage _selectedLanguage;
    private EditorLanguage _selectedNodeLanguage;
    private string _status = string.Empty;

    internal sealed record LanguageSwitchTimings(double SaveMs, double ApplyResourcesMs, double NotifyHandlersMs);
    internal LanguageSwitchTimings? LastSwitchTimings { get; private set; }
    internal bool TrackSubscriberTimings { get; set; }
    internal string LastSlowHandlersSummary { get; private set; } = string.Empty;

    private void InvokeLanguageChanged()
    {
        var handler = LanguageChanged;
        if (handler is null) return;
        if (!TrackSubscriberTimings)
        {
            handler(this, EventArgs.Empty);
            return;
        }

        var entries = new List<(string Name, double Ms)>();
        foreach (var d in handler.GetInvocationList())
        {
            var sw = Stopwatch.StartNew();
            ((EventHandler)d)(this, EventArgs.Empty);
            var ms = sw.Elapsed.TotalMilliseconds;
            if (ms >= 1.0)
            {
                entries.Add(($"{d.Method.DeclaringType?.Name}.{d.Method.Name}", ms));
            }
        }
        LastSlowHandlersSummary = string.Join(", ",
            entries.OrderByDescending(e => e.Ms).Take(8).Select(e => $"{e.Name}={e.Ms:F1}ms"));
    }

    public static LocalizationService Shared { get; private set; } = null!;
    public IReadOnlyList<EditorLanguage> Languages { get; } =
        [new("en", "English"), new("ja", "\u65e5\u672c\u8a9e")];
    public event EventHandler? LanguageChanged;
    public bool CanChangeLanguage => _canSave;
    public string Status { get => _status; private set => SetProperty(ref _status, value); }

    public EditorLanguage SelectedLanguage
    {
        get => _selectedLanguage;
        set
        {
            ArgumentNullException.ThrowIfNull(value);
            if (!Languages.Contains(value)) throw new ArgumentException("Unsupported editor language.", nameof(value));
            if (value == _selectedLanguage) return;
            if (!_canSave)
            {
                Status = Get("Editor.LanguageSettingsInvalid");
                OnPropertyChanged(nameof(SelectedLanguage));
                return;
            }
            var totalWatch = Stopwatch.StartNew();
            try
            {
                Save(value.Id, _selectedNodeLanguage.Id);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                Trace.TraceWarning("Could not save editor language: {0}", ex.Message);
                Status = Get("Editor.LanguageSaveFailed");
                OnPropertyChanged(nameof(SelectedLanguage));
                return;
            }
            var saveMs = totalWatch.Elapsed.TotalMilliseconds;
            _selectedLanguage = value;
            var applyStart = totalWatch.Elapsed.TotalMilliseconds;
            ApplyResources();
            var applyMs = totalWatch.Elapsed.TotalMilliseconds - applyStart;
            OnPropertyChanged();
            Status = string.Empty;
            var notifyStart = totalWatch.Elapsed.TotalMilliseconds;
            InvokeLanguageChanged();
            var notifyMs = totalWatch.Elapsed.TotalMilliseconds - notifyStart;
            LastSwitchTimings = new(saveMs, applyMs, notifyMs);
        }
    }

    public EditorLanguage SelectedNodeLanguage
    {
        get => _selectedNodeLanguage;
        set
        {
            ArgumentNullException.ThrowIfNull(value);
            if (!Languages.Contains(value))
            {
                throw new ArgumentException("Unsupported node language.", nameof(value));
            }
            if (value == _selectedNodeLanguage)
            {
                return;
            }
            if (!_canSave)
            {
                Status = Get("Editor.LanguageSettingsInvalid");
                return;
            }
            var totalWatch = Stopwatch.StartNew();
            try
            {
                Save(_selectedLanguage.Id, value.Id);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                Trace.TraceWarning("Could not save node language: {0}", ex.Message);
                Status = Get("Editor.LanguageSaveFailed");
                return;
            }
            var saveMs = totalWatch.Elapsed.TotalMilliseconds;
            _selectedNodeLanguage = value;
            OnPropertyChanged();
            Status = string.Empty;
            var applyStart = totalWatch.Elapsed.TotalMilliseconds;
            ApplyResources();
            var notifyStart = totalWatch.Elapsed.TotalMilliseconds;
            InvokeLanguageChanged();
            var notifyMs = totalWatch.Elapsed.TotalMilliseconds - notifyStart;
            LastSwitchTimings = new(saveMs, notifyStart - applyStart, notifyMs);
        }
    }

    private LocalizationService(Application application)
    {
        _application = application;
        _settingsPath = Path.Combine(AppDataDirectory.Root, "LiberaFx", "language.json");
        foreach (var language in Languages)
        {
            var strings = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (var uri in AssetLoader.GetAssets(TranslationsUri, null)
                         .Where(uri => uri.AbsolutePath.EndsWith("." + language.Id + ".json", StringComparison.Ordinal)))
            {
                using var stream = AssetLoader.Open(uri);
                var entries = JsonSerializer.Deserialize<Dictionary<string, string>>(stream)
                    ?? throw new InvalidDataException("Translation catalog is empty.");
                foreach (var entry in entries)
                    if (string.IsNullOrWhiteSpace(entry.Key) || entry.Value is null || !strings.TryAdd(entry.Key, entry.Value))
                        throw new InvalidDataException($"Invalid or duplicate translation key: {entry.Key}");
            }
            _translations.Add(language.Id, strings);
        }
        using (var stream = AssetLoader.Open(new Uri(TranslationsUri + "/former-words.json")))
            _formerWords = JsonSerializer.Deserialize<Dictionary<string, string>>(stream) ?? [];
        if (_translations["en"].Count == 0) throw new InvalidDataException("English translation catalog is missing.");
        var settings = LoadLanguage();
        _selectedLanguage = Languages.Single(language => language.Id == settings.Language);
        _selectedNodeLanguage = Languages.Single(language => language.Id == (settings.NodeLanguage ?? "en"));
        ApplyResources();
    }

    public static void Initialize(Application application)
    {
        ArgumentNullException.ThrowIfNull(application);
        Shared = new LocalizationService(application);
    }

    internal const string ReferencePrefix = "[[";
    internal const string ReferenceSuffix = "]]";

    public string Get(string key, params object?[] args)
    {
        var translated = _translations[_selectedLanguage.Id].GetValueOrDefault(key)
            ?? _translations["en"].GetValueOrDefault(key)
            ?? key;
        translated = ResolveReferences(translated, _selectedNodeLanguage.Id);
        return args.Length == 0 ? translated : string.Format(CultureInfo.GetCultureInfo(_selectedLanguage.Id), translated, args);
    }

    public string GetOrDefault(string? key, string fallback)
    {
        if (string.IsNullOrEmpty(key))
        {
            return fallback;
        }
        var translated = _translations[_selectedLanguage.Id].GetValueOrDefault(key)
            ?? _translations["en"].GetValueOrDefault(key);
        return translated is null ? fallback : ResolveReferences(translated, _selectedNodeLanguage.Id);
    }

    public string GetEnglishOrDefault(string? key, string fallback)
    {
        if (string.IsNullOrEmpty(key))
        {
            return fallback;
        }
        var translated = _translations["en"].GetValueOrDefault(key);
        return translated is null ? fallback : ResolveReferences(translated, "en");
    }

    public string GetNodeLabel(string? key, string fallback)
    {
        if (string.IsNullOrEmpty(key))
        {
            return fallback;
        }
        var translated = _translations[_selectedNodeLanguage.Id].GetValueOrDefault(key)
            ?? _translations["en"].GetValueOrDefault(key);
        return translated is null ? fallback : ResolveReferences(translated, _selectedNodeLanguage.Id);
    }

    private string ResolveReferences(string text, string nodeLanguageId) =>
        ResolveReferences(text, _translations[nodeLanguageId], _translations["en"]);

    internal static string ResolveReferences(
        string text,
        IReadOnlyDictionary<string, string> nodeTranslations,
        IReadOnlyDictionary<string, string> englishTranslations)
    {
        var start = text.IndexOf(ReferencePrefix, StringComparison.Ordinal);
        if (start < 0)
        {
            return text;
        }

        var builder = new System.Text.StringBuilder(text.Length);
        var cursor = 0;
        while (start >= 0)
        {
            var end = text.IndexOf(ReferenceSuffix, start + ReferencePrefix.Length, StringComparison.Ordinal);
            if (end < 0)
            {
                break;
            }
            builder.Append(text, cursor, start - cursor);
            var referenceKey = text[(start + ReferencePrefix.Length)..end];
            var resolved = nodeTranslations.GetValueOrDefault(referenceKey)
                ?? englishTranslations.GetValueOrDefault(referenceKey)
                ?? referenceKey;
            builder.Append(resolved);
            cursor = end + ReferenceSuffix.Length;
            start = text.IndexOf(ReferencePrefix, cursor, StringComparison.Ordinal);
        }
        builder.Append(text, cursor, text.Length - cursor);
        return builder.ToString();
    }

    /// <summary>What a tooltip says beside the name of this key (see <see cref="ParameterNames"/>), or null.</summary>
    public string? GetHint(string? key, string? fallback = null) =>
        GetOrDefault(string.IsNullOrEmpty(key) ? null : key + ParameterNames.HintSuffix, fallback ?? "") is { Length: > 0 } hint ? hint : null;

    public string? GetNodeHint(string? key, string? fallback = null) =>
        GetNodeLabel(string.IsNullOrEmpty(key) ? null : key + ParameterNames.HintSuffix, fallback ?? "") is { Length: > 0 } hint ? hint : null;

    public string GetNodeSearchTerms(string? key, string fallback)
    {
        if (string.IsNullOrEmpty(key))
        {
            return fallback;
        }
        return string.Join(" ", new[] { fallback }
            .Concat(_translations.Select(language => language.Value.GetValueOrDefault(key) is { } text ? ResolveReferences(text, language.Key) : null))
            .Append(_formerWords.GetValueOrDefault(key))
            .Where(value => !string.IsNullOrWhiteSpace(value))
            .Distinct(StringComparer.Ordinal));
    }

    private LanguageSettings LoadLanguage()
    {
        try
        {
            if (!File.Exists(_settingsPath)) return new("en");
            var settings = JsonSerializer.Deserialize<LanguageSettings>(File.ReadAllText(_settingsPath));
            if (settings is null || !Languages.Any(language => language.Id == settings.Language) ||
                (settings.NodeLanguage is not null && !Languages.Any(language => language.Id == settings.NodeLanguage)))
                throw new InvalidDataException("Unknown editor language.");
            return settings;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
        {
            _canSave = false;
            Trace.TraceWarning("Could not read editor language: {0}", ex.Message);
            _status = _translations["en"].GetValueOrDefault("Editor.LanguageSettingsInvalid") ?? "Invalid language settings.";
            return new("en");
        }
    }

    private void Save(string language, string nodeLanguage)
    {
        var directory = Path.GetDirectoryName(_settingsPath)!;
        Directory.CreateDirectory(directory);
        var temporary = Path.Combine(directory, $".language-{Guid.NewGuid():N}.tmp");
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(new LanguageSettings(language, nodeLanguage)));
            File.Move(temporary, _settingsPath, true);
        }
        finally
        {
            if (File.Exists(temporary))
            {
                try { File.Delete(temporary); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } // best-effort cleanup of the temporary file; the write itself reports its result
            }
        }
    }

    private void ApplyResources()
    {
        var cacheKey = _selectedLanguage.Id + "|" + _selectedNodeLanguage.Id;
        if (!_resourceDictionaries.TryGetValue(cacheKey, out var next))
        {
            next = new ResourceDictionary();
            foreach (var key in _translations["en"].Keys)
            {
                next["Text." + key] = Get(key);
            }
            _resourceDictionaries[cacheKey] = next;
        }

        if (ReferenceEquals(_activeResources, next))
        {
            return;
        }

        var merged = _application.Resources.MergedDictionaries;
        if (_activeResources is not null)
        {
            var index = merged.IndexOf(_activeResources);
            if (index >= 0)
            {
                merged[index] = next;
                _activeResources = next;
                return;
            }
        }

        merged.Add(next);
        _activeResources = next;
    }

    private sealed record LanguageSettings(string Language, string? NodeLanguage = null);
}
