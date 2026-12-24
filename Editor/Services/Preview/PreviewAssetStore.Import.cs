using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Preview;

/// <summary>A written picture that a connected engine has imported.</summary>
/// <param name="Path">The path of the asset in that engine.</param>
public sealed record ImportedPicture(Guid Peer, string Engine, string Path);

// #450 (docs/design/fluid-images.md section 7): written pictures reach the project of a connected engine without a step of the user.
public sealed partial class PreviewAssetStore
{
    public const string ImportCapability = "assetImport";
    private const int ImportTimeoutSeconds = 120;
    private readonly System.Collections.Concurrent.ConcurrentDictionary<string, ImportedPicture> _imported = new(StringComparer.OrdinalIgnoreCase);

    /// <summary>Where the connected engine's project keeps written pictures; null without an engine, or with two projects to choose from.</summary>
    public string? ProjectPicturesFolder => telemetry.Clients().Where(peer => Supports(peer.ClientId, ImportCapability))
        .Select(peer => EngineProjectFile.PicturesFolder(peer.Engine, peer.ProjectFolder)).OfType<string>()
        .Distinct(StringComparer.OrdinalIgnoreCase).ToArray() is [var only] ? only : null;

    /// <summary>The asset that this file became, while its engine is connected.</summary>
    public ImportedPicture? Imported(string file) =>
        _imported.TryGetValue(Path.GetFullPath(file), out var asset) && Supports(asset.Peer, ImportCapability) ? asset : null;

    /// <summary>Asks the engine whose project holds the file to import it now, or again. Null: it lies in no connected project.</summary>
    public async Task<ImportedPicture?> ImportAsync(string file, CancellationToken cancellation = default)
    {
        file = Path.GetFullPath(file);
        _imported.TryRemove(file, out _);
        if (telemetry.Clients().FirstOrDefault(peer => Supports(peer.ClientId, ImportCapability) &&
                EngineProjectFile.PicturesFolder(peer.Engine, peer.ProjectFolder) is not null && Inside(peer.ProjectFolder!, file)) is not { Engine: { } engine } owner) return null;
        var response = await RequestAsync("import", owner.ClientId, ImportCapability, "asset_result",
            request => new { type = "asset_import", requestId = request, file = file.Replace('\\', '/') }, cancellation, ImportTimeoutSeconds);
        var path = RequiredText(response, "path", 1024);
        ValidateAssetPath(path);
        return _imported[file] = new(owner.ClientId, engine, path);
    }

    private static bool Inside(string folder, string file) => Path.GetRelativePath(folder, file) is var inside &&
        !Path.IsPathFullyQualified(inside) && !inside.StartsWith("..", StringComparison.Ordinal);
}
