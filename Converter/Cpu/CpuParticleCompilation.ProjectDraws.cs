using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Converter.Cpu;

// #302 (docs/design/project-renderers.md, sections 3 and 4): draws by a project's own code, kind "project".
public static partial class CpuParticleCompilation
{
    private static InvalidDataException ProjectError(GraphNodeSnapshot draw, GraphNodeDefinition definition, string problem) =>
        NodeAvailability.NodeError($"Renderer '{draw.Name}' ({definition.QualifiedName}, node {draw.Id:D}) cannot be converted: {problem}.", draw.Id, []);

    private static CpuParticleProjectDescriptor ProjectDraw(GraphNodeSnapshot system, GraphNodeSnapshot draw, GraphNodeDefinition definition, bool hasDrawMatrix,
        (GraphNodeSnapshot? Engine, Guid? Procedural, object[] Materials, object[] Textures, object[] Inputs) material,
        IRenderResourceBindingContext? resources, VfxCompileOptions? options)
    {
        var target = RenderTargets.Resolve(draw);
        if (target.Kind != RenderTargets.Framebuffer)
            throw ProjectError(draw, definition, "it sits under a Render Texture, and a project's renderer draws into the framebuffer only");
        if (material.Procedural is not null)
            throw ProjectError(draw, definition, "it has a Procedural Material, which needs LIBERA FX's own drawing. Use an Engine Material");
        if (ParticleMaterialBindings.Read(draw.Parameters).Count > 0)
            throw ProjectError(draw, definition, "it links particle values to its material. Make them outputs of the Render Graph");
        ProjectRendererValue[] values;
        try { values = ProjectRenderers.Values(draw, definition); }
        catch (InvalidDataException error) { throw ProjectError(draw, definition, error.Message); }
        var graph = RenderGraphCompilation.Compile(draw, resources, options);
        var sort = ParticleSort.Resolve(draw);
        return new(draw.Id, system.Id, "project", definition.Renderer!, definition.TypeId, Convert.ToBase64String(graph.Binary),
            hasDrawMatrix ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null, values)
        {
            ViewDependent = (uint)ViewDependenceRules.Of(graph.Results, sort),
            Target = target,
            Bounds = RendererBounds.Resolve(draw, gpu: false),
            SortMode = sort,
            SortMethod = ParticleSort.Method(draw),
            SortResolution = ParticleSort.Resolution(draw),
            MaterialNodeId = material.Engine?.Id,
            Materials = material.Materials.Length > 0 ? material.Materials : null,
            Textures = material.Textures.Length > 0 ? material.Textures : null,
            Inputs = material.Inputs.Length > 0 ? material.Inputs : null
        };
    }

    private sealed record CpuParticleProjectDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderer")] string Renderer,
        [property: JsonPropertyName("typeId")] Guid TypeId,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("values")] ProjectRendererValue[] Values)
    {
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        [JsonPropertyName("sortMode"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? SortMode { get; init; }
        [JsonPropertyName("sortMethod"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? SortMethod { get; init; }
        [JsonPropertyName("sortResolution"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public uint? SortResolution { get; init; }
        /// <summary>#285 why the draw depends on the camera (ViewDependence bits); 0 = the same for every camera.</summary>
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
        /// <summary>The Engine Material on the Material pin.</summary>
        [JsonIgnore] public Guid? MaterialNodeId { get; init; }
        [JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Materials { get; init; }
        [JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Textures { get; init; }
        [JsonPropertyName("inputs"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Inputs { get; init; }
    }
}
