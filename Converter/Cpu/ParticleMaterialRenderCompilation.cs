using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>Bakes renderer links into ordinary shared pixel programs; no adapter-specific mapping logic.</summary>
internal static class ParticleMaterialRenderCompilation
{
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);
    internal static Guid MaterialId(Guid renderer, string? flow, Guid material) => new(
        SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.MaterialLinks.v1:{renderer:D}:{flow}:{material:D}")).AsSpan(0, 16), true);

    internal static ParticleMaterialParameter[] DeclaredParameters(GraphSnapshot graph, Guid material)
    {
        var node = GroupBoundaryLowering.Lower(graph).Nodes.Single(n => n.Id == material);
        return ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(node));
    }

    internal static Guid Specialize(JsonObject scene, Guid material, Guid renderer, string? flow,
        IReadOnlyList<ParticleMaterialBinding> bindings, bool gpu = false, List<int>? customSlots = null,
        IReadOnlyList<ParticleMaterialCustomSource>? gpuSources = null, IReadOnlyList<ParticleMaterialParameter>? declaredParameters = null,
        IReadOnlyList<int>? modelSlots = null)
    {
        if (bindings.Count == 0) return material;
        var resources = scene["proceduralResources"]?.AsArray()
            ?? throw new InvalidDataException("Particle material links require a Procedural Material.");
        var source = resources.SingleOrDefault(r => r?["nodeId"]?.GetValue<Guid>() == material)
            ?? throw new InvalidDataException("Particle material definition is missing.");
        var clone = source.DeepClone().AsObject();
        var recipe = clone["recipe"]!.Deserialize<ProceduralRecipe>(Json)!;
        var ops = recipe.Operations.ToArray();
        var declarations = (declaredParameters ?? ParticleMaterialBindings.Parameters(recipe)).ToDictionary(p => p.Id);
        foreach (var binding in bindings)
        {
            if (!declarations.TryGetValue(binding.ParameterId, out var declaration))
                throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            ParticleMaterialBindings.Channels(binding, declaration.Width, gpu);
        }
        // Keep authoring links for disconnected parameters; transfer only live reads.
        bindings = bindings.Where(b => ops.Any(op => op.Kind == 38 && op.Link == b.ParameterId)).ToArray();
        if (bindings.Count == 0) return material;
        if (gpu) bindings = bindings.Select(b => ParticleMaterialBindings.ResolveGpuSource(b, gpuSources ?? [])).ToArray();
        var channelsByParameter = bindings.ToDictionary(b => b.ParameterId, b =>
        {
            var declaration = ops.FirstOrDefault(op => op.Kind == 38 && op.Link == b.ParameterId)
                ?? throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            return ParticleMaterialBindings.Channels(b, declaration.ParameterWidth, gpu);
        });
        // #337: a model's material reads the lanes its Render Graph fills (ModelParticleValues).
        var slotMap = modelSlots?.ToList() ?? Enumerable.Range(0, 16).ToList();
        var requested = channelsByParameter.Values.SelectMany(c => c).Where(c => c >= 8).Select(c => c - 8).Distinct().ToArray();
        var occupied = requested.Where(slot => slot < 16).ToHashSet();
        foreach (var op in ops.Where(op => op.Kind == 38 && op.Values[3] == 0 && !channelsByParameter.ContainsKey(op.Link)))
            for (var c = 0; c < op.ParameterWidth; ++c) occupied.Add((int)op.Values[0] * 4 + (int)op.Values[1] + c);
        foreach (var slot in requested.Where(slot => modelSlots is null && !gpu && slot >= 16))
        {
            var lane = Enumerable.Range(0, 16).FirstOrDefault(lane => !occupied.Contains(lane), -1);
            if (lane < 0) { lane = slotMap.Count; slotMap.Add(slot); }
            else slotMap[lane] = slot;
            occupied.Add(lane);
        }
        if (modelSlots is null && !gpu && requested.Any(slot => slot >= 16))
        {
            if (gpu || customSlots is null) throw new InvalidDataException("Custom slot remapping requires a CPU renderer.");
            customSlots.AddRange(slotMap);
        }
        foreach (var binding in bindings)
        {
            var declaration = ops.FirstOrDefault(op => op.Kind == 38 && op.Link == binding.ParameterId);
            if (declaration is null)
                throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            var channels = channelsByParameter[binding.ParameterId].Select(channel => gpu || channel < 8 ? channel : 8 + slotMap.IndexOf(channel - 8)).ToArray();
            for (var i = 0; i < ops.Length; ++i)
            {
                if (ops[i].Kind != 38 || ops[i].Link != binding.ParameterId) continue;
                var values = new float[12];
                values[2] = declaration.ParameterWidth; values[3] = 1;
                for (var c = 0; c < channels.Length; ++c) values[4 + c] = channels[c];
                if (gpuSources?.SingleOrDefault(s => s.Attribute == binding.Attribute) is { } gpuSource)
                    for (var c = 0; c < channels.Length; ++c) values[8 + c] = gpuSource.ScalarKind;
                ops[i] = ops[i] with { Values = values };
                foreach (var input in clone["inputs"]!.AsArray())
                    for (var block = 0; block < 3; ++block)
                        if (input!["id"]!.GetValue<string>() == ProceduralResourceSchema.Port(ops[i].Id, block))
                        {
                            input["sourceNodeId"] = null;
                            input["defaults"] = JsonSerializer.SerializeToNode(values.Skip(block * 4).Take(4), Json);
                        }
            }
        }
        recipe = recipe with { Operations = ops };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        var id = MaterialId(renderer, flow, material);
        clone["nodeId"] = JsonValue.Create(id);
        clone["recipe"] = JsonSerializer.SerializeToNode(recipe, Json);
        // The effective recipe already contains full default blocks. Retained
        // inputs may have scalar widths, so they cannot be treated as Vector4s.
        var node = new GraphNodeSnapshot(id, new("ProceduralMaterial"), "Material", 0, 0, "Material", GraphPortCategory.Parameter);
        clone["definition"] = ProceduralDefinitionWriter.Encode("ProceduralMaterial", recipe, node,
            Array.Empty<GraphConnectionSnapshot>().ToLookup(e => e.TargetNodeId));
        if (resources.Count >= 64) throw new InvalidDataException("Renderer material links exceed the 64 procedural resources per scope limit.");
        resources.Add(clone);
        return id;
    }

    internal static byte[] ApplyGpu(byte[] bytes, GraphSnapshot graph)
    {
        var flat = GroupBoundaryLowering.Lower(graph);
        var scene = JsonNode.Parse(bytes)!.AsObject();
        var nodes = flat.Nodes.ToDictionary(n => n.Id);
        var incoming = flat.Connections.ToLookup(e => e.TargetNodeId);
        var changed = false;
        foreach (var node in nodes.Values.Where(n => GpuParticleEditorService.IsGpu(n.Kind)))
        {
            var state = GpuParticleEditorService.ReadState(node);
            foreach (var flow in state.Program.Flow.Where(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite))
            {
                // #181: the links and the Procedural Material live on this renderer's card and its own Material pin.
                var child = GpuRenderGraph.Synchronize(node.ChildGraph, state, node.Id);
                var renderer = GpuRenderGraph.Renderer(child, flow.Id);
                var bindings = ParticleMaterialBindings.Read(renderer?.Parameters);
                if (bindings.Count == 0) continue;
                if (state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer == GpuSpriteRenderer.Metaball)
                    throw new InvalidDataException(CpuParticleCompilation.MetaballMaterialLinksUnsupported);
                if (state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer == GpuSpriteRenderer.Decal)
                    throw new InvalidDataException(DecalRenderer.MaterialLinksUnsupported);
                var pin = renderer is not null ? RendererInputs.OuterPin(child, renderer.Id, RendererInputs.MaterialPort) : null;
                var material = pin is null ? null : ProceduralProgramBindings.Source(node, pin, "ProceduralMaterial", nodes,
                    incoming, new Dictionary<Guid, IReadOnlyList<Guid>>());
                if (material is null) throw new InvalidDataException("Particle material links require a Procedural Material.");
                var materialNode = nodes[material.Value];
                var parameters = ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(materialNode));
                Specialize(scene, material.Value, node.Id, flow.Id, bindings, gpu: true,
                    gpuSources: ParticleMaterialBindings.GpuSources(state.Program.Attributes), declaredParameters: parameters);
                changed = true;
            }
        }
        return changed ? JsonSerializer.SerializeToUtf8Bytes(scene, Json) : bytes;
    }
}
