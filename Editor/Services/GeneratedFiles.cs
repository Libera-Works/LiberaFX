using System.Text;

namespace LiberaFx.Services;

/// <summary>Writes files that a list of the project gives (material parameters #300, globals #290) into a folder of the game.</summary>
public static class GeneratedFiles
{
    /// <summary>
    /// Brings <paramref name="directory"/> up to date and returns the files that were missing or different. Files with the same
    /// text are not written (a checkout may have converted the line ends); with <paramref name="verify"/> nothing is. A file of
    /// the same name without <paramref name="marker"/> is refused. Nothing else in the folder is touched.
    /// </summary>
    public static IReadOnlyList<string> Write(IReadOnlyList<(string Name, string Text)> files, string marker, string directory, bool verify)
    {
        var changes = new List<(string Path, byte[] Bytes)>();
        foreach (var (name, text) in files)
        {
            var path = Path.Combine(directory, name);
            var bytes = new UTF8Encoding(false).GetBytes(text);
            if (File.Exists(path))
            {
                var present = File.ReadAllBytes(path);
                if (Encoding.UTF8.GetString(present).ReplaceLineEndings("\n") == text) continue;
                if (name.EndsWith(".meta", StringComparison.Ordinal))
                {
                    // Unity writes its own settings into it; only the GUID, which graphs refer to, is ours.
                    var guid = text.Split('\n').Single(line => line.StartsWith("guid: ", StringComparison.Ordinal));
                    if (Encoding.UTF8.GetString(present).Split('\n').Any(line => line.TrimEnd() == guid)) continue;
                    throw new InvalidDataException($"{path} has another GUID than the generated files use; delete it and run the command again.");
                }
                if (!Encoding.UTF8.GetString(present).Contains(marker, StringComparison.Ordinal))
                    throw new InvalidDataException($"{path} was not written by this command; it is left as it is. Use another folder or move the file.");
            }
            changes.Add((path, bytes));
        }
        if (verify || changes.Count == 0) return changes.Select(item => item.Path).ToArray();
        Directory.CreateDirectory(directory);
        foreach (var (path, bytes) in changes)
        {
            // Written beside the target and moved, so an engine never reads half a file.
            var temporary = path + ".tmp";
            File.WriteAllBytes(temporary, bytes);
            File.Move(temporary, path, true);
        }
        return changes.Select(item => item.Path).ToArray();
    }
}
