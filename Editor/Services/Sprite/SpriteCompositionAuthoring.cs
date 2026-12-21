using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Sprite;

/// <summary>
/// Applies a layered sprite composition to the Sprite renderer of the selected CPU Particle, GPU Particle or
/// Direct Draw; with nothing selected it adds a new Direct Draw playing it.
/// </summary>
public static class SpriteCompositionAuthoring
{
    public static GraphNodeViewModel Apply(GraphWorkspaceViewModel graph, GraphNodeViewModel? target,
        EngineAsset asset, SpriteCompositionData data)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(asset);
        ArgumentNullException.ThrowIfNull(data);
        if (!string.Equals(asset.AssetClass, "texture", StringComparison.OrdinalIgnoreCase) || string.IsNullOrWhiteSpace(asset.Path))
            throw new ArgumentException("Select an engine texture.", nameof(asset));
        data.Validate();
        if (target is null) return SpriteEditorAuthoring.AddDirectDraw(graph, asset, null, data);
        if (!ParticleSpriteAuthoring.Supports(target))
            throw new InvalidOperationException("Select a CPU Particle, GPU Particle or Direct Draw in the active graph, or create a new one.");
        return ParticleSpriteAuthoring.Apply(graph, target, asset, null, data);
    }
}
