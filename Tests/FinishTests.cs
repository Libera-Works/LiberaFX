using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using System.Runtime.InteropServices;

namespace LiberaFx.Tests;

// #290 (docs/design/game-api.md §6): what Finish waits for and what the package tells Core about it.
internal static class FinishTests
{
    public static void Run()
    {
        Samples();
        Package();
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        Values(library);
        FinishAndStop(library);
        Endings(library);
        Rockets(library);
        SignalEnding(library);
        RenderGraphs(library);
        Console.WriteLine("Finish: passed.");
    }

    // What the converter tells Core, and where the GPU reads the node's values.
    private static void Package()
    {
        var package = SpawnableGroupPackage.Compile(FinishFixtures.Graph());
        Require(package.RootGpuLifetime is { Known: true, Seconds: >= FinishFixtures.Life and < FinishFixtures.Life + 1e-3 }, "The fixture's GPU particles live 2 s.");
        Require(!package.DynamicEmissionKeepAlive || !package.AutoDestroyWhenIdle, "The fixture ends only when asked to.");
        Require(SpawnableGroupPackage.Compile(FinishFixtures.Forever()).RootGpuLifetime is { Known: false }, "A lifetime of 1,000,000 s counts as forever.");
        var automatic = SpawnableGroupPackage.Compile(FinishFixtures.Automatic());
        Require(automatic is { AutoDestroyWhenIdle: true, DynamicEmissionKeepAlive: false, RootGpuLifetime.Known: true }, "A bounded GPU burst may end automatically.");
        var bytes = SpawnableGroupPackageBinary.Serialize(automatic);
        Require(SpawnableGroupPackageBinary.Deserialize(bytes).RootGpuLifetime == automatic.RootGpuLifetime, "The bound survives the package.");
        var configuration = System.Text.Encoding.UTF8.GetString(package.RootRenderConfiguration);
        Require(configuration.Contains("\"gpuDiscontinuity\":[{", StringComparison.Ordinal), "A GPU program that reads Finish State gets its rows.");
        using var programs = System.Text.Json.JsonDocument.Parse(package.RootGpuPrograms);
        Require(programs.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetProperty("renderGraph")
            .GetProperty("base64").GetString() is { } packet && ReadsProgress(packet), "The packed GPU sprite draws with its Render Graph's Finish State.");
    }

    // CPU particles, the rows the GPU reads, and the host agree on every frame; a timed Finish runs Progress over its time.
    private static void Values(string library)
    {
        foreach (var seconds in new[] { -1.0, 1.0 })
        {
            var graph = FinishFixtures.Graph();
            var package = SpawnableGroupPackage.Compile(graph);
            var cpu = graph.Nodes.Single(node => node.Name == "cpu").Id;
            using var session = new EditorNativeHostSession(package, library);
            var rows = System.Text.Json.JsonDocument.Parse(package.RootRenderConfiguration).RootElement.GetProperty("gpuDiscontinuity")[0]
                .GetProperty("rowNodeIds").EnumerateArray().Select(item => item.GetGuid()).ToArray();
            session.Advance(0);
            for (var frame = 1; frame <= 30; frame++) session.Advance(frame / 60.0, 1 / 60.0);
            Same((false, 0, 0), "before Finish");
            session.Finish(seconds);
            for (var frame = 31; frame < 80; frame++)
            {
                session.Advance(frame / 60.0, 1 / 60.0);
                var time = (frame - 30) / 60.0;
                var state = session.ReadFinishState();
                // Without a time: the GPU particles' 2 s (no CPU particle lives longer than that).
                Require(state.Finishing && Math.Abs(state.Time - time) < 1e-6 && Math.Abs(state.Progress - time / (seconds < 0 ? FinishFixtures.Life : seconds)) < 1e-4,
                    $"Frame {frame}: the host reports {state}.");
                Same(state, $"frame {frame}");
            }

            void Same((bool Finishing, double Time, double Progress) expected, string when)
            {
                var particles = session.CpuParticlePositions(cpu);
                Require(particles.Count > 0, "The fixture has no CPU particles " + when);
                foreach (var position in particles)
                    Require(Math.Abs(position[0] + FinishFixtures.Side - (expected.Finishing ? 1 : 0)) < 1e-5 && Math.Abs(position[1] - expected.Time) < 1e-5 &&
                        Math.Abs(position[2] - expected.Progress) < 1e-5, $"A CPU particle read {string.Join(", ", position)} {when}, not {expected}.");
                var progress = session.ReadRoot(rows[0]).Lanes[3];
                var shifted = session.ReadRoot(rows[1]).Lanes[3];
                Require(Math.Abs(progress - expected.Progress) < 1e-5 && Math.Abs(shifted - (expected.Finishing ? expected.Time + 1 : 0)) < 1e-5,
                    $"The GPU rows hold {progress} and {shifted} {when}, not {expected}.");
            }
        }
    }

    // The same effect ended by Finish(0) and by Stop: what the game hears.
    private static void FinishAndStop(string library)
    {
        EditorNativeHostSession Start()
        {
            var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(FinishFixtures.Graph()), library);
            session.Advance(0);
            session.Advance(0.5, 0.5);
            Require(session.ActiveCount == 1 && session.GameIoEvents.Count == 0, "The fixture must play one instance.");
            return session;
        }
        static string Heard(EditorNativeHostSession session) => string.Join(",", session.GameIoEvents.Select(item => item.PortName));
        using (var finished = Start())
        {
            finished.Finish(0);
            Require(!finished.RootVisible && finished.ActiveCount == 0 && Heard(finished) == "ownerEnded,finished",
                $"Finish(0) must send Owner Destroy and On Destroy ({Heard(finished)}).");
        }
        using (var stopped = Start())
        {
            stopped.Stop();
            Require(stopped.ActiveCount == 0 && Heard(stopped) == "", $"Stop sends neither ({Heard(stopped)}).");
        }
        using (var both = Start())
        {
            both.Finish(5);
            both.Advance(1, 0.5);
            both.Stop();
            Require(Heard(both) == "ownerEnded", $"Stop during a Finish sends no On Destroy ({Heard(both)}).");
        }
        using (var timed = Start())
        {
            timed.Finish(1); // the instance (10 s) and the particles (2 s) are left
            timed.Advance(1.4, 0.9);
            Require(timed.RootVisible && timed.ActiveCount == 1, "The instance lives until the time runs out.");
            timed.Advance(1.5, 0.1);
            Require(!timed.RootVisible && timed.ActiveCount == 0 && Heard(timed) == "ownerEnded,finished" &&
                timed.Events.All(item => item.Kind != 3), $"A Finish whose time runs out still ends naturally ({Heard(timed)}).");
        }
    }

    private static double EndOf(EditorNativeHostSession session, double from, double until)
    {
        for (var frame = (int)Math.Round(from * 60) + 1; frame <= until * 60 + 0.5; frame++)
        {
            session.Advance(frame / 60.0, 1 / 60.0);
            if (!session.RootVisible) return frame / 60.0;
        }
        return double.PositiveInfinity;
    }

    // When effects with GPU particles at the root end.
    private static void Endings(string library)
    {
        double End(GraphSnapshot graph, double? seconds)
        {
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
            session.Advance(0);
            for (var frame = 1; frame <= 30; frame++) session.Advance(frame / 60.0, 1 / 60.0);
            if (seconds is { } given) session.Finish(given);
            if (!session.RootVisible) return 0.5;
            var end = EndOf(session, 0.5, 20);
            Require(double.IsInfinity(end) || session.GameIoEvents.Count(item => item.PortName == "finished") == 1, "On Destroy fires once.");
            return end;
        }
        var withoutInstance = FinishFixtures.Graph();
        withoutInstance = withoutInstance with
        {
            Nodes = withoutInstance.Nodes.Where(node => node.Name != "child" && node.Kind.Value != "OnStart").ToArray(),
            Connections = withoutInstance.Connections.Where(edge => withoutInstance.Nodes.Single(node => node.Id == edge.SourceNodeId).Kind.Value == "OnDestroy").ToArray()
        };
        Near(End(withoutInstance, -1), 2.5, "the longest lifetime of the GPU particles");
        Near(End(FinishFixtures.Graph(), -1), 10, "the instance of 10 s");
        Near(End(FinishFixtures.Forever(), -1), 0.5, "no known bound: at once");
        Near(End(FinishFixtures.Forever(), 1.5), 2, "the given time keeps particles that live forever");
        Require(double.IsInfinity(End(FinishFixtures.Forever(), null)), "Particles that live forever play on.");
        Near(End(FinishFixtures.Automatic(), null), FinishFixtures.AutoLife + 1 / 60.0, "the automatic end waits for the GPU burst");
        static void Near(double actual, double expected, string what) =>
            Require(Math.Abs(actual - expected) < 0.02, $"{what}: ended at {actual}, not {expected}.");
    }

    // Sparks born from the deaths of rockets: none from the first step after Finish on, and it waits for what lives only.
    private static void Rockets(string library)
    {
        var graph = FinishFixtures.CpuRockets();
        var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id;
        int Play(int finishAt)
        {
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
            session.Advance(0);
            var most = 0;
            for (var frame = 1; frame <= 60; frame++)
            {
                session.Advance(frame / 60.0, 1 / 60.0);
                if (frame == finishAt) session.Finish(-1);
                Require(session.RootVisible, "The particles of 2 s keep the effect.");
                most = Math.Max(most, session.CpuParticlePositions(sparks).Count);
            }
            return most;
        }
        Require(Play(0) == 320, "Without Finish 8 rockets burst into 40 sparks each.");
        Require(Play(20) == 0, "A rocket in the air at Finish lives out its life and does not burst.");
        Require(Play(30) == 0, "Nor does one that died in the step before Finish.");
        Require(Play(32) == 320, "Sparks born before Finish live on.");

        var gpu = SpawnableGroupPackage.Compile(FinishFixtures.GpuRockets());
        var life = gpu.RootGpuLifetime!;
        Require(life is { Known: true, FinishKnown: true } && Math.Abs(life.Seconds - life.FinishSeconds - 0.6) < 1e-3,
            $"An automatic end also waits for the sparks to come, 0.1 + 0.5 s: {life}.");
        Require(SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(gpu)).RootGpuLifetime == life, "Both bounds survive the package.");
        using (var session = new EditorNativeHostSession(gpu, library))
        {
            session.Advance(0);
            session.Advance(0.2, 0.2);
            session.Finish(-1);
            Near(EndOf(session, 0.2, 10), 0.2 + life.FinishSeconds, "Finish waits for the rockets only");
        }
        using (var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(FinishFixtures.GpuRockets(automatic: true)), library))
        {
            session.Advance(0);
            Near(EndOf(session, 0, 10), 1 / 60.0 + life.Seconds, "the automatic end waits for rockets and sparks");
        }
        EventChildrenEnd(library);
        static void Near(double actual, double expected, string what) =>
            Require(Math.Abs(actual - expected) < 0.02, $"{what}: ended at {actual}, not {expected}.");
    }

    // What an Emission counts ends with the events: the effect ends by itself once the last child is dead.
    private static void EventChildrenEnd(string library)
    {
        var graph = FinishFixtures.CpuRockets(automatic: true);
        var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id;
        using (var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library))
        {
            session.Advance(0);
            var (most, frame) = (0, 1);
            for (; frame <= 300; frame++)
            {
                session.Advance(frame / 60.0, 1 / 60.0);
                if (!session.RootVisible) break;
                most = Math.Max(most, session.CpuParticlePositions(sparks).Count);
            }
            // Rockets of 0.5 s die in step 30, their sparks of 0.5 s are born in step 31.
            Require(most == 320 && frame is >= 61 and <= 64, $"CPU rockets burst, then the effect ends: {most} sparks, {frame} frames.");
        }
        Require(Math.Abs(EffectLengthMeasurement.Measure(graph, library).Seconds - 61 / 60.0) < 0.02, "The preview measures the CPU sparks.");
        var gpu = EffectLengthMeasurement.Measure(FinishFixtures.GpuRockets(), library);
        var life = SpawnableGroupPackage.Compile(FinishFixtures.GpuRockets()).RootGpuLifetime!.Seconds;
        Require(gpu.Kind == EffectLengthKind.Ends && Math.Abs(gpu.Seconds - life) < 0.03, $"The preview measures the GPU sparks: {gpu}, {life}.");

        // Read from the graph as it is edited, it is the same as in the package (MCP and the inspector read it so).
        var authored = GpuRootLifetime.Of(FinishFixtures.GpuRockets())!;
        Require(authored.Unbounded.Count == 0 && Math.Abs(authored.Seconds - life) < 1e-9, $"The graph says {authored.Seconds} s, the package {life} s.");
        var endless = EffectLengthMeasurement.Measure(FinishFixtures.GpuEndlessSparks(), library);
        Require(endless.Kind == EffectLengthKind.NeverEnds && endless.Reason!.Contains("Sparks", StringComparison.Ordinal), $"The preview names sparks that make sparks: {endless}.");

        // Still kept until something stops it: a rate, a count of points, children that live forever.
        bool Kept(Func<GraphSnapshot, GraphSnapshot> change, GraphSnapshot from) => SpawnableGroupPackage.Compile(change(from)).DynamicEmissionKeepAlive;
        Require(!Kept(item => item, graph) && !Kept(item => item, FinishFixtures.GpuRockets()), "Counting events does not keep an effect.");
        Require(Kept(item => Emission(item, "EmitterRate", "rate", 1d), graph), "A rate does.");
        Require(Kept(item => Emission(item, "PointSetCount", "domain", "points"), graph), "Counting points does.");
        Require(Kept(item => FinishFixtures.WithSparkLife(item, "1000000"), FinishFixtures.GpuRockets()), "GPU children without a longest lifetime do.");

        static GraphSnapshot Emission<TValue>(GraphSnapshot graph, string kind, string parameter, TValue value) => graph with
        {
            Nodes = graph.Nodes.Select(node => node.Name != "Sparks" ? node : node with { ChildGraph = node.ChildGraph! with {
                Nodes = node.ChildGraph.Nodes.Select(stage => stage.Kind.Value != "ParticleEmission" ? stage : stage with { ChildGraph = stage.ChildGraph! with {
                    Nodes = stage.ChildGraph.Nodes.Select(item => item.Kind.Value != kind ? item : item with { Parameters =
                        [.. item.Parameters!.Where(entry => entry.Id != parameter), FinishFixtures.Parameter(parameter, value is string ? "string" : "float", value)] }).ToArray() } }).ToArray() } }).ToArray()
        };
    }

    // The documented way to end an effect properly: launch, a loop without an end, the game's signal, a burst, the end.
    private static void SignalEnding(string library)
    {
        Launched(library);
        var graph = FinishFixtures.EndedBySignal();
        GraphValidator.ValidateDocument(graph);
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        session.Advance(0);
        for (var frame = 1; frame <= 300; frame++) session.Advance(frame / 60.0, 1 / 60.0);
        Require(session.RootVisible && session.ActiveCount == 1 && !session.ReadFinishState().Finishing, "The loop plays on until the signal.");
        session.SendSignal(graph.Nodes.Single(node => node.Kind.Value == "InputSignal").Id);
        session.Advance(301 / 60.0, 1 / 60.0);
        Require(session.RootVisible && session.ActiveCount == 1, "The loop is gone and the explosion plays.");
        var end = EndOf(session, 301 / 60.0, 10);
        Require(Math.Abs(end - 5 - FinishFixtures.AutoLife) < 0.02 && session.GameIoEvents.Select(item => item.PortName).SequenceEqual(["finished"]),
            $"The effect ends by itself when the explosion is over (at {end}).");

        // With End automatically when idle off, the game calls Finish right after the signal.
        using var manual = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph with { AutoDestroyWhenIdle = false }), library);
        manual.Advance(0);
        for (var frame = 1; frame <= 120; frame++) manual.Advance(frame / 60.0, 1 / 60.0);
        manual.SendSignal(graph.Nodes.Single(node => node.Kind.Value == "InputSignal").Id);
        manual.Finish(-1);
        end = EndOf(manual, 2, 10);
        Require(Math.Abs(end - 2 - FinishFixtures.AutoLife) < 0.02 && manual.GameIoEvents.Select(item => item.PortName).SequenceEqual(["finished"]),
            $"Finish right after the signal lets the explosion play (until {end}).");
    }

    // The same with the flight started by the launch's own end (Destroy): alive and listening until the signal.
    private static void Launched(string library)
    {
        var graph = FinishFixtures.LaunchedLoop();
        GraphValidator.ValidateDocument(graph);
        var hit = graph.Nodes.Single(node => node.Kind.Value == "InputSignal").Id;
        foreach (var at in new[] { 10, 120 }) // during the launch, and during the flight
        {
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
            session.Advance(0);
            for (var frame = 1; frame <= at; frame++)
            {
                session.Advance(frame / 60.0, 1 / 60.0);
                Require(session.RootVisible && session.ActiveCount == 1 && !session.ReadFinishState().Finishing, $"The effect goes on until the signal (frame {frame}).");
            }
            session.SendSignal(hit);
            if (at == 10) // no flight to end yet: it starts after the launch, and the next signal ends it
            {
                for (var frame = at + 1; frame <= 120; frame++) session.Advance(frame / 60.0, 1 / 60.0);
                Require(session.RootVisible && session.ActiveCount == 1 && !session.ReadFinishState().Finishing, "The flight plays on.");
                session.SendSignal(hit);
            }
            var end = EndOf(session, 2, 10);
            Require(Math.Abs(end - 2 - FinishFixtures.AutoLife) < 0.02 && session.GameIoEvents.Select(item => item.PortName).SequenceEqual(["finished"]),
                $"The explosion plays and the effect ends by itself (at {end}).");
        }
    }

    // The CPU evaluator follows the state it is given; the GPU Render Graph reads uniform 66 only where it is wired.
    private static void RenderGraphs(string path)
    {
        var library = NativeLibrary.Load(path);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var compiled = RenderGraphCompilation.Compile(FinishFixtures.Faded(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind));
            var alpha = compiled.Outputs.Single(output => output.Id == "color").Offset + 3;
            Require(Export<GraphCreate>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, "The Finish State Render Graph loads.");
            try
            {
                var output = new double[compiled.Stride];
                double Alpha()
                {
                    Require(Export<GraphEvaluate>("libera_render_graph_evaluate")(graph, new byte[160], 1, IntPtr.Zero, 0, output) == 0, "The Render Graph evaluates.");
                    return output[alpha];
                }
                Require(Alpha() == 1, "Without a state the graph reads: not finishing.");
                Require(Export<GraphFinish>("libera_render_graph_set_finish_state")(graph, [1, 0.5, 0.25]) == 0 && Math.Abs(Alpha() - 0.75) < 1e-7, "The graph follows Progress.");
            }
            finally { Export<GraphDestroy>("libera_render_graph_destroy")(graph); }
        }
        finally { NativeLibrary.Free(library); }
        var gpu = GpuRenderGraph.Compile(FinishFixtures.Faded(GpuRenderGraph.SpriteRendererKind), new GpuEditorState());
        Require(ReadsProgress(gpu.Base64), "The GPU Render Graph reads render uniform 66.");
    }

    private static bool ReadsProgress(string packet) => Converter.Gpu.GpuPacketReader.Instructions(Convert.FromBase64String(packet)).Any(item =>
        item.Opcode == Converter.Gpu.GpuInstructionOpcode.ReadUniform && item.Aux == (uint)Converter.Gpu.GpuUniformSlot.FinishProgress);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphFinish(IntPtr graph, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }

    // The longest lifetime of every bundled sample with GPU work at its root.
    private static void Samples()
    {
        var folder = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
        var bounded = 0;
        var unbounded = new List<string>();
        foreach (var path in Directory.GetFiles(folder, "*.lfxproj").Order(StringComparer.Ordinal))
        {
            using var stream = new MemoryStream(File.ReadAllBytes(path));
            var graph = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
            SpawnableGroupPackage package;
            try { package = SpawnableGroupPackage.Compile(graph); }
            catch (Exception error) { Console.WriteLine($"{Path.GetFileNameWithoutExtension(path)}: does not compile: {error.Message}"); continue; }
            if (package.RootGpuLifetime is not { } life) continue;
            var names = life.Known ? "" : ", without a bound: " + string.Join(", ", (GpuRootLifetime.Of(graph)?.Unbounded ?? []).Select(item => item.Name + (item.Fluid ? " (fluid)" : "")));
            Console.WriteLine($"{Path.GetFileNameWithoutExtension(path)}: {life.Seconds:0.###} s{names}");
            if (life.Known) bounded++; else unbounded.Add(Path.GetFileNameWithoutExtension(path));
        }
        Console.WriteLine($"Samples with GPU work at the root: {bounded} bounded, {unbounded.Count} not.");
    }
}
