#if !LIBERAFX_CONVERTER
using Avalonia.Platform;
#endif

namespace LiberaFx.Models.Graph;

internal static class BuiltInAssets
{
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
