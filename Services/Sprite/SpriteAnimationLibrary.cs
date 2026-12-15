using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Sprite;

/// <summary>#227: a Sprite Animation library asset (<c>&lt;id&gt;.lfxsprite</c>): a sprite sequence or a sprite composition.</summary>
public sealed record SpriteAnimationAsset(int FormatVersion, Guid Id, string Name, long Revision, bool Locked,
    SpriteAnimationData? Animation, SpriteCompositionData? Composition) : ILibraryAsset;

/// <summary>#227: a renderer's link to a Sprite Animation library asset; the renderer keeps the embedded copy too.</summary>
public sealed record SpriteLibraryLink(
    [property: JsonPropertyName("id")] Guid Id,
    [property: JsonPropertyName("revision")] long Revision);

/// <summary>
/// #227 (docs/design/shared-libraries.md): Sprite Animation libraries. A Sprite renderer holds a local animation (the
/// embedded <c>spriteData</c> / <c>compositionData</c>) or a link (<c>spriteLibrary</c>, GPU: the renderer settings'
/// <c>SpriteLibrary</c>) plus the embedded copy, exactly like a linked Graph Group. Compilation uses the latest revision.
/// </summary>
public static class SpriteAnimationLibrary
{
    public const string FileExtension = ".lfxsprite";
    public const string ParameterId = "spriteLibrary";
    private static readonly JsonSerializerOptions LinkOptions = new(JsonSerializerDefaults.Web);

    public static LibraryAssetStore<SpriteAnimationAsset> Store(string directory) =>
        new(directory, FileExtension, Validate, (asset, revision, locked) => asset with
        {
            FormatVersion = FormatVersions.LibraryAsset, Revision = revision, Locked = locked
        });

    public static SpriteAnimationAsset New(string name, SpriteAnimationData? animation, SpriteCompositionData? composition) =>
        new(FormatVersions.LibraryAsset, Guid.NewGuid(), name.Trim(), 1, false, animation, composition);

    public static void Validate(SpriteAnimationAsset asset)
    {
        if (asset.FormatVersion != FormatVersions.LibraryAsset || asset.Id == Guid.Empty || asset.Revision < 1 ||
            string.IsNullOrWhiteSpace(asset.Name) || asset.Name.Length > 200 ||
            (asset.Animation is null) == (asset.Composition is null))
            throw new InvalidDataException("Invalid Sprite Animation library asset: it needs an ID, a name and either a sequence or a composition.");
        asset.Animation?.Validate();
        asset.Composition?.Validate();
        _ = ParticleSpriteAnimation.Compile(asset.Animation, asset.Composition);
    }

    // ---- the link on a renderer ----

    public static SpriteLibraryLink? ReadLink(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var value = parameters?.FirstOrDefault(p => p.Id == ParameterId)?.Value ?? default;
        if (value.ValueKind != JsonValueKind.String || value.GetString() is not { Length: > 0 } text) return null;
        var link = JsonSerializer.Deserialize<SpriteLibraryLink>(text, LinkOptions);
        return link is null || link.Id == Guid.Empty || link.Revision < 1
            ? throw new InvalidDataException("Invalid Sprite Animation library link.") : link;
    }

    public static NodeParameterSnapshot LinkParameter(SpriteLibraryLink? link) =>
        new(ParameterId, "string", JsonSerializer.SerializeToElement(link is null ? "" : JsonSerializer.Serialize(link, LinkOptions)));

    /// <summary>A CPU Sprite renderer with the link set (or cleared) and the asset's content as its embedded copy.</summary>
    public static GraphNodeSnapshot WithLink(GraphNodeSnapshot draw, SpriteLibraryLink? link,
        SpriteAnimationData? animation, SpriteCompositionData? composition) =>
        draw with
        {
            Parameters = (draw.Parameters ?? []).Where(p => p.Id is not ("spriteData" or "compositionData" or ParameterId))
                .Concat([new NodeParameterSnapshot("spriteData", "spriteData", JsonSerializer.SerializeToElement(animation)),
                    new NodeParameterSnapshot("compositionData", "string", JsonSerializer.SerializeToElement(composition?.Serialize() ?? "")),
                    LinkParameter(link)])
                .ToArray()
        };

    /// <summary>A sprite renderer that links a library asset, where it is in the graph.</summary>
    public sealed record Reference(Guid NodeId, string? RendererFlowId, SpriteLibraryLink Link);

    /// <summary>Every link in <paramref name="graph"/> (not inside child graphs).</summary>
    public static IEnumerable<Reference> References(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsCpuSprite(node.Kind) && ReadLink(node.Parameters) is { } link)
                yield return new(node.Id, null, link);
            else if (GpuParticleEditorService.IsGpu(node.Kind) && HasGpuState(node))
                foreach (var (flow, settings) in GpuParticleEditorService.ReadState(node).RendererSettings)
                    if (settings.SpriteLibrary is { } gpuLink)
                        yield return new(node.Id, flow, gpuLink);
        }
    }

    /// <summary>
    /// Compile-time resolution (shared-libraries.md §1.2): every linked renderer at any depth gets the latest content of
    /// its asset as its copy and the asset's revision. <paramref name="load"/> throws when a build needs the asset; when
    /// it returns null the renderer keeps its copy (the editor's refresh).
    /// </summary>
    public static GraphSnapshot Resolve(GraphSnapshot graph, Func<Guid, SpriteAnimationAsset?> load)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes)
        {
            var result = node;
            if (node.ChildGraph is { } child)
            {
                var resolved = Resolve(child, load);
                if (!ReferenceEquals(resolved, child)) result = result with { ChildGraph = resolved };
            }
            if (IsCpuSprite(result.Kind) && ReadLink(result.Parameters) is { } link && load(link.Id) is { } asset)
                result = WithLink(result, link with { Revision = asset.Revision }, asset.Animation, asset.Composition);
            else if (GpuParticleEditorService.IsGpu(result.Kind) && HasGpuState(result))
            {
                var state = GpuParticleEditorService.ReadState(result);
                if (state.RendererSettings.Values.Any(settings => settings.SpriteLibrary is not null))
                {
                    var renderers = state.RendererSettings.ToDictionary(pair => pair.Key, pair =>
                    {
                        if (pair.Value.SpriteLibrary is not { } gpuLink || load(gpuLink.Id) is not { } asset) return pair.Value;
                        return pair.Value with
                        {
                            SpriteLibrary = gpuLink with { Revision = asset.Revision },
                            SpriteAnimation = asset.Animation, SpriteComposition = asset.Composition
                        };
                    });
                    result = result with { Parameters = (result.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId)
                        .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState",
                            JsonSerializer.SerializeToElement(state with { RendererSettings = renderers }, GpuParticleEditorService.Json)))
                        .ToArray() };
                }
            }
            changed |= !ReferenceEquals(result, node);
            nodes.Add(result);
        }
        return changed ? graph with { Nodes = nodes.AsReadOnly() } : graph;
    }

    /// <summary>A loader over library folders (the first that has the asset); null when none has it.</summary>
    public static Func<Guid, SpriteAnimationAsset?> Loader(IEnumerable<string> directories)
    {
        var stores = directories.Where(directory => !string.IsNullOrWhiteSpace(directory))
            .Select(directory => Store(Path.GetFullPath(directory))).ToArray();
        var cache = new Dictionary<Guid, SpriteAnimationAsset>();
        return id =>
        {
            if (cache.TryGetValue(id, out var found)) return found;
            foreach (var store in stores)
                if (store.Exists(id)) return cache[id] = store.Load(id);
            throw new InvalidDataException($"Sprite Animation library asset {id} was not found. Set the library folder, or use the embedded copies.");
        };
    }

    private static bool IsCpuSprite(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == "CpuParticleSpriteDraw";

    private static bool HasGpuState(GraphNodeSnapshot node) =>
        node.Parameters?.Any(p => p.Id == GpuParticleEditorService.ParameterId) == true;
}
