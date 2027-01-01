using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #147 fixed step on the GPU (docs/design/time-determinism.md, "Fixed step"): an effect with a 60 Hz fixed step holds
// a CPU and a GPU system with the same emission: 30 particles per second from the start, a burst of BurstA at
// DelayA (inside step 31) and, BurstDelay later, a burst of BurstB (inside step 34). At 30 fps every frame runs two
// steps, so step 31 is the first and step 34 the second of a frame: an engine that took the frame's inputs once (at
// its first or last step) would move one of the bursts. Engines dispatch the GPU once per step with that step's
// inputs (SpawnableHost::fixedStepValue), so the GPU particles are bit-identical at 30, 60 and 144 fps.
// Tests/Engines/fixed_step.py plays the fixture at each frame rate for Seconds and compares the CPU and GPU particles across frame rates.
// --fixed-step-fixtures DIR writes pause-burst.lfxp (BurstSignalTests), fixed-step.lfxp, free-step.lfxp (the same effect without a fixed step) and fixed-step.txt ("<role> <node id>" for cpu and gpu, and
// "counter": the GPU's emission total that liberafx_fixed_step_tests reads per step).
internal static class FixedStepFixtures
{
    internal const int Rate = 60;
    internal const double SpawnPerSecond = 30;
    internal const int BurstA = 5, BurstB = 3;
    internal const double DelayA = 0.5 + 1.0 / 120, BurstDelay = 0.05; // step 31 (0.5 .. 0.5167), step 34 (0.55 .. 0.5667)
    internal const double Seconds = 1;
    internal const int Capacity = 64;
    internal static readonly int[] FramesPerSecond = [30, 60, 144];

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "fixed-step.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        // The same effect without a fixed step (same node ids), for the native game API test.
        File.WriteAllBytes(Path.Combine(directory, "free-step.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with { FixedStepRate = 0 })));
        var counter = ParticleEmission.DerivedId(graph.Nodes.Single(node => node.Name == "gpu").Id, "output");
        File.WriteAllLines(Path.Combine(directory, "fixed-step.txt"),
            new[] { "cpu", "gpu" }.Select(role => $"{role} {graph.Nodes.Single(node => node.Name == role).Id:D}")
                .Append($"counter {counter:D}"));
        BurstSignalTests.WritePause(directory);
        PlaybackTableTests.Write(directory);
        WriteOwnerFollow(directory);
        TopologyLayerTests.WriteFixedStepRibbons(directory); // #277
        Console.WriteLine($"Fixed step fixtures written to {directory}.");
    }

    /// <summary>.NET side: the host records each step's GPU inputs, so the burst counter rises in the step that
    /// contains its trigger at every frame rate.</summary>
    internal static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var compiled = SpawnableGroupPackage.Compile(graph);
        Require(compiled.FixedStepRate == Rate, "The fixture has a 60 Hz fixed step.");
        var bytes = SpawnableGroupPackageBinary.Serialize(compiled);
        // The GPU counts the emission total (RenderProgramBindings: burstCounterNode is the emission's output).
        var counterNode = ParticleEmission.DerivedId(graph.Nodes.Single(node => node.Name == "gpu").Id, "output");
        using var native = new Native();
        var sequences = new Dictionary<int, List<double>>();
        foreach (var fps in FramesPerSecond)
        {
            sequences[fps] = native.StepCounters(bytes, counterNode, fps, Seconds, out var maxSteps);
            Require(maxSteps == (fps == 30 ? 2u : 1u), $"At {fps} fps a frame runs at most {(fps == 30 ? 2 : 1)} steps ({maxSteps}).");
        }
        var steps = (int)(Seconds * Rate);
        Require(sequences.Values.All(sequence => sequence.Count == steps), $"Every frame rate runs {steps} steps ({string.Join(", ", sequences.Values.Select(s => s.Count))}).");
        Require(sequences[30].SequenceEqual(sequences[60]) && sequences[144].SequenceEqual(sequences[60]),
            "The burst counter of each step is the same at 30, 60 and 144 fps.");
        // Step n (from 1) ends at n / 60 s: the rate has asked for floor(n / 2) particles, burst A joins in step 31 and
        // burst B in step 34.
        for (var n = 1; n <= steps; ++n)
        {
            var expected = Math.Floor(n * SpawnPerSecond / Rate) + (n >= 31 ? BurstA : 0) + (n >= 34 ? BurstB : 0);
            Require(sequences[60][n - 1] == expected, $"Step {n} counts {expected} spawn requests ({sequences[60][n - 1]}).");
        }
        Console.WriteLine("PASS fixed step GPU inputs (one counter per step, the same at 30, 60 and 144 fps)");
        var owned = OwnerFollowGraph();
        GraphValidator.ValidateDocument(owned);
        OwnerFollowGroups(owned, SpawnableGroupPackage.Compile(owned));
        foreach (var (output, what) in new[] { ("offset", "the matrix of a draw"), ("height", "the position in the matrix"), ("size", "the size in the matrix"), ("owner", "the matrix of the owner") })
        {
            var named = ThroughNamedReroute(owned, output);
            GraphValidator.ValidateDocument(named);
            try { OwnerFollowGroups(named, SpawnableGroupPackage.Compile(named)); }
            catch (Exception error) { throw new InvalidOperationException($"With {what} through a Named Reroute: {error.Message}", error); }
        }
        EveryDrawOnOneMatrixFollows();
        TopologyLayerTests.FixedStepRibbonDraws(SpawnableGroupPackage.Compile(TopologyLayerTests.FixedStepRibbons())); // #277
        Console.WriteLine("PASS owner-attached Draw Matrices are listed in ownerDrawRows (#283)");
    }

    // ---- #283 owner-attached draws (docs/design/time-determinism.md, "Attached effects") ----
    // A 30 Hz effect: "cpu" draws at Owner Matrix x Transform (0, 2, 0) (the Draw Matrix follows the owner), "gpu" at
    // Owner Matrix itself, "world" emits at the owner and draws in the world (its Draw Matrix does not follow). The
    // render configuration lists the two following Draw Matrices ("ownerDrawRows"); owner-follow.txt names them
    // ("draw <row0> <row1> <row2> <row3>", the cpu one first), the offset ("offset 0 2 0") and the cpu, world and gpu
    // systems for liberafx_fixed_step_tests.
    internal const int OwnerFollowRate = 30;
    private const double NamedSize = .5; // owner-follow-size.lfxp: the size of the cpu draw, through a Named Reroute

    internal static GraphSnapshot OwnerFollowGraph()
    {
        var cpu = Cpu();
        var world = Cpu() with { Name = "world" };
        var gpu = Gpu();
        var owner = Plain("OwnerMatrix", "owner");
        var offset = Plain("Transform", "offset", new NodeParameterSnapshot("position", "vector3", JsonSerializer.SerializeToElement(new[] { 0d, 2d, 0d })));
        return RibbonTestGraphs.Direct(new GraphSnapshot([cpu, world, gpu, owner, offset],
        [
            new(owner.Id, offset.Id, "parent", "value"),
            new(offset.Id, cpu.Id, "drawMatrix", "value"),
            new(owner.Id, gpu.Id, "drawMatrix", "value"),
            new(owner.Id, world.Id, "emitterMatrix", "value")
        ])) with { FixedStepRate = OwnerFollowRate };
    }

    // The same effect with one value through a Named Reroute, which is only another way to draw its wire. "height" and "size" are the position and the scale of "offset" as a node of their own.
    private static GraphSnapshot ThroughNamedReroute(GraphSnapshot graph, string output)
    {
        if (output is "height" or "size")
        {
            var (pin, value) = output == "height" ? ("position", new[] { 0d, 2d, 0d }) : ("scale", new[] { NamedSize, NamedSize, NamedSize });
            var own = Plain("FloatX3", output, new NodeParameterSnapshot("value", "vector3", JsonSerializer.SerializeToElement(value)));
            graph = graph with { Nodes = [.. graph.Nodes, own], Connections = [.. graph.Connections, new(own.Id, graph.Nodes.Single(node => node.Name == "offset").Id, pin, GraphNodeDefinition.Find(own.Kind)!.OutputPorts?[0].Id)] };
        }
        var source = graph.Nodes.Single(node => node.Name == output).Id;
        var name = new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("kept"));
        var (declaration, usage) = (Plain("NamedRerouteDeclaration", "declaration", name), Plain("NamedRerouteUsage", "usage", name));
        var from = graph.Connections.First(edge => edge.SourceNodeId == source).SourcePortId;
        return graph with
        {
            Nodes = [.. graph.Nodes, declaration, usage],
            Connections = [.. graph.Connections.Select(edge => edge.SourceNodeId == source ? edge with { SourceNodeId = usage.Id, SourcePortId = "out" } : edge), new(source, declaration.Id, "in", from)]
        };
    }

    private static GraphNodeSnapshot Plain(string type, string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(type);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    private static void WriteOwnerFollow(string directory)
    {
        WriteOwnerFollow(directory, "owner-follow", OwnerFollowGraph());
        WriteOwnerFollow(directory, "owner-follow-size", ThroughNamedReroute(OwnerFollowGraph(), "size"));
        var ribbons = SpawnableGroupPackage.Compile(TopologyLayerTests.RibbonsAtTheOwner());
        File.WriteAllBytes(Path.Combine(directory, "owner-follow-ribbon.lfxp"), SpawnableGroupPackageBinary.Serialize(ribbons));
        File.WriteAllLines(Path.Combine(directory, "owner-follow-ribbon.txt"), RibbonRows(ribbons).Select(rows => "draw " + string.Join(" ", rows)));
    }

    private static void WriteOwnerFollow(string directory, string file, GraphSnapshot graph)
    {
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        var groups = OwnerFollowGroups(graph, package);
        File.WriteAllBytes(Path.Combine(directory, file + ".lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllLines(Path.Combine(directory, file + ".txt"),
            groups.Select(group => "draw " + string.Join(" ", group.Select(id => id.ToString("D")))).Append("offset 0 2 0")
                .Concat(new[] { "cpu", "world", "gpu" }.Select(name => $"{name} {graph.Nodes.Single(node => node.Name == name).Id:D}")));
    }

    // #648: a Ribbon card of a Direct Draw is drawn by itself, with rows under its own id. CpuScanDome draws a ribbon (Lines) and particles
    // (Joints) at one matrix of the owner: with only one of them listed, the lines lag behind the joints between two steps.
    private static void EveryDrawOnOneMatrixFollows()
    {
        foreach (var (sample, draws) in new[] { ("CpuScanDome", 2), ("DirectRubberBand", 1) })
        {
            var render = System.Text.Json.Nodes.JsonNode.Parse(SpawnableGroupPackage.Compile(ParticleSamples.Create(sample)).RootRenderConfiguration)!;
            string[] Rows(System.Text.Json.Nodes.JsonNode? rows) => [.. rows!.AsArray().Select(row => row!.GetValue<string>())];
            var drawn = render["cpuParticles"]!.AsArray().Where(draw => draw!["drawMatrixRowNodeIds"] is not null).Select(draw => Rows(draw!["drawMatrixRowNodeIds"])).ToList();
            var following = (render["ownerDrawRows"] as System.Text.Json.Nodes.JsonArray ?? []).Select(Rows).ToList();
            Require(drawn.Count == draws && following.Count == draws && drawn.All(rows => following.Any(rows.SequenceEqual)),
                $"{sample}: all {draws} draws follow the owner between two steps ({drawn.Count} drawn with a matrix, {following.Count} follow).");
        }
        // The same with a ribbon of GPU particles, whose rows are in the GPU program.
        var package = SpawnableGroupPackage.Compile(TopologyLayerTests.RibbonsAtTheOwner());
        var listed = (System.Text.Json.Nodes.JsonNode.Parse(package.RootRenderConfiguration)!["ownerDrawRows"] as System.Text.Json.Nodes.JsonArray ?? [])
            .Select(group => group!.AsArray().Select(row => row!.GetValue<string>()).ToArray()).ToList();
        Require(listed.Count == 3 && RibbonRows(package).All(rows => listed.Any(rows.SequenceEqual)),
            $"A sprite and a ribbon of one Direct Draw, and a ribbon of GPU particles in another, follow the owner, and nothing else does ({listed.Count} follow).");
    }

    // The Draw Matrix rows that the three draws of RibbonsAtTheOwner read: the sprite, the ribbon beside it, the ribbon of GPU particles.
    private static string[][] RibbonRows(SpawnableGroupPackage package)
    {
        static string[] Rows(JsonElement draw) => [.. draw.GetProperty("drawMatrixRowNodeIds").EnumerateArray().Select(row => row.GetString()!)];
        static bool Has(JsonElement draw) => draw.TryGetProperty("drawMatrixRowNodeIds", out var rows) && rows.ValueKind == JsonValueKind.Array;
        static bool Ribbon(JsonElement draw) => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "ribbon";
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        var cpu = render.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(Has).ToArray();
        var gpu = programs.RootElement.GetProperty("programs").EnumerateArray().Select(program => program.GetProperty("delivery"))
            .SelectMany(delivery => delivery.TryGetProperty("topologyDraws", out var draws) ? draws.EnumerateArray().ToArray() : []).Single(Has);
        return [Rows(cpu.Single(draw => !Ribbon(draw))), Rows(cpu.Single(Ribbon)), Rows(gpu)];
    }

    // The package's ownerDrawRows: exactly the cpu and the gpu Draw Matrices (cpu first), never the world one.
    internal static IReadOnlyList<Guid[]> OwnerFollowGroups(GraphSnapshot graph, SpawnableGroupPackage package)
    {
        var render = System.Text.Json.Nodes.JsonNode.Parse(package.RootRenderConfiguration)!;
        var groups = (render["ownerDrawRows"] as System.Text.Json.Nodes.JsonArray ?? [])
            .Select(group => group!.AsArray().Select(row => Guid.Parse(row!.GetValue<string>())).ToArray()).ToList();
        Guid[] Rows(string name) => Enumerable.Range(0, 4).Select(row => new Guid(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes($"LiberaFx.cpu-emitter.v1:{graph.Nodes.Single(node => node.Name == name).Id:D}:draw-row{row}")).AsSpan(0, 16), true)).ToArray();
        var gpu = graph.Nodes.Single(node => node.Name == "gpu").Id;
        var gpuRows = (render["gpuDrawTransforms"] as System.Text.Json.Nodes.JsonArray ?? [])
            .Single(entry => Guid.Parse(entry!["nodeId"]!.GetValue<string>()) == gpu)!["rowNodeIds"]!.AsArray()
            .Select(row => Guid.Parse(row!.GetValue<string>())).ToArray();
        var cpuRows = Rows("cpu");
        Require(groups.Count == 2 && groups.Any(group => group.SequenceEqual(cpuRows)) && groups.Any(group => group.SequenceEqual(gpuRows)),
            $"ownerDrawRows lists the cpu and gpu Draw Matrices and nothing else ({groups.Count}).");
        Require(!groups.Any(group => group.SequenceEqual(Rows("world"))), "The world system's Draw Matrix does not follow the owner.");
        return [cpuRows, gpuRows];
    }

    internal static GraphSnapshot Graph() =>
        RibbonTestGraphs.Direct(new GraphSnapshot([Cpu(), Gpu()], [])) with { FixedStepRate = Rate };

    // Emission: rate from the start, Delay → burst A → Delay → burst B; the total is what the GPU counts.
    private static GraphNodeSnapshot Emission(Guid owner)
    {
        var stage = ParticleEmission.Create(owner, SpawnPerSecond, 0);
        var contents = stage.ChildGraph!;
        // The initial burst (0) passes Emission Start on through its Then: a Signal output has one destination.
        var start = contents.Nodes.Single(node => node.Name == "Initial Burst");
        var output = contents.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind));
        var total = contents.Connections.Single(edge => edge.TargetNodeId == output.Id);
        var delayA = ParticleEmission.Node("Delay", Guid.NewGuid(), 40, 900, ("seconds", DelayA));
        var burstA = ParticleEmission.Node("EmissionBurst", Guid.NewGuid(), 520, 900, ("value", BurstA));
        var delayB = ParticleEmission.Node("Delay", Guid.NewGuid(), 800, 900, ("seconds", BurstDelay));
        var burstB = ParticleEmission.Node("EmissionBurst", Guid.NewGuid(), 1100, 900, ("value", BurstB));
        var addA = ParticleEmission.Node("Add", Guid.NewGuid(), 1300, 600);
        var addB = ParticleEmission.Node("Add", Guid.NewGuid(), 1400, 600);
        return stage with
        {
            ChildGraph = contents with
            {
                Nodes = [.. contents.Nodes, delayA, burstA, delayB, burstB, addA, addB],
                Connections = [.. contents.Connections.Where(edge => edge != total),
                    new(start.Id, delayA.Id, "signal", "signal"), new(delayA.Id, burstA.Id, "signal", "then"),
                    new(burstA.Id, delayB.Id, "signal", "signal"), new(delayB.Id, burstB.Id, "signal", "then"),
                    new(total.SourceNodeId, addA.Id, "a", total.SourcePortId), new(burstA.Id, addA.Id, "b", "value"),
                    new(addA.Id, addB.Id, "a"), new(burstB.Id, addB.Id, "b", "value"), new(addB.Id, output.Id)]
            }
        };
    }

    // ---- GPU: born at (0, 1, 0), moving +X at 1 m/s; the position tells the birth step apart. ----

    private static GpuProgram GpuProgram()
    {
        var spawn = GpuDsl.Compile("""
            @Position = float3(0, 1, 0);
            @Velocity = float3(1, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.2, 0.2);
            @Color = float4(1, 1, 1, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("@Position += @Velocity * dt;", "update", KernelStage.Update);
        var program = new GpuEditorState().Program with { Capacity = Capacity, InitialBurst = 0, SpawnRate = SpawnPerSecond };
        return program with { Kernels = [spawn, update] };
    }

    private static GraphNodeSnapshot Gpu()
    {
        var state = new GpuEditorState();
        state = state with
        {
            Program = GpuProgram(),
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white")
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "gpu", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([Emission(id)], [])));
    }

    // ---- CPU: the same particles and emission (the CPU reference for the engines). ----

    private static GraphNodeSnapshot Cpu()
    {
        var system = SpawnTimingFixtures.Cpu();
        return system with
        {
            Name = "cpu",
            Parameters = system.Parameters!.Select(parameter => parameter.Id switch
            {
                "burst" => parameter with { Value = JsonSerializer.SerializeToElement(0) },
                "capacity" => parameter with { Value = JsonSerializer.SerializeToElement(Capacity) },
                _ => parameter
            }).ToArray(),
            ChildGraph = system.ChildGraph! with { Nodes = [Emission(system.Id), .. system.ChildGraph.Nodes] }
        };
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }

    [StructLayout(LayoutKind.Sequential)]
    private struct FixedStepInfo
    {
        public double StepSeconds, Alpha, DroppedSeconds;
        public uint StepsLastAdvance, MaxSteps;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Value
    {
        public double X, Y, Z, W;
        public uint Width, Reserved;
    }

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        /// <summary>Plays at fps for seconds and returns the burst counter after every step, in step order.</summary>
        public List<double> StepCounters(byte[] package, Guid counterNode, int fps, double seconds, out uint maxSteps)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var info = Export<Info>("libera_spawnable_host_fixed_step_info");
            var value = Export<StepValue>("libera_spawnable_host_fixed_step_value");
            Check(create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var node = counterNode.ToByteArray(true);
            var counters = new List<double>();
            maxSteps = 0;
            try
            {
                Check(advance(host, 0, 0), "start step");
                Check(info(host, out var start), "start info");
                Require(start.StepsLastAdvance == 0 && value(host, IntPtr.Zero, 0, node, 0, out _) != 0,
                    "The start step runs no fixed step, and step 0 of it cannot be read.");
                for (var frame = 1; frame <= (int)Math.Round(seconds * fps); ++frame)
                {
                    Check(advance(host, (double)frame / fps, 1.0 / fps), $"advance {frame}");
                    Check(info(host, out var step), "info");
                    Require(step.StepSeconds == 1.0 / Rate, "The step is 1/60 s.");
                    maxSteps = Math.Max(maxSteps, step.StepsLastAdvance);
                    for (var index = 0u; index < step.StepsLastAdvance; ++index)
                    {
                        Check(value(host, IntPtr.Zero, 0, node, index, out var counter), $"step value {index}");
                        Require(counter.Width == 1, "The burst counter is a Float.");
                        counters.Add(counter.X);
                    }
                    Require(value(host, IntPtr.Zero, 0, node, step.StepsLastAdvance, out _) != 0, "A step past the last advance is refused.");
                }
            }
            finally { Check(release(host), "release"); }
            return counters;
        }

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step) => Require(status == 0, $"Native operation {step} failed: {status}");
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Info(ulong host, out FixedStepInfo info);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int StepValue(ulong host, IntPtr container, ulong instance, byte[] node, uint step, out Value value);
    }
}
