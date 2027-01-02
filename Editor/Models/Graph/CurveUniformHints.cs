using System.Text.Json;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #552: what the Problems list says about a Point Set Sample with Curve uniform in the Spawn of particles that have a rate. The pick spreads the
/// particles born in one step along the curve. With a rate these are only a few, so all of them come from the same few places, and how many places
/// there are depends on the frame rate. A burst alone is what the pick is for.
/// </summary>
internal static class CurveUniformHints
{
    public const string TextKey = "PointSet.UniformWithRate";

    /// <param name="Path">The nodes from the graph down to the Point Set Sample. In a GPU Particle's own kernel the last one is the particle.</param>
    public sealed record Found(IReadOnlyList<Guid> Path, string Sample, string Particle);

    /// <summary>Whether a graph, or one below it, has the pick at all; a level without it needs no look at the whole effect.</summary>
    public static bool Has(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsUniform(node) || GpuParticleEditorService.IsGpu(node.Kind) && GpuParticleEditorService.ReadState(node).Program.Kernels.Any(kernel => kernel.Nodes.Any(IsUniform)) ||
        node.ChildGraph is { } child && Has(child));

    /// <summary>The samples in this graph and in the groups in it. An Effect node's own file is where its hint belongs.</summary>
    public static IEnumerable<Found> Of(GraphSnapshot graph) => Of(graph, []);

    private static IEnumerable<Found> Of(GraphSnapshot graph, Guid[] path)
    {
        foreach (var node in graph.Nodes)
        {
            Guid[] here = [.. path, node.Id];
            if (ParticleEmission.IsContainer(node.Kind))
            {
                var samples = InSpawn(node, here).ToArray();
                if (samples.Length > 0 && HasRate(node))
                    foreach (var (at, name) in samples) yield return new(at, name, node.Name);
            }
            else if ((node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup) &&
                     EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
                foreach (var found in Of(child, here)) yield return found;
        }
    }

    private static IEnumerable<(Guid[] Path, string Name)> InSpawn(GraphNodeSnapshot particle, Guid[] path)
    {
        if (CpuParticleSchema.IsContainer(particle.Kind))
            return (particle.ChildGraph?.Nodes ?? []).Where(stage => CpuParticleSchema.Name(stage.Kind) == "CpuParticleSpawn" && stage.ChildGraph is not null)
                .SelectMany(stage => Samples(stage.ChildGraph!, [.. path, stage.Id]));
        if (particle.Kind != GpuParticleEditorService.Kind) return [];
        var program = GpuParticleEditorService.ReadState(particle).Program;
        var own = program.Kernels.Where(kernel => kernel.Stage == LiberaFx.Converter.Gpu.KernelStage.Spawn && kernel.Nodes.Any(IsUniform))
            .Select(_ => (path, GraphNodeDefinition.Find(new("PointSetSample"))!.Name));
        var groups = GpuKernelGroups.Stages(particle);
        return own.Concat((particle.ChildGraph?.Nodes ?? []).Where(node => node.ChildGraph is not null && groups.GetValueOrDefault(node.Id) == NodePlace.GpuSpawn)
            .SelectMany(group => Samples(group.ChildGraph!, [.. path, group.Id])));
    }

    private static IEnumerable<(Guid[] Path, string Name)> Samples(GraphSnapshot graph, Guid[] path)
    {
        foreach (var node in graph.Nodes)
        {
            Guid[] here = [.. path, node.Id];
            if (IsUniform(node) && graph.Connections.Any(edge => edge.SourceNodeId == node.Id)) yield return (here, node.Name);
            if (node.ChildGraph is { } child)
                foreach (var found in Samples(child, here)) yield return found;
        }
    }

    private static bool IsUniform(GraphNodeSnapshot node) => node.Kind.Value == "PointSetSample" &&
        node.Parameters?.FirstOrDefault(value => value.Id == "domain")?.Value is { ValueKind: JsonValueKind.String } pick && pick.GetString() == "uniform";

    private static bool IsUniform(LiberaFx.Converter.Gpu.GpuNode node) => node.Op == LiberaFx.Converter.Gpu.GpuOp.PointSetSample &&
        node.ComponentIndex is { } pick && LiberaFx.Converter.Gpu.GpuPointSets.Domains.ElementAtOrDefault(pick) == "uniform";

    // A rate that is wired counts: it is there to be more than 0. A graph from before the Emission stage gets the stage first.
    private static bool HasRate(GraphNodeSnapshot particle)
    {
        var stage = ParticleEmission.Stage(particle.ChildGraph) ?? ParticleEmission.Stage(ParticleEmission.Complete(new([particle], [])).Nodes[0].ChildGraph);
        return stage?.ChildGraph is { } emission && Rate(emission);
    }

    private static bool Rate(GraphSnapshot emission) => emission.Nodes.Any(node => node.ChildGraph is { } child && Rate(child) ||
        CpuParticleSchema.Name(node.Kind) == "EmitterRate" && emission.Connections.Any(edge => edge.SourceNodeId == node.Id) &&
        (emission.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "rate") ||
         node.Parameters?.FirstOrDefault(value => value.Id == "rate")?.Value is not { ValueKind: JsonValueKind.Number } rate || rate.GetDouble() > 0));
}
