using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #347 The names that the Emit Event nodes of a particle system fire (docs/design/event-points.md §8.2). An instruction holds the
/// place of its name in the sorted list of its system, and an Event Points set the mask of the places that it reads.
/// </summary>
public static class EventNames
{
    public const string EmitKind = "CpuParticleEmitEvent", Parameter = "eventName", NumberParameter = "eventNumber";

    /// <summary>The names in a CPU or GPU system, sorted; an Emit Event without a name gives the empty one.</summary>
    public static IReadOnlyList<string> Of(GraphNodeSnapshot system)
    {
        var names = new SortedSet<string>(StringComparer.Ordinal);
        if (system.KindDomain == "GpuParticle") names.UnionWith(GpuEventNames.Of(GpuParticleEditorService.ReadState(system).Program));
        else if (system.ChildGraph is { } graph) Collect(graph, names);
        return [.. names];
    }

    private static void Collect(GraphSnapshot graph, SortedSet<string> names)
    {
        foreach (var node in graph.Nodes)
        {
            if (CpuParticleSchema.Name(node.Kind) == EmitKind) names.Add(Name(node));
            if (node.ChildGraph is { } child) Collect(child, names);
        }
    }

    private static string Name(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == Parameter)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()!.Trim() : "";

    /// <summary>A stage graph whose Emit Events hold the number of their name.</summary>
    public static GraphSnapshot Number(GraphSnapshot stage, IReadOnlyList<string> names) =>
        !stage.Nodes.Any(node => CpuParticleSchema.Name(node.Kind) == EmitKind) ? stage : stage with
        {
            Nodes = stage.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) != EmitKind ? node : node with
            {
                Parameters = [.. node.Parameters?.Where(parameter => parameter.Id is not (Parameter or NumberParameter)) ?? [],
                    new NodeParameterSnapshot(NumberParameter, "int", JsonSerializer.SerializeToElement(GpuEventNames.NumberOf(names, Name(node))))]
            }).ToArray()
        };
}
