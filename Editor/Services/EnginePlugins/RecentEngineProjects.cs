using System.Diagnostics;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.EnginePlugins;

/// <summary>#365: the projects that a plugin was installed into, the last one first.</summary>
public static class RecentEngineProjects
{
    private const int Most = 10;
    private static string File => Path.Combine(AppDataDirectory.Root, "LiberaFx", "engine-projects.json");

    public static IReadOnlyList<string> Load() => [.. (WholeFile.ReadJson<string[]>(File, 1 << 20) ?? []).Where(folder => !string.IsNullOrEmpty(folder)).Take(Most)];

    public static void Add(string folder)
    {
        try { WholeFile.WriteJson(File, Load().Where(other => !PluginInstall.Names.Equals(other, folder)).Prepend(folder).Take(Most).ToArray()); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { Trace.TraceWarning("Could not remember the project: {0}", error.Message); }
    }
}
