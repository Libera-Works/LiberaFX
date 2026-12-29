using Avalonia.Platform;

namespace LiberaFx.Services.Assets;

/// <summary>The embedded files that only the editor has, such as the samples; those that the converter needs too come through <see cref="Models.Graph.BuiltInAssets"/>.</summary>
internal static class EditorAssets
{
    public static Stream Open(string directory, string name, string extension = ".json") =>
        AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/{directory}/{name}{extension}"));
}
