namespace LiberaFx.Services.Settings;

/// <summary>A sentence that the editor shows in its language and the command-line converter writes in English. The code that both share knows no
/// translations: the editor gives it <see cref="Translate"/>.</summary>
public static class HostTexts
{
    /// <summary>Finds the text of a translation key; null in a program without translations.</summary>
    public static Func<string, string?>? Translate { get; set; }

    public static string Get(string key, string english) => Translate?.Invoke(key) ?? english;

    /// <param name="args">Fill {0}, {1} … of the text, for example with the name of a node.</param>
    public static string Get(string key, string english, params object?[] args) => string.Format(Get(key, english), args);
}
