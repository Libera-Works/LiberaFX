namespace LiberaFx.Services.Assets;

/// <summary>A file on this computer that an engine imports by itself, because it lies in the engine's project.</summary>
public static class EngineProjectFile
{
    /// <summary>The engine and the path its assets have there; null: no Godot or Unity project holds the file. Unreal imports nothing by itself.</summary>
    public static (string Engine, string Path)? AssetPath(string file)
    {
        for (var folder = Path.GetDirectoryName(Path.GetFullPath(file)); folder is not null; folder = Path.GetDirectoryName(folder))
        {
            var inside = Path.GetRelativePath(folder, file).Replace('\\', '/');
            if (File.Exists(Path.Combine(folder, "project.godot"))) return ("Godot", "res://" + inside);
            if (File.Exists(Path.Combine(folder, "ProjectSettings", "ProjectVersion.txt")))
                return inside.StartsWith("Assets/", StringComparison.Ordinal) ? ("Unity", inside) : null;
        }
        return null;
    }

    /// <summary>#450: the folder in an engine's project for pictures that LIBERA FX writes; null: no such project is on this computer.</summary>
    public static string? PicturesFolder(string? engine, string? project)
    {
        // The engine names the folder itself. It may run on another computer: only a project that is really here counts.
        if (project is not { Length: > 2 } || !Path.IsPathFullyQualified(project) || project.StartsWith(@"\\", StringComparison.Ordinal) ||
            project.StartsWith("//", StringComparison.Ordinal) || !Directory.Exists(project)) return null;
        project = Path.GetFullPath(project);
        return engine switch
        {
            "Godot" when File.Exists(Path.Combine(project, "project.godot")) => Path.Combine(project, FolderName),
            "Unity" when File.Exists(Path.Combine(project, "ProjectSettings", "ProjectVersion.txt")) => Path.Combine(project, "Assets", FolderName),
            "Unreal" when Directory.EnumerateFiles(project, "*.uproject").Any() => Path.Combine(project, FolderName),
            _ => null
        };
    }

    private const string FolderName = "LiberaPictures";
}
