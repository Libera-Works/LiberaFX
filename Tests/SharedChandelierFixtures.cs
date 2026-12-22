using System.Globalization;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #201 stage C + #203 stage C: the CpuSharedChandelier sample in the native effect world, and the fixtures the engine
// checks share (Unreal Libera.Runtime.SharedChandelier, Unity LiberaSharedChandelierVerification, Godot
// shared_chandelier_smoke). Three chandeliers publish their candles under one shared name; ONE effect spawns flames on
// all of them. --shared-chandelier-fixtures DIR writes shared-chandelier.lfxp and shared-chandelier.txt (the system id,
// the flame numbers and every chandelier and candle in Libera metres, Y up); each engine converts them to its own units
// and axes, publishes them with its Libera Point Source and expects the same flames within tolerance.
// --shared-chandelier runs the same scenario against the native library, plus the cross-effect order checks of #203:
// frame order does not change what effects read (frame-start snapshot), and a publish between frames reaches every
// effect at the next frame.
internal static class SharedChandelierFixtures
{
    internal sealed record Chandelier(string Name, double[] Position, double[][] Candles);

    // Libera metres, Y up. B is the one the checks remove.
    internal static readonly Chandelier[] Chandeliers =
    [
        new("A", [0, 2, 0], [[.5, 2, 0], [-.25, 2, .433], [-.25, 2, -.433]]),
        new("B", [3, 3, 1], [[3.4, 3, 1], [2.6, 3, 1]]),
        new("C", [-2, 2.5, 2], [[-2, 2.6, 2]])
    ];
    internal const string Removed = "B";
    // Positions within a flame's rise of its candle; the engines convert units, so a millimetre of slack.
    internal const double Tolerance = 1e-3;

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        File.WriteAllBytes(Path.Combine(directory, "shared-chandelier.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "shared-chandelier.txt"), Lines(graph));
        DependencyCheckFixtures.Write(directory); // #217
        SharedDirectionFixtures.Write(directory); // #367
        Console.WriteLine($"Shared chandelier fixtures written to {directory}.");
    }

    internal static IEnumerable<string> Lines(GraphSnapshot graph)
    {
        static string F(double value) => value.ToString("R", CultureInfo.InvariantCulture);
        yield return "system " + System(graph).ToString("D");
        yield return "name " + ParticleSamples.SharedChandelierPoints;
        yield return "id " + ParticleSamples.SharedChandelierId.ToString("D");
        yield return "rise " + F(ParticleSamples.SharedChandelierRise);
        yield return "life " + F(ParticleSamples.SharedChandelierLife);
        yield return "size " + F(ParticleSamples.SharedChandelierSize);
        yield return "tolerance " + F(Tolerance);
        yield return "remove " + Removed;
        foreach (var chandelier in Chandeliers)
        {
            yield return $"chandelier {chandelier.Name} {string.Join(' ', chandelier.Position.Select(F))}";
            foreach (var candle in chandelier.Candles) yield return $"candle {chandelier.Name} {string.Join(' ', candle.Select(F))}";
        }
    }

    internal static GraphSnapshot Graph()
    {
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = ParticleSamples.SharedNames(ParticleSamples.SharedChandelierName);
        try
        {
            var graph = ParticleSamples.Create(ParticleSamples.SharedChandelierName);
            GraphValidator.ValidateDocument(graph);
            return graph;
        }
        finally { SharedPointNames.Current = saved; }
    }

    internal static Guid System(GraphSnapshot graph) =>
        graph.Nodes.Single(node => node.Name == ParticleSamples.SharedChandelierSystem).Id;

    private readonly record struct Flame(double X, double Y, double Z, double Size);

    internal static void Run()
    {
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = ParticleSamples.SharedNames(ParticleSamples.SharedChandelierName);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            Run(library);
            SharedDirectionFixtures.Run(library); // #367
        }
        finally
        {
            SharedPointNames.Current = saved;
            NativeLibrary.Free(library);
        }
    }

    private static void Run(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var api = new Api(Export<Create>("libera_spawnable_host_create"), Export<Release>("libera_spawnable_host_release"),
            Export<Count>("libera_spawnable_host_cpu_particle_count"), Export<Particle>("libera_spawnable_host_cpu_particle_at"),
            Export<WorldCreate>("libera_effect_world_create"), Export<WorldAdvance>("libera_effect_world_advance"),
            Export<WorldRelease>("libera_effect_world_release"), Export<SetSharedPoints>("libera_effect_world_set_shared_points"),
            Export<RemovePublisher>("libera_effect_world_remove_shared_point_publisher"),
            Export<DanglingCount>("libera_effect_world_dangling_shared_reads"), Export<DanglingName>("libera_effect_world_dangling_shared_read"));
        var graph = Graph();
        var system = System(graph);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var candles = Chandeliers.SelectMany(item => item.Candles).ToArray();
        var removed = Chandeliers.Single(item => item.Name == Removed).Candles;

        // Two worlds, each with two instances of the effect; the second advances them in the other order.
        using var forward = new Scene(api, bytes, system, reversed: false);
        using var backward = new Scene(api, bytes, system, reversed: true);
        // #203 stage C: before any chandelier publishes, the effect's read dangles (the engines warn about it).
        forward.Advance();
        backward.Advance();
        Require(forward.Dangling().SequenceEqual([ParticleSamples.SharedChandelierPoints]), "An unpublished shared name the effect reads dangles.");
        foreach (var scene in new[] { forward, backward }) scene.PublishAll();
        for (var frame = 0; frame < 60; ++frame) { forward.Advance(); backward.Advance(); }
        Require(forward.Dangling().Length == 0, "A published name no longer dangles.");
        var flames = forward.Flames(0);
        Require(flames.Length > 0, "The effect spawns flames.");
        foreach (var flame in flames)
            Require(OnCandle(flame, candles, out _), $"Flame at ({flame.X}, {flame.Y}, {flame.Z}) sits on no candle.");
        Require(candles.All(candle => flames.Any(flame => Near(flame, candle))), "Every candle of every chandelier has a flame.");
        Require(flames.All(flame => Math.Abs(flame.Size - ParticleSamples.SharedChandelierSize) < 1e-6), "Published candles burn at full size (Alive 1).");
        Same(forward, backward, "after one second");

        // A publish between frames: C moves up 0.5 m. The new flames of BOTH instances start there (each effect read the
        // same frame-start points, whatever the order).
        var moved = Chandeliers.Single(item => item.Name == "C");
        foreach (var scene in new[] { forward, backward })
            scene.Publish(moved, [0, .5, 0]);
        // 4 flames a frame over 6 candles: C gets one in one of the next two frames.
        for (var frame = 0; frame < 2; ++frame) { forward.Advance(); backward.Advance(); }
        foreach (var instance in new[] { 0, 1 })
        {
            var born = forward.Flames(instance).Where(flame => InColumn(flame, moved)).ToArray();
            Require(born.Any(flame => Near(flame, [moved.Candles[0][0], moved.Candles[0][1] + .5, moved.Candles[0][2]])),
                $"Instance {instance}: the moved candle's new flame starts at its new place in the next frame.");
        }
        Same(forward, backward, "after the move");

        // B leaves: within the grace its candles read Alive 0, so their new flames have size 0.
        foreach (var scene in new[] { forward, backward }) scene.Remove(Chandeliers.Single(item => item.Name == Removed));
        for (var frame = 0; frame < 40; ++frame) { forward.Advance(); backward.Advance(); }
        flames = forward.Flames(0);
        var onRemoved = flames.Where(flame => removed.Any(candle => Near(flame, candle))).ToArray();
        Require(onRemoved.Length > 0 && onRemoved.All(flame => flame.Size < 1e-6), "A removed chandelier's candles read Alive 0 (size 0) during the grace.");
        Require(flames.Except(onRemoved).All(flame => Math.Abs(flame.Size - ParticleSamples.SharedChandelierSize) < 1e-6),
            "The other candles keep burning.");
        Same(forward, backward, "after the removal");
        // Past the grace (120 frames) the slots are gone: no flame starts there any more.
        for (var frame = 0; frame < 150; ++frame) { forward.Advance(); backward.Advance(); }
        Require(!forward.Flames(0).Any(flame => removed.Any(candle => Near(flame, candle))), "After the grace the removed candles are gone.");
        Same(forward, backward, "after the grace");
        Console.WriteLine($"PASS shared chandelier: one effect lights {candles.Length} candles of {Chandeliers.Length} chandeliers; " +
                          "frame order does not change what effects read; a publish reaches every effect at the next frame");
    }

    // A flame on a candle: same X and Z, at or above it by at most its rise over a life.
    private static bool OnCandle(Flame flame, double[][] candles, out double[] candle)
    {
        candle = candles.FirstOrDefault(item => Near(flame, item))!;
        return candle is not null;
    }

    private static bool Near(Flame flame, double[] candle) =>
        Math.Abs(flame.X - candle[0]) < Tolerance && Math.Abs(flame.Z - candle[2]) < Tolerance &&
        flame.Y > candle[1] - Tolerance && flame.Y < candle[1] + ParticleSamples.SharedChandelierRise * ParticleSamples.SharedChandelierLife + .05;

    // A flame above the moved chandelier's candle (old or new place).
    private static bool InColumn(Flame flame, Chandelier moved) =>
        Math.Abs(flame.X - moved.Candles[0][0]) < Tolerance && Math.Abs(flame.Z - moved.Candles[0][2]) < Tolerance;

    private static void Same(Scene left, Scene right, string when)
    {
        for (var instance = 0; instance < 2; ++instance)
        {
            var a = left.Flames(instance);
            var b = right.Flames(instance);
            Require(a.SequenceEqual(b), $"Instance {instance} {when}: advancing the effects in the other order changes the flames.");
        }
        Require(left.Flames(0).SequenceEqual(left.Flames(1)), $"Both instances read the same points {when}.");
    }

    private sealed record Api(Create Create, Release Release, Count Count, Particle Particle, WorldCreate WorldCreate,
        WorldAdvance WorldAdvance, WorldRelease WorldRelease, SetSharedPoints SetSharedPoints, RemovePublisher RemovePublisher,
        DanglingCount DanglingCount, DanglingName DanglingName);

    // One shared effect world with two instances of the effect at the world origin; chandeliers publish in Unreal units.
    private sealed class Scene : IDisposable
    {
        private readonly Api _api;
        private readonly ulong _world;
        private readonly ulong[] _hosts = new ulong[2];
        private readonly Guid _system;
        private readonly bool _reversed;
        private readonly nint _memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        private int _frame;
        private static readonly Basis Unreal = new() { AxisX = 2, AxisY = 3, AxisZ = 1, UnitsPerMetre = 100 };

        public Scene(Api api, byte[] bytes, Guid system, bool reversed)
        {
            _api = api;
            _system = system;
            _reversed = reversed;
            Check(api.WorldCreate(4, 0, out _world));
            for (var index = 0; index < _hosts.Length; ++index)
                Check(api.Create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out _hosts[index]));
        }

        public void PublishAll()
        {
            foreach (var chandelier in Chandeliers) Publish(chandelier, [0, 0, 0]);
        }

        public void Publish(Chandelier chandelier, double[] offset)
        {
            // Libera (x, y, z) metres → Unreal (z, x, y) centimetres.
            var positions = chandelier.Candles.SelectMany(candle => new[]
                { (candle[2] + offset[2]) * 100, (candle[0] + offset[0]) * 100, (candle[1] + offset[1]) * 100 }).ToArray();
            var ids = Enumerable.Range(0, chandelier.Candles.Length).Select(index => (ulong)index).ToArray();
            var basis = Unreal;
            Check(_api.SetSharedPoints(_world, Publisher(chandelier), ParticleSamples.SharedChandelierPoints, positions, ids,
                (uint)ids.Length, [], 0, [], ref basis));
        }

        public string[] Dangling()
        {
            Check(_api.DanglingCount(_world, out var count));
            var names = new string[count];
            var buffer = new byte[520];
            for (uint index = 0; index < count; ++index)
            {
                Check(_api.DanglingName(_world, index, buffer, (uint)buffer.Length, out var length));
                names[index] = global::System.Text.Encoding.UTF8.GetString(buffer, 0, (int)length);
            }
            return names;
        }

        public void Remove(Chandelier chandelier) => Check(_api.RemovePublisher(_world, Publisher(chandelier)));

        private static ulong Publisher(Chandelier chandelier) => 0x4c50000000000000UL + chandelier.Name[0];

        public void Advance()
        {
            var time = _frame++ / 60.0;
            var frames = (_reversed ? _hosts.Reverse() : _hosts).Select(host => new Frame { Host = host, Time = time, Delta = 1 / 60.0 }).ToArray();
            Check(_api.WorldAdvance(_world, frames, (uint)frames.Length, frames.Max(entry => entry.Delta)));
            foreach (var frame in frames) Check(frame.Result);
        }

        public Flame[] Flames(int instance)
        {
            var id = _system.ToByteArray(true);
            Check(_api.Count(_hosts[instance], id, out var alive));
            var flames = new Flame[alive];
            for (uint index = 0; index < alive; ++index)
            {
                Check(_api.Particle(_hosts[instance], id, index, _memory));
                flames[index] = new(CpuParticleSnapshotLayout.Lane(_memory, 0), CpuParticleSnapshotLayout.Lane(_memory, 1),
                    CpuParticleSnapshotLayout.Lane(_memory, 2), CpuParticleSnapshotLayout.Lane(_memory, 7));
            }
            return flames;
        }

        public void Dispose()
        {
            foreach (var host in _hosts) _api.Release(host);
            _api.WorldRelease(_world);
            Marshal.FreeHGlobal(_memory);
        }
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native shared chandelier operation failed: " + result);

    [StructLayout(LayoutKind.Sequential)] private struct Basis { public int AxisX, AxisY, AxisZ; public double UnitsPerMetre; }
    [StructLayout(LayoutKind.Sequential)] private struct Frame { public ulong Host; public double Time, Delta; public int Result; public uint Reserved; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldCreate(uint effects, ulong workerThreads, out ulong world); // #251: 0 = one thread
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldAdvance(ulong world, [In, Out] Frame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldRelease(ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSharedPoints(ulong world, ulong publisher,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] positions, ulong[] ids, uint count,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] attributes, uint attributeCount, float[] values,
        ref Basis basis);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RemovePublisher(ulong world, ulong publisher);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int DanglingCount(ulong world, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int DanglingName(ulong world, uint index, byte[] name, uint capacity, out uint length);
}
