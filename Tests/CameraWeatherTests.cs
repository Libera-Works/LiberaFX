using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #128 Rain and snow (docs/design/camera-views.md "Rain and snow"): Camera Wrap (Render Graph, CPU evaluator and GPU
// compile), Camera bounds, Camera Anchor and Owner Discontinuity reactions run in the native host with
// the reserved camera properties, and the three weather samples compile.
internal static partial class CameraWeatherTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphView(IntPtr graph, double[] cameraToWorld, double[] projection);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostProperty(ulong host, byte[] name, double[] values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCount(ulong host, byte[] container, ulong instance, byte[] system, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAt(ulong host, byte[] container, ulong instance, byte[] system, uint index, out Snapshot particle);
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Snapshot
    {
        public ulong Id;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public float[] Position;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)] public float[] Color;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)] public float[] Size;
        public float Reserved;
    }

    public static void Run()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            VerifyWrap(Export<GraphCreate>("libera_render_graph_create"), Export<GraphDestroy>("libera_render_graph_destroy"),
                Export<GraphView>("libera_render_graph_set_view"), Export<GraphEvaluate>("libera_render_graph_evaluate"));
            VerifyBounds();
            VerifyAnchor();
            var host = new Host(Export<HostCreate>("libera_spawnable_host_create"), Export<HostAdvance>("libera_spawnable_host_advance"),
                Export<HostRelease>("libera_spawnable_host_release"), Export<HostProperty>("libera_spawnable_host_set_game_property"),
                Export<HostCount>("libera_spawnable_host_scoped_cpu_particle_count"), Export<HostAt>("libera_spawnable_host_scoped_cpu_particle_at"));
            VerifyJumps(host);
            VerifyGpuJumps(host, Export<RootValue>("libera_spawnable_host_root_value"), Export<ChildValue>("libera_spawnable_host_child_value"));
            VerifySamples();
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Camera weather: Camera Wrap (CPU evaluated, GPU compiled), Camera bounds, Camera Anchor, Owner Discontinuity (keep, kill + prefill, relocate; GPU inputs and Update reactions), samples.");
    }

    // ---- Camera Wrap ---------------------------------------------------------------------------------------------

    private static GraphNodeSnapshot WrapRenderer(string rendererType, double[] size, double[] center, double fade)
    {
        var renderer = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == rendererType);
        var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var definition = GraphNodeDefinition.All.Single(d => d.Kind.Value == RenderGraphCameraWrapLowering.Kind);
        var wrap = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Wrap", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new("size", "vector3", JsonSerializer.SerializeToElement(size)),
                new("center", "vector3", JsonSerializer.SerializeToElement(center)),
                new("fade", "float", JsonSerializer.SerializeToElement(fade))]);
        var toVector2 = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "ScalarToVector2");
        var fadeSize = new GraphNodeSnapshot(Guid.NewGuid(), toVector2.Kind, "Fade as size", 0, 0, toVector2.PortType, toVector2.PortCategory);
        graph = graph with
        {
            Nodes = [.. graph.Nodes, wrap, fadeSize],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("position" or "size")),
                new(wrap.Id, output.Id, "position", "position"), new(wrap.Id, fadeSize.Id, "a", "fade")]
        };
        if (RenderGraphSchema.Contract(renderer.Kind).Find("size") is not null)
            graph = graph with { Connections = [.. graph.Connections, new(fadeSize.Id, output.Id, "size", null)] };
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, "Rain", 0, 0, renderer.PortType, renderer.PortCategory, ChildGraph: graph);
    }

    private static void VerifyWrap(GraphCreate create, GraphDestroy destroy, GraphView view, GraphEvaluate evaluate)
    {
        double[] size = [10, 4, 10], center = [0, 1, 0];
        var compiled = RenderGraphCompilation.Compile(WrapRenderer("CpuParticleSpriteDraw", size, center, 1));
        var position = compiled.Outputs.Single(output => output.Id == "position").Offset;
        var sizeOffset = compiled.Outputs.Single(output => output.Id == "size").Offset;
        Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, "The Camera Wrap Render Graph must load.");
        try
        {
            var output = new double[compiled.Stride];
            (double[] Position, double Fade) Draw(double[] particle, double[] camera)
            {
                double[] matrix = [1, 0, 0, camera[0], 0, 1, 0, camera[1], 0, 0, 1, camera[2], 0, 0, 0, 1];
                Require(view(graph, matrix, [0, Math.PI / 2, 1, 0.1]) == 0, "set_view");
                var bytes = new byte[160];
                for (var lane = 0; lane < 3; lane++) BitConverter.TryWriteBytes(bytes.AsSpan(lane * 8), particle[lane]);
                BitConverter.TryWriteBytes(bytes.AsSpan(104), 1.0); // life
                Require(evaluate(graph, bytes, 1, IntPtr.Zero, 0, output) == 0, "evaluate");
                return (output[position..(position + 3)], output[sizeOffset]);
            }
            // #144: VM values are binary32.
            static bool Close(double[] a, double[] b) => a.Zip(b).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5 * Math.Max(1, Math.Abs(pair.Second)));
            // Camera at (100, 0, 0): the box is centred at (100, 1, 0), 10 x 4 x 10. A particle at the origin draws at
            // (100, 0, 0) (100 is a whole number of boxes away); one at (3, 2.5, -4) at (103, 2.5, -4); y wraps at 3.
            Require(Close(Draw([0, 0, 0], [100, 0, 0]).Position, [100, 0, 0]), "The origin wraps to the camera's box.");
            Require(Close(Draw([3, 2.5, -4], [100, 0, 0]).Position, [103, 2.5, -4]), "Inside the box nothing changes but the cell.");
            Require(Close(Draw([0, 3.5, 0], [100, 0, 0]).Position, [100, -0.5, 0]), "Above the top face it comes back from below.");
            Require(Close(Draw([7, 0, 0], [0, 0, 0]).Position, [-3, 0, 0]), "Beyond +x it comes back at -x.");
            // #285: two cameras that draw one effect take turns on one graph; each gets its own wrap, and the first one's
            // is unchanged after the second.
            var first = Draw([1, 0, 2], [100, 0, 0]);
            var second = Draw([1, 0, 2], [-50, 0, 30]);
            var again = Draw([1, 0, 2], [100, 0, 0]);
            Require(Close(first.Position, [101, 0, 2]) && Close(second.Position, [-49, 0, 32]), "Each camera evaluates its own wrap.");
            Require(first.Position.SequenceEqual(again.Position) && first.Fade == again.Fade, "A second camera must not change the first one's result.");
            // Edge Fade: 1 deep inside, 0.5 half a metre from a face (fade 1 m), 0 at the face.
            Require(Math.Abs(Draw([0, 1, 0], [0, 0, 0]).Fade - 1) < 1e-9, "Edge Fade is 1 inside.");
            Require(Math.Abs(Draw([4.5, 1, 0], [0, 0, 0]).Fade - 0.5) < 1e-9, "Edge Fade is 0.5 half a metre from a face.");
            Require(Math.Abs(Draw([0, 2.99999999, 0], [0, 0, 0]).Fade) < 1e-6, "Edge Fade is 0 at a face.");
        }
        finally { destroy(graph); }
        // GPU: the same graph compiles through the register compiler; a non-positive size is a compile error naming it.
        LiberaFx.Services.Gpu.GpuRenderGraph.Compile(WrapRenderer("GpuParticleSpriteRenderer", size, center, 1), new LiberaFx.Services.Gpu.GpuEditorState());
        RenderGraphCompilation.Compile(WrapRenderer("CpuParticleModelDraw", size, center, 0));
        RequireInvalid(() => RenderGraphCompilation.Compile(WrapRenderer("CpuParticleSpriteDraw", [10, 0, 10], center, 1)),
            "A zero box size must be rejected.");
    }

    // ---- Bounds --------------------------------------------------------------------------------------------------

    private static void VerifyBounds()
    {
        GraphNodeSnapshot With(GraphNodeSnapshot renderer, string mode) => renderer with
        {
            Parameters = [new(RendererBounds.ModeParameterId, "string", JsonSerializer.SerializeToElement(mode)),
                new(RendererBounds.ExtentParameterId, "vector3", JsonSerializer.SerializeToElement(new[] { 5.0, 2, 5 }))]
        };
        var cpu = WrapRenderer("CpuParticleSpriteDraw", [10, 4, 10], [0, 0, 0], 1);
        var camera = RendererBounds.Resolve(With(cpu, RendererBounds.Camera), gpu: false);
        Require(camera.Mode == "camera" && camera.Extent!.SequenceEqual([5.0, 2, 5]) && camera.Center!.SequenceEqual([0.0, 0, 0]),
            "Camera bounds write mode camera with the box.");
        Require(RendererBounds.Resolve(With(cpu, RendererBounds.Auto), gpu: false).Mode == "auto", "Auto stays allowed on CPU.");
        RequireInvalid(() => RendererBounds.Resolve(With(cpu, RendererBounds.Fixed), gpu: false), "Fixed bounds with Camera Wrap must be rejected.");
        var gpu = WrapRenderer("GpuParticleSpriteRenderer", [10, 4, 10], [0, 0, 0], 1);
        Require(RendererBounds.Resolve(With(gpu, RendererBounds.Camera), gpu: true).Mode == "camera", "GPU renderers take Camera bounds.");
        var definition = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "GpuParticleSpriteRenderer");
        var choices = definition.Parameters.Single(p => p.Id == RendererBounds.ModeParameterId).Editor!.Choices!.Select(c => c.Value).ToArray();
        Require(choices.SequenceEqual([RendererBounds.Fixed, RendererBounds.Camera]), "GPU renderers offer Fixed and Camera.");
    }

    // ---- Camera Anchor and Owner Discontinuity lowering -------------------------------------------------------------

    private static void VerifyAnchor()
    {
        foreach (var name in new[] { ParticleSamples.CameraSnowFollow, ParticleSamples.CameraDustAhead })
        {
            var lowered = CameraFollowLowering.Lower(ParticleSamples.Create(name));
            Require(Flatten(lowered).All(node => node.Kind.Value is not (CameraFollowLowering.AnchorKind or OwnerDiscontinuityLowering.Kind)),
                "Camera Anchor and Owner Discontinuity lower away.");
            Require(lowered.Nodes.Count(node => node.Kind.Value == "InputProperty" &&
                node.Name.StartsWith(GameIoSchema.DiscontinuityProperty, StringComparison.Ordinal)) == 4, "Four reserved properties.");
            // A second pass (package compile lowers, then VfxProgram lowers again) leaves the graph alone.
            Require(CameraFollowLowering.Lower(lowered).Nodes.Count == lowered.Nodes.Count, "Lowering twice is a no-op.");
        }
        // An authored Game I/O name in the reserved range is an error.
        var input = GraphNodeDefinition.All.Single(d => d.Kind.Value == "InputProperty");
        var authored = new GraphSnapshot([new GraphNodeSnapshot(Guid.NewGuid(), input.Kind, "Mine", 0, 0, input.PortType, input.PortCategory,
            Parameters: [new("name", "string", JsonSerializer.SerializeToElement(GameIoSchema.DiscontinuityProperty))])], []);
        RequireInvalid(() => CameraFollowLowering.Lower(authored), "A user property named __LFX_DISCONTINUITY must be rejected.");
    }

    private static IEnumerable<GraphNodeSnapshot> Flatten(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Flatten(child).Prepend(node) : [node]);

    // ---- Owner Discontinuity in the native host -------------------------------------------------------------------

    private sealed record Host(HostCreate Create, HostAdvance Advance, HostRelease Release, HostProperty Property,
        HostCount Count, HostAt At);

    private static readonly double[] Identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

    // Plays a sample with the camera at the origin for 1 s, then moves the camera to jumpMatrix and reports an Owner
    // Discontinuity from the origin to it (as the engine glue does on a camera cut, Kind -3), then plays one more frame
    // with nothing reported. Returns the particle positions before and after.
    private static (double[][] Before, double[][] After) Play(Host native, GraphSnapshot graph, double[] jumpMatrix, Guid effectNode = default)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var system = Flatten(graph).Single(node => node.Kind.Value == "CpuParticle").Id;
        Require(native.Create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host) == 0, "host create");
        try
        {
            void Set(string name, double[] values) => Require(native.Property(host, Name(name), values, (uint)values.Length) == 0, "set " + name);
            Set(GameIoSchema.CurrentCameraProperty, Identity);
            Set(GameIoSchema.DiscontinuityProperty, [0]);
            Require(native.Advance(host, 0, 0) == 0, "advance");
            for (var frame = 1; frame <= 60; frame++) Require(native.Advance(host, frame / 60.0, 1 / 60.0) == 0, "advance");
            var before = Positions(native, host, system, effectNode);
            Set(GameIoSchema.CurrentCameraProperty, jumpMatrix);
            Set(GameIoSchema.DiscontinuityPreviousProperty, Identity);
            Set(GameIoSchema.DiscontinuityNextProperty, jumpMatrix);
            Set(GameIoSchema.DiscontinuityKindProperty, [OwnerDiscontinuityLowering.KindCameraCut]);
            Set(GameIoSchema.DiscontinuityProperty, [1]);
            Require(native.Advance(host, 61 / 60.0, 1 / 60.0) == 0, "advance");
            Set(GameIoSchema.DiscontinuityProperty, [0]);
            Require(native.Advance(host, 62 / 60.0, 1 / 60.0) == 0, "advance");
            return (before, Positions(native, host, system, effectNode));
        }
        finally { native.Release(host); }
    }

    // effectNode: the first instance of that node instead of the root.
    private static double[][] Positions(Host native, ulong host, Guid system, Guid effectNode)
    {
        var container = effectNode.ToByteArray(bigEndian: true);
        var instance = effectNode == Guid.Empty ? 0ul : 1ul;
        var id = system.ToByteArray(bigEndian: true);
        Require(native.Count(host, container, instance, id, out var count) == 0, "count");
        var result = new double[count][];
        for (uint index = 0; index < count; index++)
        {
            Require(native.At(host, container, instance, id, index, out var particle) == 0, "particle");
            result[index] = Array.ConvertAll(particle.Position, value => (double)value);
        }
        return result;
    }

    private static byte[] Name(string name) => [.. System.Text.Encoding.UTF8.GetBytes(name), 0];

    private static double[] Moved(double x) => [1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

    private static void VerifyJumps(Host native)
    {
        var snow = ParticleSamples.Create(ParticleSamples.CameraSnowFollow);
        bool Near(double[] p) => Math.Abs(p[0]) < 20;
        bool Far(double[] p) => Math.Abs(p[0] - 100) < 20;

        // Snow, a 3 m jump (under the sample's 5 m): the flakes stay.
        var (before, near) = Play(native, snow, Moved(3));
        Require(before.Length > 1000 && before.All(Near), "Before the jump the snow is around the camera at the origin (Camera Anchor).");
        Require(before.All(p => p[1] > 2 - 6 - 1 && p[1] < 2 + 6 + 0.1), "The anchor's 2 m offset raises the box.");
        Require(near.Length >= before.Length, "A near jump keeps every flake.");

        // Snow, a 100 m jump: the old flakes die and the burst fills the new place.
        var (_, far) = Play(native, snow, Moved(100));
        Require(far.Count(Near) == 0, "A far jump kills every flake born before it.");
        Require(far.Count(Far) >= ParticleSamples.SnowPrefill, "A far jump bursts the prefill at the new place.");

        // Dust, the camera turns 90 degrees about Y (Forward = +X): the motes move with the emitter (Delta Matrix).
        var dust = ParticleSamples.Create(ParticleSamples.CameraDustAhead);
        double[] turned = [0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1];
        var (dustBefore, dustAfter) = Play(native, dust, turned);
        Require(dustBefore.Average(p => p[2]) > 3, "Before the turn the dust is ahead along +Z.");
        Require(dustAfter.Average(p => p[0]) > 3 && Math.Abs(dustAfter.Average(p => p[2])) < 2, "After the turn (relocated) it is ahead along +X.");

        // #377: the same in an Effect node, whose effect reacts to the owner of the one that plays it.
        foreach (var (name, graph, jump) in new[] { ("snow", snow, Moved(100)), ("dust", dust, turned) })
        {
            var node = EffectNodeAssets.CreateNode(new EffectNodeAssets.LoadedEffect(Path.GetFullPath(name + ".lfxproj"), graph with { FixedSeed = 1 }, "1", []), null, null, 0, 0);
            var start = FinishFixtures.Node("OnStart");
            var alone = Play(native, graph with { FixedSeed = 1 }, jump);
            var inside = Play(native, new GraphSnapshot([start, node], [new(start.Id, node.Id, "spawn", "then")]) { FixedSeed = 1 }, jump, node.Id);
            foreach (var (one, other) in new[] { (alone.Before, inside.Before), (alone.After, inside.After) })
                Require(one.Length == other.Length && one.Zip(other).All(pair => pair.First.Zip(pair.Second).All(lane => Math.Abs(lane.First - lane.Second) < 1e-4)),
                    $"The {name} in an Effect node jumps as it does alone ({one.Length} and {other.Length} particles).");
        }

        // GPU: Owner Discontinuity's Then drives a GPU particle's Emission burst (the host-side reaction).
        SpawnableGroupPackage.Compile(GpuJumpGraph());
    }

    private static GraphSnapshot GpuJumpGraph()
    {
        var sample = ParticleEmission.Migrate(ParticleSamples.Create("GpuCurlTurbulence"));
        var gpu = sample.Nodes.First(node => node.Kind.Value == "GpuParticle");
        var stage = ParticleEmission.Create(Guid.NewGuid(), 100, 0, 50, externalBurst: true);
        var signal = stage.ChildGraph!.Nodes.Single(node => node.Kind.Value == "GroupInputSignal");
        var definition = GraphNodeDefinition.All.Single(d => d.Kind.Value == OwnerDiscontinuityLowering.Kind);
        var jump = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Jump", 0, 0, definition.PortType, definition.PortCategory);
        var child = gpu.ChildGraph!;
        var old = ParticleEmission.Stage(child)!;
        var replaced = gpu with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => node.Id == old.Id ? stage with { Id = old.Id } : node)] } };
        return sample with
        {
            Nodes = [.. sample.Nodes.Select(node => node.Id == gpu.Id ? replaced : node), jump],
            Connections = [.. sample.Connections, new(jump.Id, gpu.Id, ParticleEmission.PortId(signal.Id), "then")]
        };
    }

    // ---- Samples -------------------------------------------------------------------------------------------------

    private static void VerifySamples()
    {
        foreach (var name in new[] { ParticleSamples.CameraRainVolume, ParticleSamples.CameraSnowFollow, ParticleSamples.CameraDustAhead })
        {
            var package = SpawnableGroupPackage.Compile(ParticleSamples.Create(name));
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            var draw = render.RootElement.GetProperty("cpuParticles").EnumerateArray().Single();
            var mode = draw.GetProperty("bounds").GetProperty("mode").GetString();
            Require(mode == (name == ParticleSamples.CameraRainVolume ? "camera" : "auto"), $"{name} bounds must be {mode}.");
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void RequireInvalid(Action action, string message)
    {
        try { action(); }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException) { return; }
        throw new InvalidOperationException(message);
    }
}
