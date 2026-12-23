using System.Diagnostics;
using System.Text.Json;

namespace LiberaFx.Services.Settings;

/// <summary>#221: how one window lists its resources. The column widths are those of name, kind and origin.</summary>
public sealed record ResourceListSetting(double Size, IReadOnlyList<double> Columns);

/// <summary>#221: remembers the form and the size of each resource list, by the name of its window.</summary>
public static class ResourceListSettings
{
    private const long MaximumFileBytes = 16384;
    private static string FilePath => Path.Combine(AppDataDirectory.Root, "LiberaFx", "resource-lists.json");

    public static ResourceListSetting? Load(string window) => Read().GetValueOrDefault(window);

    public static void Save(string window, ResourceListSetting setting)
    {
        try
        {
            // Read again: another window of the editor may have saved its own list since.
            var all = Read();
            all[window] = setting;
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath)!);
            var temporary = FilePath + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                File.WriteAllText(temporary, JsonSerializer.Serialize(all));
                File.Move(temporary, FilePath, overwrite: true);
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        { Trace.TraceWarning("Could not save the resource list settings: {0}", error.Message); }
    }

    private static Dictionary<string, ResourceListSetting> Read()
    {
        try
        {
            if (File.Exists(FilePath) && new FileInfo(FilePath).Length <= MaximumFileBytes)
                return JsonSerializer.Deserialize<Dictionary<string, ResourceListSetting>>(File.ReadAllText(FilePath)) ?? [];
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        { Trace.TraceWarning("Could not read the resource list settings: {0}", error.Message); }
        return [];
    }
}
