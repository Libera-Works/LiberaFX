using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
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
/// worked out from the program instead: the GPU part ends at (last spawn) + (the longest lifetime its particles can
/// have, <see cref="GpuLifetimeBound"/>, the same bound an automatic end and Finish wait for, #290). The last spawn is 0 s for a burst of a container
/// at the effect root, and at most the CPU end otherwise (a burst in a Spawnable Group, or emission hosted by an
/// Emission card, both happen while Core is busy). A GPU part has no end when it spawns at a rate forever, its rate is
/// wired, it is a fluid, or no longest lifetime is known. An effect
/// with GPU particles and nothing on the CPU (no CPU programs, no Spawnable Groups) is never ended by Core, so its CPU
/// part counts as 0 s.</para>
/// An effect that never ends on its own (a continuous emitter, a root Draw with no lifetime, waiting on a game Signal:
/// no end within <see cref="MaximumSeconds"/>) is NeverEnds. So is one that holds nothing with a length (an empty graph,
/// only Signals and values): Core ends it after its first step (#369), and a range of one frame would hold the timeline there.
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
        var gpu = GpuPart(Gpu.GpuKernelGroups.Expand(LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(root)));
        if (gpu.Reason is { } gpuReason) return new(EffectLengthKind.NeverEnds, Reason: gpuReason, SlowStages: SlowBesideGpu(root, nativeLibrary, framesPerSecond, cancellation));
        var package = SpawnableGroupPackage.Compile(root with { AutoDestroyWhenIdle = true }, includePreviewSignalKeys: true);
        cancellation.ThrowIfCancellationRequested();
        if (package.RootGpuLifetime is { Known: false })
            return new(EffectLengthKind.NeverEnds, Reason: $"GPU particles {string.Join(", ", (GpuRootLifetime.Of(LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(root))?.Unbounded ?? []).Select(item => item.Name))}: no longest lifetime is known");
        IReadOnlyList<EffectValueNote> values = [];
        var slow = new Dictionary<(Guid, bool), SlowStage>();
        var cpu = CpuEnd(package, nativeLibrary, framesPerSecond, maximumSeconds, gpu.Lifetime is not null, ref values, slow, cancellation);
        return Length(package, gpu, cpu, framesPerSecond, maximumSeconds) with { Values = values, SlowStages = slow.Count == 0 ? null : [.. slow.Values] };
    }

    // #151: GPU particles that never end need no run for the length. Particles on the CPU beside them play for a second, to see how they are calculated.
    private static IReadOnlyList<SlowStage> SlowBesideGpu(GraphSnapshot root, string nativeLibrary, double framesPerSecond, CancellationToken cancellation)
    {
        if (!HasCpuParticles(root)) return [];
        var slow = new Dictionary<(Guid, bool), SlowStage>();
        try
        {
            var package = SpawnableGroupPackage.Compile(root, includePreviewSignalKeys: true);
            cancellation.ThrowIfCancellationRequested();
            IReadOnlyList<EffectValueNote> values = [];
            CpuEnd(package, nativeLibrary, framesPerSecond, 1, false, ref values, slow, cancellation);
        }
        // The length does not need this run, and the preview itself says what is wrong with the effect.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or NotSupportedException or ArgumentException) { }
        return [.. slow.Values];
    }

    private static bool HasCpuParticles(GraphSnapshot graph) => graph.Nodes.Any(node => CpuParticleSchema.IsContainer(node.Kind) || node.ChildGraph is { } child && HasCpuParticles(child));

    private static EffectLength Length(SpawnableGroupPackage package, GpuLength gpu, double? cpu, double framesPerSecond, double maximumSeconds)
    {
        if (cpu is null)
            return new(EffectLengthKind.NeverEnds,
                Reason: $"no end within {maximumSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)} s");
        if (gpu.Lifetime is not { } own)
            return package.CpuPrograms.Length == 0 && package.Templates.Count == 0 && cpu.Value * framesPerSecond < 1.5
                ? new(EffectLengthKind.NeverEnds, Reason: "nothing in the effect has a length")
                : new(EffectLengthKind.Ends, cpu.Value);
        // Children of GPU events are born as late as their parents die.
        var lifetime = Math.Max(own, package.RootGpuLifetime?.Seconds ?? 0);
        var spawnEnd = gpu.SpawnsAfterStart ? cpu.Value : 0;
        // Whole frames, as the preview shows them: the first frame at or after the last GPU particle's death (the bound
        // is a little long, for rounding).
        var gpuEnd = Math.Ceiling((spawnEnd + lifetime) * framesPerSecond - 0.05) / framesPerSecond;
        if (gpuEnd > maximumSeconds)
            return new(EffectLengthKind.NeverEnds,
                Reason: $"GPU particles live longer than {maximumSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)} s");
        return new(EffectLengthKind.Ends, Math.Max(cpu.Value, gpuEnd));
    }

    private static double? CpuEnd(SpawnableGroupPackage package, string nativeLibrary, double framesPerSecond, double maximumSeconds,
        bool hasGpuParticles, ref IReadOnlyList<EffectValueNote> values, Dictionary<(Guid, bool), SlowStage> slow, CancellationToken cancellation)
    {
        // Without RootGpuLifetime: the CPU's own end. The GPU part is added by Measure.
        // #393: with GPU particles only, a Delay of the root still says when the last of them is born.
        var delayed = hasGpuParticles && package.HasDeferredSignals && package.CpuPrograms.Length == 0 && package.Templates.Count == 0;
        package = package with { RootGpuLifetime = delayed ? new(0, true, 0, true) : null };
        // Core never auto-ends a root without CPU programs or Spawnable Groups: it has nothing on the CPU to wait for.
        // With GPU particles only, the CPU part has no length and the GPU part decides.
        if (hasGpuParticles && package.CpuPrograms.Length == 0 && package.Templates.Count == 0 && !package.DynamicEmissionKeepAlive && !delayed)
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
            // Often at the start, where short particles live, then now and then.
            if (frame <= 8 || frame <= 256 && frame % 16 == 0 || frame % 256 == 0) StageNotes.Collect(host, slow);
            if (host.RootVisible) continue;
            values = host.Report().Values;
            return time;
        }
        values = host.Report().Values;
        return null;
    }

    /// <summary>The GPU particles' part: no GPU (Lifetime null, Reason null), the longest lifetime, or why it has no end.</summary>
    private readonly record struct GpuLength(double? Lifetime, bool SpawnsAfterStart, string? Reason);

    private static GpuLength GpuPart(GraphSnapshot root)
    {
        double? longest = null;
        var late = false;
        var continuing = Scopes(root).SelectMany(EmissionEnds.Of).DistinctBy(item => item.ParticleId).ToDictionary(item => item.ParticleId, item => item.Reason);
        foreach (var (node, scope, nested) in GpuContainers(root, nested: false))
        {
            var name = string.IsNullOrWhiteSpace(node.Name) ? node.Kind.Value : node.Name;
            if (GpuParticleEditorService.IsFluid(node.Kind)) return new(null, false, $"GPU fluid {name} has no lifetime");
            if (ParticleStaySetting.Stays(node)) return new(null, false, $"GPU particles {name} stay until the effect ends");
            var program = GpuParticleEditorService.ReadProgram(node);
            var hosted = ParticleEmission.Stage(node.ChildGraph) is not null ||
                node.Parameters?.Any(p => p.Id == "liberafxEmissionTotal") == true;
            if (hosted)
            {
                // Hosted by an Emission card: Core runs the emission; a rate (or a wired one) never stops. One that only
                // counts events ends with them (#290), and so does one whose bursts come from On Start (#393).
                if (continuing.TryGetValue(node.Id, out var reason))
                    return new(null, false, ParticleEmission.TryStaticDefaults(node.ChildGraph, out _, out _)
                        ? $"GPU particles {name} spawn at a rate forever" : reason.Id == node.Id
                        ? $"GPU particles {name}: the emission is wired" : $"GPU particles {name}: {reason.Name} may start them again");
            }
            else
            {
                if (scope.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "spawnRate"))
                    return new(null, false, $"GPU particles {name}: the spawn rate is wired");
                var defaults = GpuParticleEditorService.WithEmissionDefaults(new GpuEditorState { Program = program }, node.ChildGraph).Program;
                if (defaults.SpawnRate is > 0) return new(null, false, $"GPU particles {name} spawn at a rate forever");
            }
            if (GpuLifetimeBound.Of(program) is var lifetime && !(lifetime <= GpuRootLifetime.Longest))
                return new(null, false, $"GPU particles {name}: no longest lifetime is known");
            longest = Math.Max(longest ?? 0, lifetime);
            late |= hosted || nested;
        }
        return new(longest, late, null);
    }

    // The effect and every Spawnable Group in it.
    private static IEnumerable<GraphSnapshot> Scopes(GraphSnapshot graph, bool inside = false)
    {
        if (!inside) yield return graph;
        foreach (var node in graph.Nodes)
            if (node.ChildGraph is { } child && (node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup))
                foreach (var scope in Scopes(child, node.Kind == GraphNodeKind.GraphGroup)) yield return scope;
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
}
