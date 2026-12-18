using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Lowers Flow Map Fields (a Local Field from a texture) before packaging. A GPU particle field
/// whose provider is a visible Flow Map Field becomes that particle's FlowMap2D resource with the
/// same name, and its Sample Field reads become Sample Flow Map reads. The Flow Map Field nodes of
/// the scope are removed, so no runtime ever sees them. Child Spawnable Groups are lowered with
/// their own call (they see this scope's flow maps through <paramref name="ancestors"/> there).
/// </summary>
public static class FlowMapFieldLowering
{
    /// <summary>The Flow Map Field nodes a scope's graph holds (not those of nested Spawnable Groups).</summary>
    public static IReadOnlyList<GraphNodeSnapshot> ScopeFlowMaps(GraphSnapshot graph)
    {
        var result = new List<GraphNodeSnapshot>();
        Collect(graph);
        return result;

        void Collect(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (FlowMapFieldSchema.Is(node.Kind)) result.Add(node);
                else if (node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup &&
                         !GpuParticleEditorService.IsGpu(node.Kind) && !CpuParticleSchema.HasChild(node.Kind))
                    Collect(child);
            }
        }
    }

    // A Sample Field read of a flow map: Sample Flow Map, times the field's Scale when it is not 1 (the read keeps
    // its node id, so its consumers stay wired).
    private static IEnumerable<GpuNode> Sample(GpuNode item, double scale)
    {
        if (scale == 1) return [item with { Op = GpuOp.SampleFlowMap }];
        var sample = item with { Id = item.Id + ".flowMap", Op = GpuOp.SampleFlowMap };
        var factor = new GpuNode { Id = item.Id + ".flowMapScale", Op = GpuOp.Constant, Type = GpuType.Float, Value = [scale] };
        return [sample, factor, new GpuNode { Id = item.Id, Op = GpuOp.Mul, Type = item.Type, Inputs = [sample.Id, factor.Id], SourceSpan = item.SourceSpan }];
    }

    public static GraphSnapshot Lower(GraphSnapshot graph, IReadOnlyList<GraphNodeSnapshot> ancestors)
    {
        var visible = ScopeFlowMaps(graph).Concat(ancestors).ToDictionary(node => node.Id);
        return Rewrite(graph);

        GraphSnapshot Rewrite(GraphSnapshot scope)
        {
            var removed = scope.Nodes.Where(node => FlowMapFieldSchema.Is(node.Kind)).Select(node => node.Id).ToHashSet();
            if (scope.Connections.Any(edge => removed.Contains(edge.SourceNodeId) || removed.Contains(edge.TargetNodeId)))
                throw new InvalidDataException("A Flow Map Field has no ports; remove its connections.");
            var nodes = scope.Nodes.Where(node => !removed.Contains(node.Id)).Select(node =>
                GpuParticleEditorService.IsGpu(node.Kind) && !GpuParticleEditorService.IsFluid(node.Kind) ? LowerParticle(node)
                : node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup && !CpuParticleSchema.HasChild(node.Kind)
                    ? node with { ChildGraph = Rewrite(child) } : node).ToArray();
            return removed.Count == 0 && nodes.SequenceEqual(scope.Nodes) ? scope : scope with { Nodes = nodes };
        }

        GraphNodeSnapshot LowerParticle(GraphNodeSnapshot node)
        {
            var state = GpuParticleEditorService.ReadState(node);
            var lowered = (state.Program.Fields ?? []).Where(field => field.Provider is { } provider && visible.ContainsKey(provider.ProducerNodeId)).ToArray();
            if (lowered.Length == 0) return node;
            var resources = state.Program.Resources.ToList();
            var paths = new Dictionary<string, string>(state.ResourceAssetPaths, StringComparer.Ordinal);
            foreach (var field in lowered)
            {
                var source = visible[field.Provider!.ProducerNodeId];
                if (field.Provider.OutputId != "FlowVelocity")
                    throw new InvalidDataException($"Flow Map Field '{source.Name}' does not publish field output '{field.Provider.OutputId}'.");
                var path = FlowMapFieldSchema.AssetPath(source);
                if (string.IsNullOrWhiteSpace(path))
                    throw new InvalidDataException($"Flow Map Field '{source.Name}' needs a texture.");
                if (resources.Any(resource => resource.Id == field.Name))
                    throw new InvalidDataException($"Field '{field.Name}' has the same name as a resource of GPU particle '{node.Name}'.");
                if (state.Program.Kernels.Any(kernel => kernel.Nodes.Any(item => item.Op == GpuOp.FieldInside && item.Resource == field.Name)))
                    throw new InvalidDataException($"Field Inside cannot read Flow Map Field '{source.Name}' (field '{field.Name}'); a flow map covers its whole world rectangle.");
                resources.Add(new ResourceDeclaration { Id = field.Name, Kind = ResourceKind.FlowMap2D, FlowMap = FlowMapFieldSchema.Settings(source) });
                paths[field.Name] = path;
            }
            var names = lowered.Select(field => field.Name).ToHashSet(StringComparer.Ordinal);
            var scales = lowered.ToDictionary(field => field.Name, field => FlowMapFieldSchema.Scale(visible[field.Provider!.ProducerNodeId]), StringComparer.Ordinal);
            var program = state.Program with
            {
                Resources = resources,
                Fields = (state.Program.Fields ?? []).Where(field => !names.Contains(field.Name)).ToList() is { Count: > 0 } rest ? rest : null,
                Kernels = state.Program.Kernels.Select(kernel => kernel with
                {
                    Nodes = kernel.Nodes.SelectMany(item => item.Op == GpuOp.SampleField && item.Resource is { } name && names.Contains(name)
                        ? Sample(item, scales[name]) : [item]).ToList()
                }).ToList()
            };
            var updated = state with { Program = program, ResourceAssetPaths = paths };
            return node with
            {
                Parameters = (node.Parameters ?? []).Where(parameter => parameter.Id != GpuParticleEditorService.ParameterId)
                    .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState",
                        JsonSerializer.SerializeToElement(updated, GpuParticleEditorService.Json))).ToArray()
            };
        }
    }
}
