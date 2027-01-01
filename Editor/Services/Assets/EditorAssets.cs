using Avalonia.Platform;

namespace LiberaFx.Services.Assets;

/// <summary>The embedded files that only the editor has, such as the samples; those that the converter needs too come through <see cref="Models.Graph.BuiltInAssets"/>.</summary>
internal static class EditorAssets
{
    // A loader of its own: the files can be read before the application is there, and without one.
    private static readonly StandardAssetLoader Loader = new(typeof(EditorAssets).Assembly);

    public static Stream Open(string directory, string name, string extension = ".json") =>
        Loader.Open(new Uri($"avares://LiberaFx/Assets/{directory}/{name}{extension}"));

    /// <summary>The names of the files with this extension that lie in the directory itself.</summary>
    public static IEnumerable<string> Names(string directory, string extension)
    {
        var folder = new Uri($"avares://LiberaFx/Assets/{directory}/");
        return Loader.GetAssets(folder, null).Select(uri => Uri.UnescapeDataString(uri.AbsolutePath[folder.AbsolutePath.Length..]))
            .Where(name => !name.Contains('/') && name.EndsWith(extension, StringComparison.Ordinal)).Select(name => name[..^extension.Length]);
    }
}
