#if !LIBERAFX_CONVERTER
using Avalonia.Platform;
#endif

using System.Diagnostics;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

internal static class BuiltInAssets
{
    /// <summary>
    /// Reads an asset: the file beside the program first, the embedded copy when that one is missing or damaged. Everything that a node
    /// definition needs while it loads must come through here: the converter and many tests run without the user interface, and the embedded
    /// copy of the editor needs its asset loader.
    /// </summary>
    public static T Read<T>(string directory, string name, Func<Stream, T> read, string extension = ".json")
    {
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", directory, name + extension);
        try
        {
            if (File.Exists(path))
            {
                using var file = File.OpenRead(path);
                return read(file);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
        {
            Trace.TraceWarning("Using the embedded copy of {0}: {1}", path, ex.Message);
        }
        using var stream = Open(directory, name, extension);
        return read(stream);
    }

    /// <summary>The embedded copy.</summary>
    public static Stream Open(string directory, string name, string extension = ".json")
    {
#if LIBERAFX_CONVERTER
        return typeof(BuiltInAssets).Assembly.GetManifestResourceStream($"LiberaFx.Assets.{directory}.{name}{extension}")
            ?? throw new InvalidDataException($"Missing embedded asset {directory}/{name}{extension}.");
#else
        return AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/{directory}/{name}{extension}"));
#endif
    }
}
