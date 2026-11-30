using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Compilation;

/// <summary>Bakes renderer links into ordinary shared pixel programs; no adapter-specific mapping logic.</summary>
internal static class ParticleMaterialRenderCompilation
{
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);
    internal static Guid MaterialId(Guid renderer, string? flow, Guid material) => new(
        SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.MaterialLinks.v1:{renderer:D}:{flow}:{material:D}")).AsSpan(0, 16), true);

    internal static Guid Specialize(JsonObject scene, Guid material, Guid renderer, string? flow,
        IReadOnlyList<ParticleMaterialBinding> bindings, bool gpu = false)
    {
        if (bindings.Count == 0) return material;
        var resources = scene["proceduralResources"]?.AsArray()
            ?? throw new InvalidDataException("Particle material links require a Procedural Material.");
        var source = resources.SingleOrDefault(r => r?["nodeId"]?.GetValue<Guid>() == material)
            ?? throw new InvalidDataException("Particle material definition is missing.");
        var clone = source.DeepClone().AsObject();
        var recipe = clone["recipe"]!.Deserialize<ProceduralRecipe>(Json)!;
        var ops = recipe.Operations.ToArray();
        var bound = new HashSet<string>(StringComparer.Ordinal);
        foreach (var binding in bindings)
        {
            var declaration = ops.FirstOrDefault(op => op.Kind == 38 && op.Id == binding.ParameterId);
            if (declaration is null)
                throw new InvalidDataException("A linked material parameter was removed. Clear its renderer link.");
            var channels = ParticleMaterialBindings.Channels(binding, declaration.ParameterWidth, gpu);
            if (!bound.Add(declaration.ParameterName!)) throw new InvalidDataException("A material parameter has duplicate renderer links.");
            for (var i = 0; i < ops.Length; ++i)
            {
                if (ops[i].Kind != 38 || ops[i].ParameterName != declaration.ParameterName) continue;
                if (ops[i].ParameterWidth != declaration.ParameterWidth)
                    throw new InvalidDataException("Material parameters with the same name must have the same type.");
                var values = new float[12];
                values[2] = declaration.ParameterWidth; values[3] = 1;
                for (var c = 0; c < channels.Length; ++c) values[4 + c] = channels[c];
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
        var defaults = clone["inputs"]!.AsArray().Select(input => new NodeParameterSnapshot(
            input!["id"]!.GetValue<string>(), "vector4", JsonSerializer.SerializeToElement(input["defaults"], Json))).ToArray();
        var node = new GraphNodeSnapshot(id, new("ProceduralMaterial"), "Material", 0, 0, "Material", GraphPortCategory.Parameter, Parameters: defaults);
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
            foreach (var flow in state.Program.Flow.Where(f => f.Kind == LibraGpu.Core.FlowKind.RenderBillboard))
            {
                var bindings = ParticleMaterialBindings.Read(node.Parameters, flow.Id);
                if (bindings.Count == 0) continue;
                var material = ProceduralProgramBindings.Source(node, "proceduralMaterial", "ProceduralMaterial", nodes,
                    incoming, new Dictionary<Guid, IReadOnlyList<Guid>>());
                if (material is null) throw new InvalidDataException("Particle material links require a Procedural Material.");
                Specialize(scene, material.Value, node.Id, flow.Id, bindings, gpu: true);
                changed = true;
            }
        }
        return changed ? JsonSerializer.SerializeToUtf8Bytes(scene, Json) : bytes;
    }
}
