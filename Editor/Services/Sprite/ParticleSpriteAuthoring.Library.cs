using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Sprite;

/// <summary>
/// #227 (docs/design/shared-libraries.md §6): the Sprite renderer's library link, for the Sprite Animation window and
/// MCP. Save as library turns the renderer's local animation into a new asset and links it; Use links an existing
/// asset (its content becomes the copy); Make local drops the link and keeps the copy; a linked renderer's edits are
/// saved as the asset's next revision and every open document's copy is refreshed.
/// </summary>
public static partial class ParticleSpriteAuthoring
{
    /// <summary>The link of the renderer the Sprite editor edits on <paramref name="node"/> (null: a local animation).</summary>
    public static SpriteLibraryLink? ReadLink(GraphNodeViewModel node)
    {
        if (GpuParticleEditorService.IsGpu(node.Definition.Kind))
        {
            var state = GpuParticleEditorService.ReadState(node);
            return SpriteTarget(state) is { } flow ? state.RendererSettings.GetValueOrDefault(flow.Id)?.SpriteLibrary : null;
        }
        var draw = HoldsRenderers(node.Definition.Kind) ? SpriteDraw(node.ChildGraph)
            : IsSpriteDraw(node.Definition.Kind) ? new GraphNodeSnapshot(node.Id, node.Definition.Kind, node.Name, 0, 0,
                node.Definition.PortType, node.Definition.PortCategory, Parameters: node.Parameters) : null;
        return draw is null ? null : SpriteAnimationLibrary.ReadLink(draw.Parameters);
    }

    /// <summary>Saves the renderer's current animation as a new library asset named <paramref name="name"/> and links it.</summary>
    public static SpriteAnimationAsset SaveAsLibrary(GraphWorkspaceViewModel graph, GraphNodeViewModel target,
        LibraryAssetStore<SpriteAnimationAsset> store, string name)
    {
        var (animation, composition, _) = Read(target);
        if (animation is null && composition is null) throw new InvalidDataException("The renderer has no sprite animation to save.");
        var asset = store.Create(SpriteAnimationLibrary.New(name, animation, composition));
        SetLink(graph, target, new(asset.Id, asset.Revision), asset.Animation, asset.Composition, HostTexts.Get("History.SpriteSaveAsLibrary", "Save sprite animation as library"));
        return asset;
    }

    /// <summary>Links the renderer to <paramref name="asset"/>; the asset's content becomes the renderer's copy.</summary>
    public static void UseLibrary(GraphWorkspaceViewModel graph, GraphNodeViewModel target, SpriteAnimationAsset asset) =>
        SetLink(graph, target, new(asset.Id, asset.Revision), asset.Animation, asset.Composition, HostTexts.Get("History.SpriteUseLibrary", "Use library sprite animation"));

    /// <summary>Drops the renderer's link; its copy stays as a local animation.</summary>
    public static void MakeLocal(GraphWorkspaceViewModel graph, GraphNodeViewModel target)
    {
        var (animation, composition, _) = Read(target);
        SetLink(graph, target, null, animation, composition, HostTexts.Get("History.SpriteLocal", "Make sprite animation local"));
    }

    /// <summary>
    /// After the renderer's copy was edited: saves it as the next revision of its linked asset (refused when the asset is
    /// locked or changed meanwhile) and moves the link to that revision. Null when the renderer is not linked.
    /// </summary>
    public static SpriteAnimationAsset? SaveLinkedRevision(GraphWorkspaceViewModel graph, GraphNodeViewModel target,
        LibraryAssetStore<SpriteAnimationAsset> store)
    {
        if (ReadLink(target) is not { } link) return null;
        var (animation, composition, _) = Read(target);
        var current = store.Load(link.Id);
        var saved = store.Save(current with { Animation = animation, Composition = composition }, link.Revision);
        SetLink(graph, target, new(saved.Id, saved.Revision), saved.Animation, saved.Composition, HostTexts.Get("History.SpriteSaveLibrary", "Save library sprite animation"));
        return saved;
    }

    /// <summary>
    /// Gives every linked renderer of <paramref name="graph"/> the latest content of its asset (one undoable step; nothing
    /// when every copy is current). Assets that cannot be loaded are skipped and named in the result.
    /// </summary>
    public static IReadOnlyList<Guid> RefreshCopies(GraphWorkspaceViewModel graph, Func<Guid, SpriteAnimationAsset?> load)
    {
        var missing = new List<Guid>();
        var before = graph.CreateSnapshot();
        var after = SpriteAnimationLibrary.Resolve(before, id =>
        {
            var asset = load(id);
            if (asset is null) missing.Add(id);
            return asset;
        });
        if (!ReferenceEquals(after, before) && !GraphSnapshot.ContentEquals(before, after))
            graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, after, HostTexts.Get("History.SpriteUpdateLibrary", "Update library sprite animations")));
        return missing.Distinct().ToArray();
    }

    private static void SetLink(GraphWorkspaceViewModel graph, GraphNodeViewModel target, SpriteLibraryLink? link,
        SpriteAnimationData? animation, SpriteCompositionData? composition, string label)
    {
        if (!graph.Nodes.Contains(target) || !Supports(target)) throw new InvalidOperationException("Select a CPU Particle, GPU Particle or Direct Draw in the active graph.");
        var before = graph.CreateSnapshot();
        var level = graph.OpenLevel(before);
        var nodes = level.Nodes.ToList();
        var index = nodes.FindIndex(n => n.Id == target.Id);
        var node = nodes[index];
        if (GpuParticleEditorService.IsGpu(node.Kind))
        {
            var state = GpuParticleEditorService.ReadState(node);
            var flow = SpriteTarget(state) ?? throw new InvalidDataException("The GPU program has no sprite renderer.");
            var renderers = new Dictionary<string, GpuRendererSettings>(state.RendererSettings);
            renderers[flow.Id] = (renderers.GetValueOrDefault(flow.Id) ?? new GpuRendererSettings()) with
            {
                SpriteAnimation = animation, SpriteComposition = composition, SpriteLibrary = link
            };
            nodes[index] = node with { Parameters = Replace(node.Parameters, new(GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(state with { RendererSettings = renderers }, GpuParticleEditorService.Json))) };
        }
        else if (HoldsRenderers(node.Kind))
        {
            var draw = SpriteDraw(node.ChildGraph) ?? throw new InvalidDataException("The CPU Particle or Direct Draw has no Sprite renderer.");
            nodes[index] = node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes
                .Select(n => n.Id == draw.Id ? SpriteAnimationLibrary.WithLink(n, link, animation, composition) : n).ToArray() } };
        }
        else if (IsSpriteDraw(node.Kind))
            nodes[index] = SpriteAnimationLibrary.WithLink(node, link, animation, composition);
        else throw new InvalidOperationException("Select a Sprite renderer.");
        graph.ReplaceLevel(before, level with { Nodes = nodes }, label);
    }
}
