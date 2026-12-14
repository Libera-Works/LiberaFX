using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #178 how long an effect plays, for the Auto preview range. The editor compiles the same package the preview sends
/// (preview Signal keys included) and plays it on the native runtime, one frame at a time from zero, until the Core
/// host reports that the root finished (<c>libera_spawnable_host_root_finished</c>). Engines play the same Core, so the
/// effect ends at the same time there. An effect that cannot end on its own is reported as NeverEnds:
/// <list type="bullet">
/// <item>AutoDestroyWhenIdle is off: the effect lives until the game destroys it;</item>
/// <item>it holds GPU particles: they live on the GPU, which the editor does not run, so Core cannot see them end;</item>
/// <item>it does not finish within <see cref="MaximumSeconds"/> (a looping or continuous emitter, a root Draw).</item>
/// </list>
/// </summary>
public static class EffectLengthMeasurement
{
    public const double MaximumSeconds = 60;

    public static EffectLength Measure(GraphSnapshot root, string nativeLibrary, double framesPerSecond = 60,
        double maximumSeconds = MaximumSeconds, CancellationToken cancellation = default)
    {
        if (!double.IsFinite(framesPerSecond) || framesPerSecond is < 1 or > 240)
            throw new ArgumentException("framesPerSecond must be 1..240.");
        if (!double.IsFinite(maximumSeconds) || maximumSeconds <= 0 || maximumSeconds > 600)
            throw new ArgumentException("maximumSeconds must be more than 0 and at most 600.");
        if (!root.AutoDestroyWhenIdle)
            return new(EffectLengthKind.NeverEnds, Reason: "AutoDestroyWhenIdle is off");
        if (HasGpuParticles(root))
            return new(EffectLengthKind.NeverEnds, Reason: "GPU particles");
        var package = SpawnableGroupPackage.Compile(root, includePreviewSignalKeys: true);
        cancellation.ThrowIfCancellationRequested();
        using var host = new EditorNativeHostSession(package, nativeLibrary);
        if (!host.RootVisible) return new(EffectLengthKind.Ends, 0);
        var delta = 1 / framesPerSecond;
        var frames = (int)Math.Ceiling(maximumSeconds * framesPerSecond);
        for (var frame = 1; frame <= frames; ++frame)
        {
            if ((frame & 31) == 0) cancellation.ThrowIfCancellationRequested();
            var time = frame * delta;
            host.Advance(time, delta);
            if (!host.RootVisible) return new(EffectLengthKind.Ends, time);
        }
        return new(EffectLengthKind.NeverEnds,
            Reason: $"no end within {maximumSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)} s");
    }

    // Spawnable Groups included: a GPU child's particles outlive what Core can see as well.
    private static bool HasGpuParticles(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.KindDomain == "GpuParticle" || node.ChildGraph is { } child && HasGpuParticles(child));
}
