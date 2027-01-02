using System.Diagnostics;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.EnginePlugins;

public enum PluginEngine { Unreal, Unity, Godot }

/// <summary>Why nothing was installed, in the language of the editor. Nothing of the user was replaced.</summary>
public sealed class PluginProblem(string key, params object[] values) : Exception(LocalizationService.Shared.Get("EnginePlugin." + key, values))
{
    public string Key => key;
}

/// <summary>#365: a project of a game engine, and the folder in it that the plugin goes to.</summary>
/// <param name="EngineVersion">What the project says: 5.9, 6000.3.30f1 or 4.8. Empty when it says none, as an Unreal project of an engine built from source.</param>
public sealed record EngineProject(PluginEngine Engine, string Folder, string Name, string EngineVersion)
{
    /// <summary>The name of the plugin's folder; the install manifest has it too.</summary>
    public string Plugin => Engine switch { PluginEngine.Unreal => "LiberaRuntimeForUnreal", PluginEngine.Unity => "works.libera.liberafx", _ => "liberafx" };
    public string Target => Path.Combine(Folder, Engine switch { PluginEngine.Unreal => "Plugins", PluginEngine.Unity => "Packages", _ => "addons" }, Plugin);

    /// <summary>The project in <paramref name="folder"/>.</summary>
    public static EngineProject In(string folder)
    {
        folder = Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder));
        if (!Directory.Exists(folder)) throw new PluginProblem("NoFolder", folder);
        var unreal = Directory.GetFiles(folder, "*.uproject");
        var unity = Path.Combine(folder, "ProjectSettings", "ProjectVersion.txt");
        var godot = Path.Combine(folder, "project.godot");
        if (unreal.Length + (File.Exists(unity) ? 1 : 0) + (File.Exists(godot) ? 1 : 0) != 1) throw new PluginProblem("NoProject", folder);
        if (unreal is [var file]) return new(PluginEngine.Unreal, folder, Path.GetFileNameWithoutExtension(file), Association(file));
        return File.Exists(unity)
            ? new(PluginEngine.Unity, folder, Path.GetFileName(folder), Read(unity, @"^m_EditorVersion:\s*(\S+)"))
            : new(PluginEngine.Godot, folder, Read(godot, "^config/name=\"(.*)\"") is { Length: > 0 } name ? name : Path.GetFileName(folder),
                Read(godot, @"^config/features=PackedStringArray\(.*?""(\d+\.\d+)"""));
    }

    /// <summary>
    /// Whether the project is open in its engine, as far as it can be seen from here. Unity and Unreal keep a file open, which only Windows shows;
    /// Godot has the name of the project in the title of its window.
    /// </summary>
    public bool IsOpen() => Engine switch
    {
        PluginEngine.Unity => IsHeld(Path.Combine(Folder, "Temp", "UnityLockfile")),
        PluginEngine.Unreal => IsHeld(Path.Combine(Folder, "Saved", "Logs", Name + ".log")),
        _ => Programs().Any(program => program.Name.Contains("godot", StringComparison.OrdinalIgnoreCase) && program.Title.Contains(Name, StringComparison.Ordinal))
    };

    /// <summary>The running programs with the titles of their windows; tests have their own.</summary>
    internal static Func<IEnumerable<(string Name, string Title)>> Programs { get; set; } = () =>
    {
        var found = new List<(string, string)>();
        foreach (var process in Process.GetProcesses())
            using (process)
            {
                try { found.Add((process.ProcessName, process.MainWindowTitle)); }
                catch (Exception error) when (error is InvalidOperationException or System.ComponentModel.Win32Exception or NotSupportedException) { } // it has just ended
            }
        return found;
    };

    private static bool IsHeld(string file)
    {
        if (!File.Exists(file)) return false;
        try { using var _ = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.None); return false; }
        catch (IOException) { return true; }
        catch (UnauthorizedAccessException) { return false; }
    }

    private static string Association(string file)
    {
        try
        {
            using var json = JsonDocument.Parse(File.ReadAllText(file));
            return json.RootElement.TryGetProperty("EngineAssociation", out var value) && value.GetString() is { } said && Regex.IsMatch(said, @"^\d+\.\d+$") ? said : "";
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException) { throw new PluginProblem("ProjectFile", file, error.Message); }
    }

    private static string Read(string file, string pattern) => Regex.Match(File.ReadAllText(file), pattern, RegexOptions.Multiline) is { Success: true } match ? match.Groups[1].Value : "";
}
