using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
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
    /// <summary>
    /// The renderer card <paramref name="rendererId"/> of a CPU or GPU Particle (#181: both keep their particle → material
    /// links on the card and take the Procedural Material on the card's own Material pin). FlowId is the GPU render step.
    /// </summary>
    public static ParticleMaterialBindingContext? Resolve(GraphSnapshot root, Guid rendererId)
    {
        ParticleMaterialBindingContext? Visit(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                var gpu = GpuParticleEditorService.IsGpu(node.Kind);
                var draw = CpuParticleSchema.IsContainer(node.Kind) || gpu
                    ? node.ChildGraph?.Nodes.FirstOrDefault(n => n.Id == rendererId &&
                        (RibbonRendererSchema.Is(n.Kind) || (gpu ? GpuRenderGraph.IsRenderer(n.Kind) : CpuParticleSchema.IsRenderer(n.Kind)))) : null;
                if (draw is not null)
                {
                    var ribbon = RibbonRendererSchema.Is(draw.Kind); // #341: no flow step, no topology outputs
                    var flowId = gpu && !ribbon ? GpuRenderGraph.FlowId(draw) : null;
                    var port = RendererInputs.OuterPin(node.ChildGraph, draw.Id, RendererInputs.MaterialPort) ?? "";
                    var flat = GroupBoundaryLowering.Lower(scope);
                    var source = flat.Connections.SingleOrDefault(e => e.TargetNodeId == node.Id && e.TargetPortId == port);
                    var material = source is null ? null : flat.Nodes.FirstOrDefault(n => n.Id == source.SourceNodeId);
                    var parameters = material is not null && ProceduralResourceSchema.Name(material.Kind) == "ProceduralMaterial"
                        ? ParticleMaterialBindings.Parameters(material) : [];
                    return new(draw, node, material,
                        parameters, gpu ? flowId ?? "" : null,
                        gpu || ribbon ? null : ParticleTopology.Read(node.Parameters));
                }
                if (node.ChildGraph is { } child && !CpuParticleSchema.IsContainer(node.Kind))
                    if (Visit(child) is { } result) return result;
            }
            return null;
        }
        return Visit(RerouteLowering.Lower(root));
    }
}
