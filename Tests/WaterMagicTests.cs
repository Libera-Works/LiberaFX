using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

/// <summary>#489 CpuWaterMagic: every seed turns the water another way, the owner gives place and size, and the game hears the burst.</summary>
internal static class WaterMagicTests
{
    [StructLayout(LayoutKind.Explicit, Size = 208)] private struct GameEvent { }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSeed(ulong host, uint seed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] rows);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextGameEvent(ulong host, out GameEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] system, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int At(ulong host, byte[] system, uint index, float[] snapshot);

    // Snapshot: the id takes numbers 0 and 1, then position 2-4, colour 5-8, size 9-10.
    private const int X = 2, Red = 5, Green = 6, Reach = 9;

    public static void Run()
    {
        var graph = ParticleSamples.Create(ParticleSamples.WaterMagicName);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var (system, time) in new[] { ("Bands", 1.5), ("Splash", 4.3) })
            {
                var (first, again) = (Play(library, graph, system, time, 7).Balls, Play(library, graph, system, time, 7).Balls);
                Require(first.Length > 0 && first.Length == again.Length && first.Zip(again).All(pair => pair.First.SequenceEqual(pair.Second)), $"{system}: the same seed gives the same water.");
                // The angle also comes from the node's id, which is new here in each run: two seeds may lie close together, six do not.
                Require(Enumerable.Range(20, 6).Max(seed => first.Zip(Play(library, graph, system, time, (uint)seed).Balls).Max(pair => Distance(pair.First, pair.Second, 1, 0))) > .3, $"{system}: another seed turns the water.");

                // Twice as large, 3 m to the right: every ball is where the owner puts it, and its look (red, green) stays.
                var large = Play(library, graph, system, time, 7, [2, 0, 0, 3, 0, 2, 0, 0, 0, 0, 2, 0]).Balls;
                Require(first.Zip(large).All(pair => Distance(pair.First, pair.Second, 2, 3) < .002 && Math.Abs(pair.First[Reach] * 2 - pair.Second[Reach]) < .001), $"{system}: place and size come from the owner.");
                Require(first.Zip(large).All(pair => Math.Abs(pair.First[Red] - pair.Second[Red]) < .001 && Math.Abs(pair.First[Green] - pair.Second[Green]) < .001), $"{system}: the look does not change with the size.");
            }
            var whole = Play(library, graph, "Splash", 12, 7);
            Require(whole.Signals is [var burst] && Math.Abs(burst - 3.95) < .05, $"WaterBurst comes once, at 3.95 s, not at {string.Join(", ", whole.Signals)}.");
            Require(whole.Balls.Length == 0, "No water is left after 12 seconds.");
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Water magic: the seed turns it, the owner places and sizes it, WaterBurst at 3.95 s.");
    }

    private static double Distance(float[] a, float[] b, double size, double right) =>
        Math.Sqrt(Math.Pow(a[X] * size + right - b[X], 2) + Math.Pow(a[X + 1] * size - b[X + 1], 2) + Math.Pow(a[X + 2] * size - b[X + 2], 2));

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, byte[] name, double[] value, uint count);

    /// <summary>The particles of one system after a time, each with its snapshot, and the times at which the game heard a signal.</summary>
    internal static (float[][] Balls, double[] Signals) Play(nint library, GraphSnapshot graph, string system, double until, uint seed, double[]? owner = null, (string Name, double Value)? property = null)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, "libera_spawnable_host_" + name));
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var id = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle" && node.Name == system).Id.ToByteArray(true);
        Check(Export<Create>("create")(package, (ulong)package.Length, 16, 4 << 20, 256, 10000, out var host));
        try
        {
            Check(Export<SetSeed>("set_seed")(host, seed));
            // The first matrix fixes the origin that the places are told from; the next one moves the owner away from it.
            Check(Export<SetOwner>("set_owner_matrix")(host, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]));
            if (owner is not null) Check(Export<SetOwner>("set_owner_matrix")(host, owner));
            if (property is { } set) Check(Export<SetProperty>("set_game_property")(host, System.Text.Encoding.UTF8.GetBytes(set.Name + "\0"), [set.Value], 1));
            var (advance, next, signals) = (Export<Advance>("advance"), Export<NextGameEvent>("next_game_io_event"), new List<double>());
            for (var frame = 0; frame / 60d <= until + 1e-9; frame++)
            {
                Check(advance(host, frame / 60d, frame == 0 ? 0 : 1 / 60d));
                for (Check(next(host, out _, out var has)); has != 0; Check(next(host, out _, out has))) signals.Add(frame / 60d);
            }
            Check(Export<Count>("cpu_particle_count")(host, id, out var count));
            var balls = new float[count][];
            for (uint index = 0; index < count; index++) Check(Export<At>("cpu_particle_at")(host, id, index, balls[index] = new float[12]));
            return (balls, [.. signals]);
        }
        finally { Export<Release>("release")(host); }
    }

    private static void Check(int result) => Require(result == 0, $"The native library answered {result}.");
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException("Water magic: " + message); }
}
