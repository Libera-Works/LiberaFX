using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

// The time and determinism contract (docs/site/time-and-determinism.md): same package, same inputs and the same
// (time, delta) steps give the same result bit for bit; a replay from zero with the same steps reproduces a frame;
// time never goes backwards inside one play.
internal static class TimeContractTests
{
    public static void Run()
    {
        using var native = new Native();
        var fountain = ParticleSamples.Create("CpuFountain");
        var steps = Enumerable.Range(1, 120).Select(frame => (frame / 60.0, 1 / 60.0)).ToArray();
        var first = native.Run(fountain, steps, out _);
        Require(first[^1].Count > 10, "The fountain spawns particles.");
        var second = native.Run(fountain, steps, out _);
        for (var frame = 0; frame < first.Count; frame++)
            Require(Same(first[frame], second[frame]), $"Two plays with the same steps agree bit for bit (frame {frame + 1}).");
        // A seek replays from zero: replaying the first 45 steps reproduces frame 45 exactly.
        var replay = native.Run(fountain, steps.Take(45).ToArray(), out _);
        Require(Same(replay[^1], first[44]), "A replay from zero with the same steps reproduces the frame.");
        // Uneven frames (a hitch) still play; the contract only promises equality for equal steps.
        var hitched = steps.Where((_, index) => index % 7 != 3).ToArray();
        var uneven = native.Run(fountain, hitched, out _);
        Require(uneven[^1].Values.All(position => position.All(double.IsFinite)), "Uneven steps stay finite.");
        // Time is monotonic inside one play.
        native.Run(fountain, [(1.0, 1 / 60.0), (0.5, 1 / 60.0)], out var backwards);
        Require(backwards != 0, "An advance that goes back in time is refused.");
        Console.WriteLine("Time and determinism contract passed.");
    }

    private static bool Same(Dictionary<ulong, double[]> a, Dictionary<ulong, double[]> b) =>
        a.Count == b.Count && a.All(pair => b.TryGetValue(pair.Key, out var other) &&
            pair.Value.Select(BitConverter.DoubleToInt64Bits).SequenceEqual(other.Select(BitConverter.DoubleToInt64Bits)));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        /// <summary>Plays the steps and returns each frame's particle positions by id; lastStatus is the last advance result.</summary>
        public List<Dictionary<ulong, double[]>> Run(GraphSnapshot graph, (double Time, double Delta)[] steps, out int lastStatus)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            var id = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            var result = new List<Dictionary<ulong, double[]>>();
            lastStatus = 0;
            try
            {
                Check(advance(host, 0, 0), "first advance");
                foreach (var (time, delta) in steps)
                {
                    lastStatus = advance(host, time, delta);
                    if (lastStatus != 0) break;
                    Check(count(host, id, out var alive), "count");
                    var positions = new Dictionary<ulong, double[]>();
                    for (uint index = 0; index < alive; index++)
                    {
                        Check(particle(host, id, index, memory), "particle");
                        positions[(ulong)Marshal.ReadInt64(memory)] = Enumerable.Range(0, 3)
                            .Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                    }
                    result.Add(positions);
                }
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host), "release"); }
            return result;
        }

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step) => Require(status == 0, $"Native operation {step} failed: {status}");
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    }
}
