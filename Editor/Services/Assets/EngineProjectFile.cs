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
}
