using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// #151 2b: a CPU sprite's F-Curve on the GPU sprite path reads what the CPU VM reads. With the F-Curve table on (the
/// default, #270) that is one CurveLut instruction on the same table: the same bits as GpuCurveTable.Lookup. With it
/// off, the keys as the CPU VM evaluates them (evaluateCurve), in float: the lowered kernel is evaluated here in float
/// and compared with the CPU formula in double.
/// </summary>
internal static class CpuSpriteGpuCurveTests
{
    // The CPU-on-GPU parity tolerance (docs/design/cpu-particle-speed.md, "Fix 2b"): relative 1e-5, absolute below 1.
    public const double Tolerance = 1e-5;

    public static void Run()
    {
        var cubic = new[]
        {
            Key(0, 0, 0, 2, CurveInterpolation.Cubic), Key(0.4, 1, 0.5, -1, CurveInterpolation.Cubic),
            Key(0.75, 0.6, -3, 4, CurveInterpolation.Linear), Key(0.9, 0.8, 0, 0, CurveInterpolation.Constant),
            Key(1, 0.2, 0, 0, CurveInterpolation.Cubic)
        };
        var single = new[] { Key(0.5, 3, 0, 0, CurveInterpolation.Linear) };
        foreach (var keys in new[] { cubic, single })
        {
            var renderer = CurveSprite(keys);
            var (program, reason) = GpuRenderGraph.CompileCpuRenderer(renderer);
            Require(program is not null, $"A CPU sprite with a table F-Curve runs on the GPU sprite path ({reason}).");
            var kernel = GpuRenderGraph.CpuSpriteKernel(renderer);
            var table = FCurveLut.Bake(new FCurveSnapshot(keys));
            Require(kernel.Nodes.Count(node => node.Op == GpuOp.FCurve) == 1, "A table F-Curve lowers to one CurveLut.");
            foreach (var x in Enumerable.Range(0, 1201).Select(index => (float)(-0.1 + index * 1.2 / 1200)).Append(float.NaN))
                Require(BitConverter.SingleToInt32Bits(Color(kernel, x)) == BitConverter.SingleToInt32Bits(table.Lookup(x)),
                    $"Table F-Curve at {x}: the GPU kernel reads the CPU VM's table.");
        }
        var worst = 0.0;
        using var keysOnly = CurveLutSettings.Use(new CurveLutSettings(Enabled: false));
        foreach (var keys in new[] { cubic, single })
        {
            var renderer = CurveSprite(keys);
            var (program, reason) = GpuRenderGraph.CompileCpuRenderer(renderer);
            Require(program is not null && program.Inputs.Single().Source == "normalizedAge",
                $"A CPU sprite with an F-Curve runs on the GPU sprite path ({reason}).");
            var kernel = GpuRenderGraph.CpuSpriteKernel(renderer);
            var samples = Enumerable.Range(0, 1201).Select(index => -0.1 + index * 1.2 / 1200)
                .Concat(keys.Select(key => key.TimeSeconds)).ToArray();
            foreach (var x in samples)
            {
                var input = (float)x;
                var gpu = Color(kernel, input);
                var cpu = (float)CpuCurve(FCurve.ExpandWeightedCurves(keys), input);
                var error = Math.Abs(gpu - cpu) / Math.Max(1.0, Math.Abs(cpu));
                worst = Math.Max(worst, error);
                Require(error <= Tolerance, $"F-Curve at {x}: GPU {gpu}, CPU {cpu}.");
            }
        }
        // #394: what a CPU particle is uploaded without keeps the draw on the CPU path, and the reason names the node.
        var refused = new List<string>();
        foreach (var attribute in GpuParticleLayout.Attributes.Select(item => item.Id).Append(CpuSpriteAttribute.Seed))
            try { GpuRenderGraph.RequireUploaded(attribute, "My node"); }
            catch (CpuSpriteFallbackException exception) when (exception.Message.Contains("'My node'") && exception.Message.Contains(attribute)) { refused.Add(attribute); }
        Require(refused.SequenceEqual(["Alive", "Seed", "Custom0", "Custom1", "Custom2"]), $"A CPU sprite's graph cannot read {string.Join(", ", refused)}.");
        Console.WriteLine($"CPU sprite F-Curve on the GPU path: worst relative error {worst:E2} (tolerance {Tolerance:E0}).");
        PositionSources();
        SampleCoverage();
    }

    // How many of the shipped samples' CPU sprites run on the GPU sprite path, and why the rest do not (reported in
    // docs/design/cpu-particle-speed.md, "Fix 2b").
    private static void SampleCoverage()
    {
        var lowered = 0;
        var cpuBounds = 0;
        var reasons = new Dictionary<string, List<string>>(StringComparer.Ordinal);
        IEnumerable<GraphNodeSnapshot> Sprites(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
            (Definition("CpuParticleSpriteDraw").Kind == node.Kind ? [node] : Array.Empty<GraphNodeSnapshot>())
                .Concat(node.ChildGraph is { } child ? Sprites(child) : []));
        foreach (var name in LiberaFx.Services.Samples.ParticleSamples.Names)
        {
            foreach (var sprite in Sprites(LiberaFx.Services.Samples.ParticleSamples.Create(name)))
            {
                var (program, reason) = GpuRenderGraph.CompileCpuRenderer(sprite);
                if (program is not null)
                {
                    ++lowered;
                    if (program.PositionSource is not null) ++cpuBounds;
                    continue;
                }
                if (!reasons.TryGetValue(reason ?? "", out var list)) reasons[reason ?? ""] = list = [];
                list.Add(name);
            }
        }
        var total = lowered + reasons.Values.Sum(list => list.Count);
        Console.WriteLine($"Samples: {lowered} of {total} CPU sprites run on the GPU sprite path; {cpuBounds} of them have Auto bounds from the CPU positions.");
        foreach (var (reason, samples) in reasons)
            Console.WriteLine($"  CPU path ({samples.Count}): {reason} [{string.Join(", ", samples)}]");
    }

    // Auto bounds from the CPU positions (cpu-particle-speed.md, "Bounds"): the default sprite's Position (through the
    // Draw Matrix) and Local Position are the particle position; an offset is not (scene-wide box, with the reason).
    private static void PositionSources()
    {
        var drawn = GpuRenderGraph.CompileCpuRenderer(PositionSprite("position", offset: false)).Program;
        Require(drawn is { PositionSource: "drawnParticle", BoundsFallback: null, SizeSource: "particle" },
            $"The default sprite's Position is the particle drawn by the Draw Matrix ({drawn?.PositionSource}).");
        var local = GpuRenderGraph.CompileCpuRenderer(PositionSprite("localPosition", offset: false)).Program;
        Require(local is { PositionSource: "particle", BoundsFallback: null },
            $"Local Position is the particle position ({local?.PositionSource}).");
        var offset = GpuRenderGraph.CompileCpuRenderer(PositionSprite("position", offset: true)).Program;
        Require(offset is { PositionSource: null, BoundsFallback: not null },
            $"An offset Position has no CPU bounds and says why ({offset?.PositionSource}).");
    }

    private static GraphNodeSnapshot PositionSprite(string port, bool offset)
    {
        var renderer = Definition("CpuParticleSpriteDraw");
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var add = Node("AddVector3");
        var kept = graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "position");
        GraphConnectionSnapshot[] wired = offset
            ? [new(particle.Id, add.Id, "a", port), new(particle.Id, add.Id, "b", "velocity"), new(add.Id, output.Id, "position", null)]
            : [new(particle.Id, output.Id, "position", port)];
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Sprite", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with { Nodes = offset ? [.. graph.Nodes, add] : graph.Nodes, Connections = [.. kept, .. wired] });
    }

    private static FCurveKey Key(double time, double value, double inSlope, double outSlope, CurveInterpolation interpolation) =>
        new(Guid.NewGuid(), time, value, inSlope, outSlope, interpolation);

    // LbVfxRuntimeValueInternal.h evaluateCurve, in double.
    private static double CpuCurve(IReadOnlyList<FCurveKey> keys, double time)
    {
        if (time <= keys[0].TimeSeconds) return keys[0].Value;
        if (time >= keys[^1].TimeSeconds) return keys[^1].Value;
        var low = 0;
        var high = keys.Count - 1;
        while (high - low > 1)
        {
            var middle = low + (high - low) / 2;
            if (time <= keys[middle].TimeSeconds) high = middle;
            else low = middle;
        }
        var left = keys[low];
        var right = keys[high];
        var span = right.TimeSeconds - left.TimeSeconds;
        var t = (time - left.TimeSeconds) / span;
        return left.Interpolation switch
        {
            CurveInterpolation.Constant => left.Value,
            CurveInterpolation.Linear => left.Value + (right.Value - left.Value) * t,
            _ => (2 * t * t * t - 3 * t * t + 1) * left.Value + (t * t * t - 2 * t * t + t) * span * left.OutSlope +
                 (-2 * t * t * t + 3 * t * t) * right.Value + (t * t * t - t * t) * span * right.InSlope
        };
    }

    // color = F-Curve(Normalized Age), broadcast to the four channels.
    private static GraphNodeSnapshot CurveSprite(IReadOnlyList<FCurveKey> keys)
    {
        var renderer = Definition("CpuParticleSpriteDraw");
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var curve = Node("FloatFCurve") with { Curve = new FCurveSnapshot(keys) };
        var vector = Node("ScalarToVector4");
        var color = Node("Vector4ToColor");
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Sprite", 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph with
            {
                Nodes = [.. graph.Nodes, curve, vector, color],
                Connections =
                [
                    .. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"),
                    new(particle.Id, curve.Id, "time", "normalizedAge"), new(curve.Id, vector.Id, "a", null),
                    new(vector.Id, color.Id, "a", null), new(color.Id, output.Id, "color", null)
                ]
            });
    }

    // The colour output's red channel, evaluating the kernel's nodes in float with CpuNormalizedAge = x.
    private static float Color(KernelGraph kernel, float x)
    {
        var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        float[] Value(string id)
        {
            if (values.TryGetValue(id, out var known)) return known;
            var node = nodes[id];
            var inputs = node.Inputs.Select(Value).ToArray();
            float[] Lanes(Func<float, float, float> op) =>
                Enumerable.Range(0, Math.Max(inputs[0].Length, inputs[1].Length))
                    .Select(lane => op(inputs[0][Math.Min(lane, inputs[0].Length - 1)], inputs[1][Math.Min(lane, inputs[1].Length - 1)])).ToArray();
            var result = node.Op switch
            {
                GpuOp.Constant => node.Value.Select(value => (float)value).ToArray(),
                GpuOp.ReadAttribute when node.Attribute == CpuSpriteAttribute.NormalizedAge => [x],
                GpuOp.Add => Lanes((a, b) => a + b),
                GpuOp.Sub => Lanes((a, b) => a - b),
                GpuOp.Mul => Lanes((a, b) => a * b),
                GpuOp.Div => Lanes((a, b) => a / b),
                GpuOp.LessThan => [inputs[0][0] < inputs[1][0] ? 1f : 0f],
                GpuOp.GreaterThan => [inputs[0][0] > inputs[1][0] ? 1f : 0f],
                GpuOp.Select => inputs[0][0] != 0 ? inputs[1] : inputs[2],
                GpuOp.Compose => inputs.SelectMany(input => input).ToArray(),
                GpuOp.Component => [inputs[0][node.ComponentIndex ?? 0]],
                GpuOp.FCurve => [node.CurveTable!.Lookup(inputs[0][0])],
                _ => null
            };
            values[id] = result ?? [float.NaN];
            return values[id];
        }
        var write = kernel.Writes.Single(item => item.Attribute == GpuRenderKernel.OutputPrefix + 11);
        return Value(write.Value)[0];
    }

    private static GraphNodeDefinition Definition(string typeName) =>
        GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);

    private static GraphNodeSnapshot Node(string typeName)
    {
        var definition = Definition(typeName);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
