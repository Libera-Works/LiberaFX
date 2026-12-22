using System.Globalization;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

// #208 Radius from Size: the sparks of CpuCollideSparks with a size that changes every step, on the native runtime, against
// the GPU kernel that says the same (lowered by the converter, run by a small float evaluator).
internal static partial class CollideShapeTests
{
    private delegate (List<Dictionary<ulong, (Vector3 Position, Vector3 Velocity)>> Frames, Dictionary<(int Frame, ulong Id), Vector2> Sizes) PlaySparks(GraphSnapshot graph);

    private static void VerifyRadiusFromSize(PlaySparks play)
    {
        // Growing: wider than high, so the height counts. Then with a factor. Shrinking: down to a size of 0, a point.
        Compare("growing", new(0.004f, 0.002f), 1);
        Compare("growing, factor 1.5", new(0.002f, 0.004f), 1.5f);
        Compare("shrinking to a point", new(-0.0005f, -0.0005f), 1);

        void Compare(string name, Vector2 growth, float factor)
        {
            var (frames, sizes) = play(Sparks(growth, factor, SizeRule.Always));
            var kernel = Kernel(growth, factor);
            const int start = 2;
            var (compared, resting, farthest, lifted, sunk) = (0, 0, 0f, 0f, 0f);
            foreach (var (id, born) in frames[start])
            {
                if (!frames[start - 1].ContainsKey(id)) continue;
                var state = new Dictionary<string, float[]>
                {
                    ["Position"] = [born.Position.X, born.Position.Y, born.Position.Z], ["Velocity"] = [born.Velocity.X, born.Velocity.Y, born.Velocity.Z],
                    ["Size"] = [sizes[(start, id)].X, sizes[(start, id)].Y]
                };
                var rested = 0;
                for (var frame = start + 1; frame < frames.Count && frames[frame].TryGetValue(id, out var cpu); ++frame)
                {
                    state = Step(kernel, state);
                    var size = sizes[(frame, id)];
                    Require(MathF.Abs(size.X - state["Size"][0]) < 1e-4f && MathF.Abs(size.Y - state["Size"][1]) < 1e-4f, $"{name}: the sizes are the same.");
                    var gpu = new Vector3(state["Position"][0], state["Position"][1], state["Position"][2]);
                    farthest = MathF.Max(farthest, Vector3.Distance(gpu, cpu.Position));
                    ++compared;
                    // The radius of the size drawn in this frame: never deeper, and no higher once it has rested for five steps.
                    var radius = MathF.Max(MathF.Min(size.X, size.Y) * factor / 2, 0);
                    sunk = MathF.Max(sunk, radius - cpu.Position.Y);
                    var above = cpu.Position.Y - radius;
                    if (rested >= 5) (lifted, resting) = (MathF.Max(lifted, above), resting + 1);
                    else rested = above < 1e-3f ? rested + 1 : 0;
                }
            }
            Require(compared > 5000, $"{name}: {compared} places were compared.");
            Require(farthest < 2e-3f, $"{name}: CPU and GPU give the same places (farthest apart {farthest * 1000:F3} mm).");
            Require(sunk < 1e-5f, $"{name}: no particle sinks into the ground ({sunk * 1000:F4} mm).");
            Require(resting > 1000 && lifted < 0.02f, $"{name}: a resting particle is not thrown off the ground ({lifted * 1000:F2} mm in {resting} places).");
            Console.WriteLine($"  Radius from Size, {name}: {compared} places, CPU and GPU at most {farthest * 1000:F3} mm apart, at rest at most {lifted * 1000:F2} mm above the ground");
        }

        // A size that depends on the hit, or that only some particles get, reads the size before the step.
        foreach (var rule in new[] { SizeRule.AfterHit, SizeRule.OnHit })
        {
            var (frames, _) = play(Sparks(new(0.002f, 0.002f), 1, rule));
            Require(frames[^1].Count > 0 && frames.SelectMany(frame => frame.Values).Min(item => item.Position.Y) >= -1e-5f, $"{rule}: the particles stay above the ground.");
        }

        // Off, the new settings change no byte.
        var plain = ParticleSamples.Create("CpuCollideSparks");
        var off = Edit(plain, (update, node) => IsCollide(node) ? With(With(node, "radiusFromSize", "bool", false), "sizeFactor", "float", 3) : node, update => update);
        Require(Bytes(plain).SequenceEqual(Bytes(off)), "Without Radius from Size the package is the same, byte for byte.");
        var scene = ParticleSamples.Create("CpuCollideSceneDepth");
        var sized = Edit(scene, (_, node) => IsCollide(node) ? With(node, "radiusFromSize", "bool", true) : node, update => update);
        Require(!Bytes(scene).SequenceEqual(Bytes(sized)), "Collide Scene Depth takes its radius from the size too.");
        static byte[] Bytes(GraphSnapshot graph) => LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(graph));
    }

    /// <summary>
    /// What the page says about a mesh (radius-from-the-size): a Model card draws it at its own size, whatever the particle's
    /// Size; with the Size wired to the Render Graph's Scale the drawn width is the mesh's width x Size, so that width is the
    /// Size Factor. A box 2.5 m wide, by the matrix the engines draw it with (axes x Scale).
    /// </summary>
    private static void VerifyMeshWidth(nint library)
    {
        const double meshWidth = 2.5, size = 0.4;
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var definition = GraphNodeDefinition.All.Single(item => item is { Namespace: "LiberaFx", TypeName: "CpuParticleModelDraw" });
        var plain = RenderGraphSchema.CreateDefault(definition.Kind);
        var (parts, scale) = (New("BreakVector2"), New("ScalarToVector3"));
        var particle = plain.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = plain.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var sized = plain with
        {
            Nodes = [.. plain.Nodes, parts, scale],
            Connections = [.. plain.Connections, new(particle.Id, parts.Id, "a", "size"), new(parts.Id, scale.Id, "a", "x"), Wire(scale, output, "scale")]
        };
        Require(Math.Abs(DrawnWidth(plain) - meshWidth) < 1e-9, "A Model card draws the mesh at its own size, not at the particle's Size.");
        Require(Math.Abs(DrawnWidth(sized) - meshWidth * size) < 1e-6, "With the Size on Scale the drawn width is the mesh's width x Size.");
        Require(Math.Abs(DrawnWidth(sized) / 2 - size / 2 * meshWidth) < 1e-6, "Size Factor = the mesh's width: the radius reaches the mesh's side.");

        double DrawnWidth(GraphSnapshot graph)
        {
            var compiled = RenderGraphCompilation.Compile(new(Guid.NewGuid(), definition.Kind, "Mesh", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: graph));
            Require(Export<GraphCreate>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var native) == 0, "The Render Graph loads.");
            try
            {
                var (one, values) = (new byte[160], new double[compiled.Stride]);
                BitConverter.TryWriteBytes(one.AsSpan(80), size);
                BitConverter.TryWriteBytes(one.AsSpan(88), size);
                BitConverter.TryWriteBytes(one.AsSpan(104), 1.0); // life
                Require(Export<GraphEvaluate>("libera_render_graph_evaluate")(native, one, 1, 0, 0, values) == 0, "The Render Graph runs.");
                int At(string id) => compiled.Outputs.Single(item => item.Id == id).Offset;
                var axis = values.AsSpan(At("xAxis"), 3);
                return Math.Sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]) * values[At("scale")] * meshWidth;
            }
            finally { Export<GraphDestroy>("libera_render_graph_destroy")(native); }
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] bytes, ulong size, out nint graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphDestroy(nint graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(nint graph, byte[] particles, ulong count, nint custom, ulong customStride, double[] output);

    private enum SizeRule { Always, AfterHit, OnHit }

    private static bool IsCollide(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.TypeName is "CollidePlane" or "CollideBox" or "CollideSceneDepth";

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, string type, object value) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))]
    };

    private static GraphNodeSnapshot New(string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind && item.Namespace == "LiberaFx");
        return new(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value))).ToArray());
    }

    // A wire from a node's first output.
    private static GraphConnectionSnapshot Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string port) =>
        new(source.Id, target.Id, port, GraphNodeDefinition.Find(source.Kind)!.OutputPorts?.FirstOrDefault()?.Id);

    private static GraphSnapshot Edit(GraphSnapshot graph, Func<GraphSnapshot, GraphNodeSnapshot, GraphNodeSnapshot> node, Func<GraphSnapshot, GraphSnapshot> update) => graph with
    {
        Nodes = graph.Nodes.Select(item => item.ChildGraph is not { } child ? item
            : GraphNodeDefinition.Find(item.Kind)?.TypeName == "CpuParticleUpdate"
                ? item with { ChildGraph = update(child with { Nodes = child.Nodes.Select(inner => node(child, inner)).ToArray() }) }
                : item with { ChildGraph = Edit(child, node, update) }).ToArray()
    };

    /// <summary>The sparks with Size + growth every step, and a Radius that would throw them away if it were read.</summary>
    private static GraphSnapshot Sparks(Vector2 growth, float factor, SizeRule rule) => Edit(ParticleSamples.Create("CpuCollideSparks"),
        (_, node) => IsCollide(node) ? With(With(With(node, "radius", "float", 5d), "radiusFromSize", "bool", true), "sizeFactor", "float", (double)factor) : node,
        update =>
        {
            GraphNodeSnapshot Node(string kind) => update.Nodes.Single(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == kind);
            var (input, output, ground) = (Node("CpuParticleAttributesInput"), Node("CpuParticleAttributesOutput"), Node("CollidePlane"));
            var step = New("AddVector2", ("b", "vector2", new[] { (double)growth.X, growth.Y }));
            var grown = New("MaxVector2", ("b", "vector2", new[] { 0d, 0 }));
            List<GraphNodeSnapshot> nodes = [.. update.Nodes, step, grown];
            List<GraphConnectionSnapshot> edges = [.. update.Connections, new(input.Id, step.Id, "a", "size"), Wire(step, grown, "a")];
            if (rule == SizeRule.Always) edges.Add(Wire(grown, output, "size"));
            else if (rule == SizeRule.AfterHit)
            {
                var (hit, scaled) = (New("ScalarToVector2"), New("MultiplyVector2"));
                nodes.AddRange([hit, scaled]);
                edges.AddRange([new(ground.Id, hit.Id, "a", "hit"), Wire(hit, scaled, "b"), Wire(grown, scaled, "a"),
                    Wire(scaled, output, "size")]);
            }
            else
            {
                var (test, second) = (New("Compare", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5), ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1)),
                    New("CpuParticleAttributesOutput"));
                var half = New("Float", ("value", "float", 0.5));
                nodes.AddRange([test, half, second]);
                edges.AddRange([Wire(half, test, "b"), new(ground.Id, test.Id, "a", "hit"), new(test.Id, second.Id, "signal", "event"), Wire(grown, second, "size")]);
            }
            return update with { Nodes = nodes, Connections = edges };
        });

    // The Update of the sparks as a GPU kernel: gravity, the crate, the ground, with the bounce and friction of the sample.
    private static KernelGraph Kernel(Vector2 growth, float factor)
    {
        var ground = Nodes(ParticleSamples.Create("CpuCollideSparks")).Single(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "CollidePlane");
        string Number(string id) => ground.Parameters!.Single(parameter => parameter.Id == id).Value.GetDouble().ToString("R", CultureInfo.InvariantCulture);
        var kernel = GpuDsl.Compile(FormattableString.Invariant($$"""
            let settings = float3(5, {{Number("bounce")}}, {{Number("friction")}});
            let v = @Velocity + float3(0, -9.81, 0) * dt;
            let p = @Position + v * dt;
            let cp = collideShape("box:position:size {{factor}}", p, v, settings, float3(1.2, 0.3, 0), float3(0.3, 0.3, 0.3));
            let cv = collideShape("box:velocity:size {{factor}}", p, v, settings, float3(1.2, 0.3, 0), float3(0.3, 0.3, 0.3));
            @Velocity = collideShape("plane:velocity:size {{factor}}", cp, cv, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Position = collideShape("plane:position:size {{factor}}", cp, cv, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Size = max(@Size + float2({{growth.X}}, {{growth.Y}}), float2(0, 0));
            """), "update", KernelStage.Update);
        var spawn = GpuSamples.CreateEmitter();
        return GpuCompiler.Lower(spawn with { Kernels = [spawn.Kernels[0], kernel] }).Kernels[1];
        static IEnumerable<GraphNodeSnapshot> Nodes(GraphSnapshot graph) => graph.Nodes.Concat(graph.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => Nodes(node.ChildGraph!)));
    }

    /// <summary>One step of 1/60 s of a lowered kernel for one particle, in float as the GPU.</summary>
    private static Dictionary<string, float[]> Step(KernelGraph kernel, Dictionary<string, float[]> state)
    {
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
        float[] Value(string id)
        {
            if (values.TryGetValue(id, out var known)) return known;
            var node = nodes[id];
            var inputs = node.Inputs.Select(Value).ToArray();
            var width = node.Type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 };
            float Lane(int input, int lane) => inputs[input].Length == 1 ? inputs[input][0] : inputs[input][lane];
            float[] Map(Func<int, float> lane) => Enumerable.Range(0, width).Select(lane).ToArray();
            return values[id] = node.Op switch
            {
                GpuOp.Constant => node.Value.Select(value => (float)value).ToArray(),
                GpuOp.ReadAttribute => state[node.Attribute!],
                GpuOp.ReadUniform when node.Uniform == "deltaTime" => [1 / 60f],
                GpuOp.Add => Map(lane => Lane(0, lane) + Lane(1, lane)),
                GpuOp.Sub => Map(lane => Lane(0, lane) - Lane(1, lane)),
                GpuOp.Mul => Map(lane => Lane(0, lane) * Lane(1, lane)),
                GpuOp.Div => Map(lane => Lane(0, lane) / Lane(1, lane)),
                GpuOp.Max => Map(lane => MathF.Max(Lane(0, lane), Lane(1, lane))),
                GpuOp.Min => Map(lane => MathF.Min(Lane(0, lane), Lane(1, lane))),
                GpuOp.Abs => Map(lane => MathF.Abs(Lane(0, lane))),
                GpuOp.Saturate => Map(lane => Math.Clamp(Lane(0, lane), 0, 1)),
                GpuOp.LessThan => [Lane(0, 0) < Lane(1, 0) ? 1 : 0],
                GpuOp.Select => Map(lane => inputs[0][0] != 0 ? Lane(1, lane) : Lane(2, lane)),
                GpuOp.Dot => [inputs[0].Zip(inputs[1], (a, b) => a * b).Sum()],
                GpuOp.Length => [MathF.Sqrt(inputs[0].Sum(value => value * value))],
                GpuOp.Compose => inputs.SelectMany(input => input).ToArray(),
                GpuOp.Component => [inputs[0][node.ComponentIndex!.Value]],
                _ => throw new InvalidOperationException($"The evaluator does not run {node.Op}.")
            };
        }
        return state.ToDictionary(pair => pair.Key, pair => kernel.Writes.FirstOrDefault(write => write.Attribute == pair.Key) is { } write ? Value(write.Value) : pair.Value);
    }
}
