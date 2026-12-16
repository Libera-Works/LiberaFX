using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

// #147 fixed-step simulation (docs/design/time-determinism.md, "Fixed step"): an effect that chose a fixed step gives
// the same simulation, bit for bit, at 30, 60 and 144 fps for the same total time; the setting is validated, saved
// in the package (header flag 2) and off by default.
internal static class FixedStepTests
{
    public static void Run()
    {
        Settings();
        Binary();
        Simulation();
        Console.WriteLine("Fixed step passed.");
    }

    private static void Settings()
    {
        foreach (var rate in new[] { 0, 30, 60, 120 }) FixedStepSettings.Validate(rate, FixedStepSettings.DefaultMaxSteps);
        foreach (var (rate, steps) in new[] { (45, 4), (-30, 4), (240, 4), (60, 0), (60, 17) })
            Require(Throws(() => FixedStepSettings.Validate(rate, steps)), $"Fixed step {rate} Hz / {steps} steps is refused.");
        var graph = ParticleSamples.Create("CpuFountain");
        Require(graph.FixedStepRate == 0 && graph.FixedStepMaxSteps == FixedStepSettings.DefaultMaxSteps, "Fixed step is off by default.");
        Require(!GraphSnapshot.ContentEquals(graph, graph with { FixedStepRate = 60 }), "The fixed step is part of the document content.");
        Require(!GraphSnapshot.EquivalentIgnoringIds(graph, graph with { FixedStepMaxSteps = 8 }), "Max steps is part of the document content.");
    }

    private static void Binary()
    {
        var graph = ParticleSamples.Create("CpuFountain");
        var off = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        // Off writes no block, whatever max steps says, so packages without a fixed step are unchanged.
        var offOtherMax = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with { FixedStepMaxSteps = 9 }));
        Require(off.AsSpan(24).SequenceEqual(offOtherMax.AsSpan(24)) && (BitConverter.ToUInt32(off, 20) & 2) == 0,
            "A package without a fixed step has no fixed-step block.");
        var on = SpawnableGroupPackage.Compile(graph with { FixedStepRate = 120, FixedStepMaxSteps = 6 });
        Require(on.FixedStepRate == 120 && on.FixedStepMaxSteps == 6, "Compile keeps the root's fixed step.");
        var bytes = SpawnableGroupPackageBinary.Serialize(on);
        Require((BitConverter.ToUInt32(bytes, 20) & 2) != 0 && bytes.Length == off.Length + 3, "The fixed step sets header flag 2 and adds 3 bytes.");
        var read = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(read.FixedStepRate == 120 && read.FixedStepMaxSteps == 6, "The fixed step round-trips through the package.");
        var bad = SpawnableGroupPackageBinary.Serialize(on with { CostWeight = 0 }); // the block closes it (#251)
        bad[^3] = 45; // rate 45 Hz
        Require(Throws(() => SpawnableGroupPackageBinary.Deserialize(bad)), "A package with an unknown rate is refused.");
    }

    private static void Simulation()
    {
        using var native = new Native();
        var fountain = ParticleSamples.Create("CpuFountain");
        var fixed60 = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fountain with { FixedStepRate = 60 }));
        var free = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fountain));
        var id = fountain.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
        var results = new Dictionary<int, Dictionary<ulong, float[]>>();
        foreach (var fps in new[] { 30, 60, 144 })
        {
            // Frame times as an engine would pass them: n / fps, ending on exactly 2 s.
            var frames = Enumerable.Range(1, 2 * fps).Select(frame => ((double)frame / fps, 1.0 / fps)).ToArray();
            results[fps] = native.Run(fixed60, id, frames, out var snapshot, out var status);
            Require(status == 0, $"The fixed-step fountain plays at {fps} fps.");
            Require(snapshot.EffectTime == 2.0 && snapshot.RealTime == 2.0, $"At {fps} fps the simulation reaches 2 s and real time is the engine's ({snapshot.EffectTime}, {snapshot.RealTime}).");
        }
        Require(results[60].Count > 10, "The fountain spawns particles.");
        Require(Same(results[30], results[60]) && Same(results[144], results[60]), "30, 60 and 144 fps give the same particles bit for bit.");
        var free30 = native.Run(free, id, Enumerable.Range(1, 60).Select(frame => (frame / 30.0, 1 / 30.0)).ToArray(), out _, out _);
        var free144 = native.Run(free, id, Enumerable.Range(1, 288).Select(frame => (frame / 144.0, 1 / 144.0)).ToArray(), out _, out _);
        Require(!Same(free30, free144), "Without a fixed step the frame rate changes the result (the test can tell them apart).");
        // A 1 s hitch needs 60 steps; the default cap of 4 runs 4 and drops the rest.
        native.Run(fixed60, id, [(1.0, 1.0)], out var hitch, out var hitchStatus);
        Require(hitchStatus == 0 && hitch.EffectTime == 4 / 60.0, $"A long frame runs at most the max steps ({hitch.EffectTime}).");
    }

    private static bool Same(Dictionary<ulong, float[]> a, Dictionary<ulong, float[]> b) =>
        a.Count == b.Count && a.All(pair => b.TryGetValue(pair.Key, out var other) &&
            pair.Value.Select(BitConverter.SingleToInt32Bits).SequenceEqual(other.Select(BitConverter.SingleToInt32Bits)));

    private static bool Throws(Action action)
    {
        try { action(); return false; }
        catch (InvalidDataException) { return true; }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct TimeSnapshot
    {
        public double RealTime, EffectTime, RealDelta, EffectDelta, TimeScale;
    }

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        /// <summary>Starts at time 0, plays the frames and returns the final particle positions by id.</summary>
        public Dictionary<ulong, float[]> Run(byte[] package, byte[] system, (double Time, double Delta)[] frames,
            out TimeSnapshot snapshot, out int status)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var time = Export<Time>("libera_spawnable_host_time_snapshot");
            var interpolate = Export<SetInterpolation>("libera_spawnable_host_set_render_interpolation");
            Check(create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            // #250: read the simulation itself, not the drawn mix between the last two steps.
            Check(interpolate(host, 0), "render interpolation off");
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            var positions = new Dictionary<ulong, float[]>();
            try
            {
                Check(advance(host, 0, 0), "first advance");
                status = 0;
                foreach (var (at, delta) in frames)
                    if ((status = advance(host, at, delta)) != 0) break;
                Check(time(host, out snapshot), "time snapshot");
                Check(count(host, system, out var alive), "count");
                for (uint index = 0; index < alive; index++)
                {
                    Check(particle(host, system, index, memory), "particle");
                    positions[(ulong)Marshal.ReadInt64(memory)] = Enumerable.Range(0, 3)
                        .Select(lane => (float)CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                }
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host), "release"); }
            return positions;
        }

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step) => Require(status == 0, $"Native operation {step} failed: {status}");
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Time(ulong host, out TimeSnapshot snapshot);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetInterpolation(ulong host, int on);
    }
}
