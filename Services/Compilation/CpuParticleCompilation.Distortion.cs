using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Compilation;

// CPU and Direct Distortion Renderers (docs/design/post-process.md §1.2): camera-facing quads placed by the
// sprite Render Graph contract, drawn into the view's distortion buffer instead of colour.
public static partial class CpuParticleCompilation
{
    private static object Distortion(GraphNodeSnapshot system, GraphNodeSnapshot draw, GraphSnapshot flat,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> flatNodes, ILookup<Guid, GraphConnectionSnapshot> flatIncoming,
        IRenderResourceBindingContext? resources, IReadOnlyList<Guid> scope, VfxCompileOptions? options)
    {
        var material = RendererMaterial(system, draw, flatNodes, flatIncoming, resources, scope);
        var distortion = DistortionRendererCompilation.Read(draw, $"Distortion Renderer '{draw.Name}'",
            material.Engine is not null, material.Procedural is not null, material.Textures);
        var rows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
            ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
        return new CpuParticleDistortionDescriptor(system.Id, DistortionRendererCompilation.Kind,
            DistortionRendererCompilation.Target,
            Convert.ToBase64String(RenderGraphCompilation.Compile(draw, resources, options).Binary), rows, distortion)
        {
            Materials = material.Materials.Length > 0 ? material.Materials : null,
            Textures = material.Textures.Length > 0 ? material.Textures : null,
            AttributeBindings = ParticleMaterialBindings.Read(draw.Parameters)
        };
    }

    /// <summary>
    /// A Distortion Renderer draw. It has no "material" / "blendMode" / "drawScale": a runtime without
    /// distortion support fails to read it as a sprite instead of drawing coloured quads.
    /// </summary>
    private sealed record CpuParticleDistortionDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("target")] string Target,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("distortion")] DistortionPayload Distortion)
    {
        /// <summary>The Engine Material's slots and textures (its "Normal" texture is also in distortion.normalTexture).</summary>
        [JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Materials { get; init; }
        [JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Textures { get; init; }
        [JsonIgnore] public IReadOnlyList<ParticleMaterialBinding> AttributeBindings { get; init; } = [];
    }
}
