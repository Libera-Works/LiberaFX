namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #290 Finish State on the GPU (docs/design/game-api.md §6): three Float uniforms, the same for every particle. Engines
/// pass two floats per effect, (time since Finish + 1 while finishing, else 0) and progress, so a buffer nobody filled
/// reads "not finishing". Spawn and Update read them from the GPU Particle's FieldMappings rows 16 and 17 (w lanes),
/// Render Graphs from the render constants.
/// </summary>
public static class GpuFinishUniforms
{
    public const string Finishing = "isFinishing", Time = "timeSinceFinish", Progress = "finishProgress";
    /// <summary>The Finish State node's output ports and the uniform each reads.</summary>
    public static IReadOnlyList<(string Port, string Uniform)> Ports { get; } =
        [("finishing", Finishing), ("time", Time), ("progress", Progress)];
    public static bool Is(string? uniform) => uniform is Finishing or Time or Progress;
}
