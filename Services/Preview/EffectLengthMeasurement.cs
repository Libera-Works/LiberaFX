using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #178 how long an effect plays, for the Auto preview range.
/// <para>CPU side: the editor compiles the same package the preview sends (preview Signal keys included) with
/// AutoDestroyWhenIdle forced on, and plays it on the native runtime one frame at a time from zero until the Core host
/// reports that the root finished (<c>libera_spawnable_host_root_finished</c>): nothing alive, nothing pending.
/// AutoDestroyWhenIdle only decides whether the engine destroys the instance, not whether the effect visibly ends, so
/// it does not matter here. Engines play the same Core, so the effect ends at the same time there.</para>
/// <para>GPU particles live on the GPU, which the editor does not run, and Core does not see them. Their end is
/// worked out from the program instead: a GPU particle dies when its Age reaches its Lifetime, so the GPU part ends
/// at (last spawn) + (longest Lifetime the Spawn kernels can write). The last spawn is 0 s for a burst of a container
/// at the effect root, and at most the CPU end otherwise (a burst in a Spawnable Group, or emission hosted by an
/// Emission card, both happen while Core is busy). A GPU part has no end when it spawns at a rate forever, its rate is
/// wired, it is a fluid, an Update kernel writes Age or Lifetime, or the Lifetime is not bounded by constants. An effect
/// with GPU particles and nothing on the CPU (no CPU programs, no Spawnable Groups) is never ended by Core, so its CPU
/// part counts as 0 s.</para>
/// An effect that never ends on its own (a continuous emitter, a root Draw with no lifetime, waiting on a game Signal:
/// no end within <see cref="MaximumSeconds"/>) is NeverEnds.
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
        var gpu = GpuPart(root);
        if (gpu.Reason is { } gpuReason) return new(EffectLengthKind.NeverEnds, Reason: gpuReason);
        var cpu = CpuEnd(root with { AutoDestroyWhenIdle = true }, nativeLibrary, framesPerSecond, maximumSeconds,
            gpu.Lifetime is not null, cancellation);
        if (cpu is null)
            return new(EffectLengthKind.NeverEnds,
                Reason: $"no end within {maximumSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)} s");
        if (gpu.Lifetime is not { } lifetime) return new(EffectLengthKind.Ends, cpu.Value);
        var spawnEnd = gpu.SpawnsAfterStart ? cpu.Value : 0;
        // Whole frames, as the preview shows them: the first frame at or after the last GPU particle's death.
        var gpuEnd = Math.Ceiling((spawnEnd + lifetime) * framesPerSecond - 1e-9) / framesPerSecond;
        if (gpuEnd > maximumSeconds)
            return new(EffectLengthKind.NeverEnds,
                Reason: $"GPU particles live longer than {maximumSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)} s");
        return new(EffectLengthKind.Ends, Math.Max(cpu.Value, gpuEnd));
    }

    private static double? CpuEnd(GraphSnapshot root, string nativeLibrary, double framesPerSecond, double maximumSeconds,
        bool hasGpuParticles, CancellationToken cancellation)
    {
        var package = SpawnableGroupPackage.Compile(root, includePreviewSignalKeys: true);
        cancellation.ThrowIfCancellationRequested();
        // Core never auto-ends a root without CPU programs or Spawnable Groups: it has nothing on the CPU to wait for.
        // With GPU particles only, the CPU part has no length and the GPU part decides.
        if (hasGpuParticles && package.CpuPrograms.Length == 0 && package.Templates.Count == 0 && !package.DynamicEmissionKeepAlive)
            return 0;
        using var host = new EditorNativeHostSession(package, nativeLibrary);
        if (!host.RootVisible) return 0;
        var delta = 1 / framesPerSecond;
        var frames = (int)Math.Ceiling(maximumSeconds * framesPerSecond);
        for (var frame = 1; frame <= frames; ++frame)
        {
            if ((frame & 31) == 0) cancellation.ThrowIfCancellationRequested();
            var time = frame * delta;
            host.Advance(time, delta);
            if (!host.RootVisible) return time;
        }
        return null;
    }

    /// <summary>The GPU particles' part: no GPU (Lifetime null, Reason null), the longest lifetime, or why it has no end.</summary>
    private readonly record struct GpuLength(double? Lifetime, bool SpawnsAfterStart, string? Reason);

    private static GpuLength GpuPart(GraphSnapshot root)
    {
        double? longest = null;
        var late = false;
        foreach (var (node, scope, nested) in GpuContainers(root, nested: false))
        {
            var name = string.IsNullOrWhiteSpace(node.Name) ? node.Kind.Value : node.Name;
            if (GpuParticleEditorService.IsFluid(node.Kind)) return new(null, false, $"GPU fluid {name} has no lifetime");
            var program = GpuParticleEditorService.ReadProgram(node);
            var hosted = ParticleEmission.Stage(node.ChildGraph) is not null ||
                node.Parameters?.Any(p => p.Id == "liberafxEmissionTotal") == true;
            if (hosted)
            {
                // Hosted by an Emission card: Core runs the emission; a rate (or a wired one) never stops.
                if (!ParticleEmission.TryStaticDefaults(node.ChildGraph, out var hostedRate, out _))
                    return new(null, false, $"GPU particles {name}: the emission is wired");
                if (hostedRate > 0) return new(null, false, $"GPU particles {name} spawn at a rate forever");
            }
            else
            {
                if (scope.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "spawnRate"))
                    return new(null, false, $"GPU particles {name}: the spawn rate is wired");
                var defaults = GpuParticleEditorService.WithEmissionDefaults(new GpuEditorState { Program = program }, node.ChildGraph).Program;
                if (defaults.SpawnRate is > 0) return new(null, false, $"GPU particles {name} spawn at a rate forever");
            }
            if (MaxLifetime(program) is not { } lifetime)
                return new(null, false, $"GPU particles {name}: the lifetime is not bounded by constants");
            longest = Math.Max(longest ?? 0, lifetime);
            late |= hosted || nested;
        }
        return new(longest, late, null);
    }

    private static IEnumerable<(GraphNodeSnapshot Node, GraphSnapshot Scope, bool Nested)> GpuContainers(GraphSnapshot graph, bool nested)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.KindDomain == "GpuParticle") yield return (node, graph, nested);
            else if (node.ChildGraph is { } child)
                foreach (var item in GpuContainers(child, nested || node.Kind == GraphNodeKind.SpawnableGroup))
                    yield return item;
        }
    }

    /// <summary>The largest Lifetime a GPU program's Spawn kernels can write, or null when it cannot be bounded
    /// (an Update kernel rewrites Age or Lifetime, or the value depends on something other than constants).</summary>
    public static double? MaxLifetime(GpuProgram program)
    {
        if (program.Kernels.Any(kernel => kernel.Stage != KernelStage.Spawn &&
                kernel.Writes.Any(write => write.Attribute is "Age" or "Lifetime")))
            return null;
        var writes = program.Kernels.Where(kernel => kernel.Stage == KernelStage.Spawn)
            .SelectMany(kernel => kernel.Writes.Where(write => write.Attribute == "Lifetime").Select(write => (kernel, write)))
            .ToArray();
        if (writes.Length == 0) return null;
        double longest = 0;
        foreach (var (kernel, write) in writes)
        {
            var nodes = kernel.Nodes.ToDictionary(node => node.Id);
            if (Range(write.Value, nodes, 0) is not { } range || !double.IsFinite(range.High)) return null;
            longest = Math.Max(longest, range.High);
        }
        return longest;
    }

    // Interval arithmetic over the scalar ops that bound a lifetime: constants, Random in [0, 1), + - * /, min, max,
    // clamp, lerp, saturate, abs, floor, ceil, round. Anything else (uniforms, attributes, noise, fields) is unbounded.
    private static (double Low, double High)? Range(string id, IReadOnlyDictionary<string, GpuNode> nodes, int depth)
    {
        if (depth > 64 || !nodes.TryGetValue(id, out var node)) return null;
        (double Low, double High)? Input(int index) =>
            index < node.Inputs.Count ? Range(node.Inputs[index], nodes, depth + 1) : null;
        static (double, double) Span(params double[] values) => (values.Min(), values.Max());
        switch (node.Op)
        {
            case GpuOp.Constant when node.Value.Count >= 1:
                return (node.Value[0], node.Value[0]);
            case GpuOp.Random:
                return (0, 1);
            case GpuOp.Reroute:
                return Input(0);
            case GpuOp.Saturate:
                return Input(0) is { } s ? (Math.Clamp(s.Low, 0, 1), Math.Clamp(s.High, 0, 1)) : (0, 1);
            case GpuOp.Abs when Input(0) is { } a:
                return a.Low >= 0 ? a : a.High <= 0 ? (-a.High, -a.Low) : (0, Math.Max(-a.Low, a.High));
            case GpuOp.Floor when Input(0) is { } f:
                return (Math.Floor(f.Low), Math.Floor(f.High));
            case GpuOp.Ceil when Input(0) is { } c:
                return (Math.Ceiling(c.Low), Math.Ceiling(c.High));
            case GpuOp.Round when Input(0) is { } r:
                return (Math.Floor(r.Low), Math.Ceiling(r.High));
            case GpuOp.Add when Input(0) is { } a && Input(1) is { } b:
                return (a.Low + b.Low, a.High + b.High);
            case GpuOp.Sub when Input(0) is { } a && Input(1) is { } b:
                return (a.Low - b.High, a.High - b.Low);
            case GpuOp.Mul when Input(0) is { } a && Input(1) is { } b:
                return Span(a.Low * b.Low, a.Low * b.High, a.High * b.Low, a.High * b.High);
            case GpuOp.Div when Input(0) is { } a && Input(1) is { } b && (b.Low > 0 || b.High < 0):
                return Span(a.Low / b.Low, a.Low / b.High, a.High / b.Low, a.High / b.High);
            case GpuOp.Min when Input(0) is { } a && Input(1) is { } b:
                return (Math.Min(a.Low, b.Low), Math.Min(a.High, b.High));
            case GpuOp.Max when Input(0) is { } a && Input(1) is { } b:
                return (Math.Max(a.Low, b.Low), Math.Max(a.High, b.High));
            // clamp(value, minimum, maximum) = min(max(value, minimum), maximum)
            case GpuOp.Clamp when Input(0) is { } x && Input(1) is { } lo && Input(2) is { } hi:
                return (Math.Min(Math.Max(x.Low, lo.Low), hi.Low), Math.Min(Math.Max(x.High, lo.High), hi.High));
            // lerp(a, b, amount) stays between a and b while amount is within 0..1
            case GpuOp.Lerp when Input(0) is { } a && Input(1) is { } b && Input(2) is { } t && t.Low >= 0 && t.High <= 1:
                return (Math.Min(a.Low, b.Low), Math.Max(a.High, b.High));
            default:
                return null;
        }
    }
}
