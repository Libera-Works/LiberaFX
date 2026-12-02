using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Assets;

public sealed record ParticleMaterialBindingContext(GraphNodeSnapshot Renderer, GraphNodeSnapshot? System,
    GraphNodeSnapshot? Material, ParticleMaterialParameter[] Parameters, string? FlowId,
    ParticleTopologySettings? Topology = null)
{
    public bool IsGpu => FlowId is not null;
}

public static class ParticleMaterialBindingAuthoring
{
    public static ParticleMaterialBindingContext? Resolve(GraphSnapshot root, Guid rendererId, string? flowId = null)
    {
        ParticleMaterialBindingContext? Visit(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                var draw = flowId is null && CpuParticleSchema.IsContainer(node.Kind)
                    ? node.ChildGraph?.Nodes.FirstOrDefault(n => n.Id == rendererId && CpuParticleSchema.IsRenderer(n.Kind)) : null;
                if (draw is not null || flowId is not null && node.Id == rendererId && GpuParticleEditorService.IsGpu(node.Kind))
                {
                    var target = draw ?? node;
                    var port = "proceduralMaterial";
                    if (draw is not null)
                    {
                        var edge = node.ChildGraph!.Connections.SingleOrDefault(e => e.TargetNodeId == draw.Id && e.TargetPortId == "material");
                        port = edge is null ? "" : CpuParticleSchema.PortId(edge.SourceNodeId);
                    }
                    var flat = GroupBoundaryLowering.Lower(scope);
                    var source = flat.Connections.SingleOrDefault(e => e.TargetNodeId == node.Id && e.TargetPortId == port);
                    var material = source is null ? null : flat.Nodes.FirstOrDefault(n => n.Id == source.SourceNodeId);
                    var recipe = material is not null && ProceduralResourceSchema.Name(material.Kind) == "ProceduralMaterial"
                        ? ProceduralResourceSchema.ReadEffective(GraphNodeDefinition.Find(material.Kind)!, material.Parameters) : null;
                    return new(target, draw is null ? null : node, material,
                        recipe is null ? [] : ParticleMaterialBindings.Parameters(recipe), flowId,
                        draw is null ? null : ParticleTopology.Read(node.Parameters));
                }
                if (node.ChildGraph is { } child && !CpuParticleSchema.IsContainer(node.Kind))
                    if (Visit(child) is { } result) return result;
            }
            return null;
        }
        return Visit(RerouteLowering.Lower(root));
    }

    public static IReadOnlyDictionary<int, string> CustomNames(ParticleMaterialBindingContext context)
    {
        var result = new Dictionary<int, string>();
        if (context.System?.ChildGraph is not { } child) return result;
        foreach (var stage in child.Nodes.Where(n => CpuParticleSchema.IsStage(n.Kind)))
        foreach (var node in (stage.ChildGraph?.Nodes ?? []).OrderBy(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleAttributesOutput" ? 1 : 0))
        {
            if (CpuParticleSchema.Name(node.Kind) is not ("CpuParticleAttributesInput" or "CpuParticleAttributesOutput")) continue;
            var count = node.Parameters?.FirstOrDefault(p => p.Id == "customCount")?.Value.GetInt32() ?? 0;
            for (var slot = 0; slot < count; ++slot) result.TryAdd(slot, $"Custom {slot}");
            if (node.Parameters?.FirstOrDefault(p => p.Id == "customNames")?.Value is not { ValueKind: JsonValueKind.String } raw ||
                string.IsNullOrEmpty(raw.GetString())) continue;
            foreach (var (key, name) in JsonSerializer.Deserialize<Dictionary<string, string>>(raw.GetString()!) ?? [])
            {
                var digits = new string(key.Reverse().TakeWhile(char.IsDigit).Reverse().ToArray());
                if (int.TryParse(digits, out var slot) && slot >= 0 && slot < count && !string.IsNullOrWhiteSpace(name))
                    result[slot] = name;
            }
        }
        // Explicit custom read/write nodes can also author storage without stage pins.
        foreach (var stage in child.Nodes.Where(n => CpuParticleSchema.IsStage(n.Kind)))
        foreach (var node in stage.ChildGraph?.Nodes ?? [])
            if (CpuParticleSchema.Name(node.Kind) is "CpuParticleCustomRead" or "CpuParticleCustomWrite")
            {
                var slot = node.Parameters?.FirstOrDefault(p => p.Id == "slot")?.Value.GetInt32() ?? 0;
                if (slot >= 0) result.TryAdd(slot, $"Custom {slot}");
            }
        return result;
    }

    public static bool HasNamedWriter(ParticleMaterialBindingContext context, string name)
    {
        bool Visit(GraphSnapshot scope) => scope.Nodes.Any(n =>
            ParticleMaterialCompilation.WriterWidth(n.Kind) > 0 &&
                n.Parameters?.FirstOrDefault(p => p.Id == "parameterName")?.Value.GetString() == name ||
            n.ChildGraph is { } child && Visit(child));
        return context.System?.ChildGraph is { } scope && Visit(scope);
    }
}
