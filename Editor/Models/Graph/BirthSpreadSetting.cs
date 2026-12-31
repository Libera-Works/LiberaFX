using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#437 (docs/design/spread-births.md): whether the births of a step are spread over it, along the way of a moving emitter, a
/// setting of the CPU and the GPU Particle. A system saved without it spreads them.</summary>
public static class BirthSpreadSetting
{
    public const string ParameterId = "spreadBirths";

    public static bool Of(GraphNodeSnapshot system) =>
        system.Parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value.ValueKind != JsonValueKind.False;
}
