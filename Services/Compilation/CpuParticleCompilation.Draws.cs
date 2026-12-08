using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Services.Compilation;

// CPU particle draws: render configuration descriptors and scene draws.
public static partial class CpuParticleCompilation
{
    public static object[] Draws(GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options = null)
    {
        ParticleTopology.RejectUnsupported(graph);
        return CollectDraws(graph, resources, options);
    }

    private static object[] CollectDraws(GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options)
    {
        var flat = GroupBoundaryLowering.Lower(ProceduralLowering.Lower(graph));
        var systems = new List<(GraphNodeSnapshot Node, IReadOnlyList<Guid> Scope)>();
        void Visit(GraphSnapshot current, IReadOnlyList<Guid> scope)
        {
            foreach (var node in current.Nodes)
            {
                if (node.Kind == GraphNodeKind.SpawnableGroup)
                {
                    continue;
                }
                if (CpuParticleSchema.IsContainer(node.Kind))
                {
                    systems.Add((node, ResourceIdentityScope.Child(scope, node.Id)));
                }
                else if (node.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(node.Kind))
                {
                    Visit(child, ResourceIdentityScope.Child(scope, node.Id));
                }
            }
        }
        Visit(graph, []);
        foreach (var item in systems)
        {
            foreach (var draw in item.Node.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)))
            {
                var renderer = GraphNodeDefinition.Find(draw.Kind);
                if (renderer is null || (renderer.TypeId != SpriteDrawTypeId && renderer.TypeId != SpriteAnimationDrawTypeId &&
                        renderer.TypeId != ModelDrawTypeId))
                {
                    var type = renderer?.QualifiedName ?? draw.Kind.Value;
                    throw new InvalidDataException(
                        $"CPU renderer '{type}' (node {draw.Id:D}) is not supported by this compiler. " +
                        "Replace it with CPU Particle Sprite Draw or CPU Particle Sprite Animation Draw.");
                }
            }
        }
        var flatNodes = flat.Nodes.ToDictionary(n => n.Id);
        var flatIncoming = flat.Connections.ToLookup(e => e.TargetNodeId);
        var emptyScopes = new Dictionary<Guid, IReadOnlyList<Guid>>();
        var hidden = options?.HiddenPreviewNodeIds;
        return systems
            .Where(item => hidden is not { Count: > 0 } || !hidden.Contains(item.Node.Id))
            .SelectMany(item => item.Node.ChildGraph!.Nodes
                .Where(node => CpuParticleSchema.IsRenderer(node.Kind) &&
                               (hidden is not { Count: > 0 } || !hidden.Contains(node.Id)))
                .Select(draw =>
        {
            var system = item.Node;
            if (GraphNodeDefinition.Find(draw.Kind)!.TypeId == ModelDrawTypeId)
            {
                // A model at each particle: the model description of a model draw, placed by the Render Graph.
                var modelScope = resources?.GetInstancePath(draw.Id, item.Scope) ?? item.Scope;
                var modelRows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                    ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
                return (object)new CpuParticleModelDescriptor(system.Id, "model",
                    Convert.ToBase64String(RenderGraphCompilation.Compile(draw, resources, options).Binary), modelRows,
                    ParticleModelPayload.Create(draw, resources, modelScope)) { RendererId = draw.Id };
            }
            JsonElement? OptionalParam(string id) => draw.Parameters?.FirstOrDefault(p => p.Id == id)?.Value;
            var isSpriteAnim = GraphNodeDefinition.Find(draw.Kind)!.TypeId == SpriteAnimationDrawTypeId;
            var path = "builtin:white";
            var scope = resources?.GetInstancePath(draw.Id, item.Scope) ?? item.Scope;
            if (isSpriteAnim && OptionalParam("assetPath") is { ValueKind: JsonValueKind.String } spritePath)
            {
                path = spritePath.GetString() ?? "builtin:white";
                path = resources?.ResolvePath(draw.Id, "assetPath", "texture", path, scope) ?? path;
                if (path != "builtin:white") EngineAssetPath.Validate(path);
            }

            var materialEdge = system.ChildGraph.Connections.SingleOrDefault(e =>
                e.TargetNodeId == draw.Id && e.TargetPortId == "material");
            var outerPortId = materialEdge is not null
                ? CpuParticleSchema.PortId(materialEdge.SourceNodeId)
                : "proceduralMaterial";
            var outerMatEdge = flatIncoming[system.Id].FirstOrDefault(e => e.TargetPortId == outerPortId);
            var engineMaterialNode = outerMatEdge is not null &&
                flatNodes.TryGetValue(outerMatEdge.SourceNodeId, out var outerSrc) &&
                GraphNodeDefinition.Find(outerSrc.Kind)?.TypeName == "EngineMaterial"
                ? outerSrc
                : null;
            Guid? proceduralTexture = null;
            var proceduralMaterial = materialEdge is not null
                ? ProceduralProgramBindings.Source(system, CpuParticleSchema.PortId(materialEdge.SourceNodeId),
                    "ProceduralMaterial", flatNodes, flatIncoming, emptyScopes)
                : ProceduralProgramBindings.Source(system, "proceduralMaterial", "ProceduralMaterial",
                    flatNodes, flatIncoming, emptyScopes);

            var matSourceNode = engineMaterialNode ?? draw;
            var matScope = engineMaterialNode is not null
                ? (resources?.GetInstancePath(engineMaterialNode.Id, item.Scope) ?? item.Scope)
                : scope;
            var baseDrawDef = GraphNodeDefinition.All.Single(d => d.Kind == matSourceNode.Kind);
            var drawDef = RenderNodeSchema.Effective(baseDrawDef, matSourceNode.Parameters);
            var materialEntries = engineMaterialNode is null ? [] : RenderNodeSchema.Read(drawDef, matSourceNode.Parameters);
            var materialSlots = engineMaterialNode is null ? [] : RenderNodeSchema.ReadMaterials(drawDef, matSourceNode.Parameters);
            var materials = materialSlots
                .Where(slot => !string.IsNullOrEmpty(slot.Path) ||
                    resources?.HasResourceUse(matSourceNode.Id, $"material:{slot.Slot}", matScope) == true)
                .Select(slot => new
                {
                    slot = slot.Slot,
                    path = resources?.ResolvePath(matSourceNode.Id, $"material:{slot.Slot}", "material",
                        slot.Path, matScope) ?? slot.Path
                }).ToArray();
            var textures = materialEntries.Where(entry => entry.Kind == "texture")
                .Select(entry =>
                {
                    var rawTex = matSourceNode.Parameters?.FirstOrDefault(p => p.Id == entry.Id)?.Value.GetString()
                        ?? drawDef.Parameters.Single(p => p.Id == entry.Id).DefaultValue.GetString() ?? "";
                    return new
                    {
                        name = entry.Name,
                        slot = entry.Slot,
                        path = resources?.ResolvePath(matSourceNode.Id, "texture:" + entry.Id, "texture", rawTex, matScope) ?? rawTex,
                        association = RenderNodeSchema.MaterialAssociation(entry),
                        index = entry.Index
                    };
                }).ToArray();
            var inputs = materialEntries.Where(entry => entry.Kind != "texture")
                .Select(entry =>
                {
                    var declared = drawDef.Parameters.Single(p => p.Id == entry.Id);
                    var val = matSourceNode.Parameters?.FirstOrDefault(p => p.Id == entry.Id)?.Value ?? declared.DefaultValue;
                    var defaults = entry.Kind == "scalar"
                        ? new[] { val.GetDouble() }
                        : val.EnumerateArray().Select(v => v.GetDouble()).ToArray();
                    var source = flatIncoming[matSourceNode.Id].SingleOrDefault(e => e.TargetPortId == entry.Id);
                    return new
                    {
                        id = entry.Id,
                        width = defaults.Length,
                        sourceNodeId = source is null ? (Guid?)null : source.SourceNodeId,
                        sourceComponent = 0,
                        defaults,
                        materialParameter = new
                        {
                            name = entry.Name,
                            slot = entry.Slot,
                            association = RenderNodeSchema.MaterialAssociation(entry),
                            index = entry.Index
                        }
                    };
                }).ToArray();

            if (proceduralMaterial is not null) path = "builtin:procedural-material";
            var blend = OptionalParam("blendMode") is { ValueKind: JsonValueKind.String } bm ? bm.GetString() : "Alpha";
            var scale = OptionalParam("drawScale") is { ValueKind: JsonValueKind.Number } ds ? ds.GetDouble() : 1.0;
            var spriteAnimation = isSpriteAnim ? ParticleSpriteAnimation.Compile(
                SpriteAnimationData.Deserialize(OptionalParam("spriteData") ?? default),
                SpriteCompositionData.Deserialize(OptionalParam("compositionData") ?? default)) : null;
            if (path.Length == 0 || blend is not ("Alpha" or "Additive") || scale <= 0)
            {
                throw new InvalidDataException("CPU Sprite Draw needs Alpha/Additive blend and positive draw scale.");
            }
            var rows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
            var renderGraph = RenderGraphCompilation.Compile(draw, resources, options);
            return (object)new CpuParticleDrawDescriptor(
                system.Id, path, blend, scale, Convert.ToBase64String(renderGraph.Binary), rows,
                spriteAnimation,
                proceduralTexture,
                proceduralMaterial,
                materials.Length > 0 ? materials : null,
                textures.Length > 0 ? textures : null,
                inputs.Length > 0 ? inputs : null)
            {
                RendererId = draw.Id,
                AttributeBindings = ParticleMaterialBindings.Read(draw.Parameters)
            };
        })).ToArray();
    }

    private sealed record CpuParticleModelDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("model")] object Model)
    {
        [JsonIgnore] public Guid RendererId { get; init; }
    }

    private sealed record CpuParticleDrawDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("assetPath")] string AssetPath,
        [property: JsonPropertyName("blendMode")] string BlendMode,
        [property: JsonPropertyName("drawScale")] double DrawScale,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("spriteAnimation")] ParticleSpriteAnimation? SpriteAnimation,
        [property: JsonPropertyName("proceduralTexture"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? ProceduralTexture,
        [property: JsonPropertyName("proceduralMaterial"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? ProceduralMaterial,
        [property: JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] object[]? Materials,
        [property: JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] object[]? Textures,
        [property: JsonPropertyName("inputs"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] object[]? Inputs)
    {
        [JsonIgnore] public Guid RendererId { get; init; }
        [JsonIgnore] public IReadOnlyList<ParticleMaterialBinding> AttributeBindings { get; init; } = [];
    }

    public static byte[] AddDraws(byte[] scene, GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options = null)
    {
        ParticleTopology.RejectUnsupported(graph);
        if (!Contains(graph))
        {
            return scene;
        }
        var root = System.Text.Json.Nodes.JsonNode.Parse(scene)!.AsObject();
        var descriptors = CollectDraws(graph, resources, options);
        var draws = JsonSerializer.SerializeToNode(descriptors);
        if (draws!.AsArray().Any(d => d?["proceduralMaterial"] is not null || d?["proceduralTexture"] is not null))
        {
            var flat = GroupBoundaryLowering.Lower(graph);
            var flatNodes = flat.Nodes.Where(n => n.Kind != GraphNodeKind.SpawnableGroup).ToDictionary(n => n.Id);
            var flatIncoming = flat.Connections.ToLookup(e => e.TargetNodeId);
            var compiledProc = ProceduralProgramBindings.Resources(flatNodes, flatIncoming,
                new Dictionary<Guid, IReadOnlyList<Guid>>());
            if (compiledProc.Length > 0)
            {
                var procArray = root["proceduralResources"] as System.Text.Json.Nodes.JsonArray;
                if (procArray is null)
                {
                    procArray = new System.Text.Json.Nodes.JsonArray();
                    root["proceduralVersion"] = 1;
                    root["proceduralResources"] = procArray;
                }
                var existingIds = procArray
                    .Select(item => item?["nodeId"]?.GetValue<Guid>())
                    .Where(id => id.HasValue)
                    .Select(id => id!.Value)
                    .ToHashSet();
                var serializedProc = JsonSerializer.SerializeToNode(compiledProc, new JsonSerializerOptions(JsonSerializerDefaults.Web))!.AsArray();
                foreach (var entry in serializedProc)
                {
                    if (entry?["nodeId"] is { } idNode && existingIds.Add(idNode.GetValue<Guid>()))
                    {
                        procArray.Add(entry.DeepClone());
                    }
                }
            }
        }
        for (var index = 0; index < descriptors.Length; ++index)
        {
            if (descriptors[index] is not CpuParticleDrawDescriptor descriptor || descriptor.AttributeBindings.Count == 0) continue;
            if (descriptor.ProceduralMaterial is not { } material)
                throw new InvalidDataException("Particle material links require a Procedural Material.");
            var customSlots = new List<int>();
            draws![index]!["proceduralMaterial"] = JsonValue.Create(ParticleMaterialRenderCompilation.Specialize(
                root, material, descriptor.RendererId, null, descriptor.AttributeBindings, customSlots: customSlots,
                declaredParameters: ParticleMaterialRenderCompilation.DeclaredParameters(graph, material)));
            if (customSlots.Count > 0) draws[index]!["materialCustomSlots"] = JsonSerializer.SerializeToNode(customSlots);
        }
        // 7: model renderers (kind "model").
        root["cpuParticleVersion"] = draws!.AsArray().Any(d => d?["kind"]?.GetValue<string>() == "model") ? 7 :
            draws.AsArray().Any(d => d?["materialCustomSlots"] is not null) ? 6 : draws.AsArray().Any(d =>
            d?["proceduralMaterial"] is not null || d?["proceduralTexture"] is not null ||
            d?["materials"] is not null) ? 5 :
            draws.AsArray().Any(d => d?["spriteAnimation"] is not null) ? 4 :
            draws.AsArray().Any(d => d?["drawMatrixRowNodeIds"] is not null) ? 2 : 1;
        root["cpuParticles"] = draws;
        var result=JsonSerializer.SerializeToUtf8Bytes(root);
        if (result.Length>4*1024*1024) throw new InvalidDataException("CPU particle render configuration exceeds 4 MiB.");
        return result;
    }
}
