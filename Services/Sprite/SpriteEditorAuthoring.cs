using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Sprite;

public sealed record SpriteEditorSettings(int Columns, int Rows, double Fps, int Frame, bool Playing)
{
    public void Validate()
    {
        if (Columns is < 1 or > 4096 || Rows is < 1 or > 4096 ||
            !double.IsFinite(Fps) || Fps is < 0 or > 10000 ||
            Frame < 0 || Frame >= (long)Columns * Rows)
            throw new ArgumentException("Invalid sprite atlas settings.");
    }

    public int FrameAt(double seconds) =>
        Playing
            ? double.IsFinite(seconds) && seconds >= 0
                ? (int)(Math.Floor(seconds * Fps) % ((long)Columns * Rows))
                : 0
            : Frame;
}

/// <summary>
/// Applies the Sprite editor to the graph. The sprite data goes to a Sprite renderer (of the selected CPU Particle,
/// GPU Particle or Direct Draw), the texture to its material. With nothing selected it adds a new Direct Draw.
/// </summary>
public static class SpriteEditorAuthoring
{
    public static GraphNodeViewModel Apply(GraphWorkspaceViewModel graph, GraphNodeViewModel? target,
        EngineAsset asset, SpriteEditorSettings settings, SpriteAnimationData? spriteData = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(asset);
        settings.Validate();
        spriteData?.Validate();
        if (!string.Equals(asset.AssetClass, "texture", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Select an engine texture.", nameof(asset));
        var data = spriteData ?? Samples.DirectDrawAuthoring.Grid(asset.Width, asset.Height, settings.Columns, settings.Rows,
            settings.Playing ? settings.Fps : 0, settings.Frame);
        if (target is null) return AddDirectDraw(graph, asset, data, null);
        if (!ParticleSpriteAuthoring.Supports(target))
            throw new InvalidOperationException("Select a CPU Particle, GPU Particle or Direct Draw in the active graph.");
        return ParticleSpriteAuthoring.Apply(graph, target, asset, data, null);
    }

    /// <summary>A new Direct Draw showing the texture through the built-in sprite material, playing the sprite data.</summary>
    internal static GraphNodeViewModel AddDirectDraw(GraphWorkspaceViewModel graph, EngineAsset asset,
        SpriteAnimationData? animation, SpriteCompositionData? composition)
    {
        EngineAssetPath.Validate(asset.Path);
        var index = graph.Nodes.Count;
        var parts = Samples.DirectDrawAuthoring.Sprite(asset.Name, asset.Path, SpriteMaterial.DefaultAlpha, animation,
            80 + index % 4 * 280, 80 + index / 4 * 160, composition);
        var node = Samples.RenderNodeAuthoring.AddToGraph(graph, parts.Nodes, parts.Connections)[parts.Draw.Id];
        graph.SelectNode(node);
        return node;
    }
}
