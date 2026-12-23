using LiberaFx.Services.Files;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// Files outside the project's folder (#115). A card keeps such a file by its full path, which can hold the name of somebody's account, and
/// projects are shared: so the author is told, and can have a copy in the project.
/// </summary>
public static class PointFileCopy
{
    public const string Folder = "Point Files";

    public static bool IsOutside(string path, string? folder) => folder is not null && Path.IsPathRooted(PointFileCard.StoredPath(path, folder));

    /// <summary>
    /// Copies a file, and the files next to a .gltf that it needs, into the folder "Point Files" of the project, and gives the path of the copy.
    /// Nothing is ever written over: the same file is used again, another one of that name gets a folder of its own.
    /// </summary>
    public static string IntoProject(string path, string folder)
    {
        var source = PointFiles.Open(path);
        (string Name, byte[] Bytes)[] files = [(source.Name, source.Bytes), .. source.Sides];
        for (var number = 1; ; number++)
        {
            var target = Path.Combine(folder, Folder);
            if (number > 1) target = Path.Combine(target, Path.GetFileNameWithoutExtension(path) + " " + number);
            var first = Path.Combine(target, source.Name);
            var places = files.Select(file => (Path: file.Name == source.Name ? first : GltfFile.SidePath(first, file.Name), file.Bytes)).ToArray();
            if (places.Any(place => Directory.Exists(place.Path) || File.Exists(place.Path) && !IsSame(place.Path, place.Bytes))) continue;
            foreach (var (place, bytes) in places)
            {
                if (File.Exists(place)) continue;
                Directory.CreateDirectory(Path.GetDirectoryName(place)!);
                using var stream = new FileStream(place, FileMode.CreateNew, FileAccess.Write);
                stream.Write(bytes);
            }
            return first;
        }
    }

    private static bool IsSame(string path, byte[] bytes) => new FileInfo(path).Length == bytes.LongLength && PointFiles.Load(path).AsSpan().SequenceEqual(bytes);
}
