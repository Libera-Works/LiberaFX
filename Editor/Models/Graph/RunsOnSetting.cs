using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#562 (docs/design/cpu-gpu-parity.md §4): where a Particle card runs. A switch changes this number and nothing else.</summary>
public static class RunsOnSetting
{
    public const string ParameterId = "runsOn";
    public const string ParameterType = "enum:5620416a-c9f0-4b3f-9a52-000000000562";
    public const int Cpu = 0, Gpu = 1;

    /// <summary>Whether a card of the graph runs on the GPU, at any depth.</summary>
    public static bool Uses(GraphSnapshot graph) => graph.Nodes.Any(node => OnGpu(node) || node.ChildGraph is { } child && Uses(child));

    public static bool OnGpu(GraphNodeSnapshot particle) => CpuParticleSchema.IsContainer(particle.Kind) && OnGpu(particle.Parameters, particle.Name);

    /// <summary>The same for what looks at an open graph on every edit: a value that is no place is told by the graph's own checks.</summary>
    public static bool IsOnGpu(GraphNodeSnapshot particle) => CpuParticleSchema.IsContainer(particle.Kind) &&
        particle.Parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.Number } value && value.TryGetInt32(out var place) && place == Gpu;

    public static bool OnGpu(IReadOnlyList<NodeParameterSnapshot>? parameters, string name)
    {
        if (parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value is not { ValueKind: JsonValueKind.Number } value) return false;
        return value.TryGetInt32(out var place) && place is Cpu or Gpu ? place == Gpu
            : throw new InvalidDataException($"'{name}': Runs on is 0 (CPU) or 1 (GPU).");
    }
}
