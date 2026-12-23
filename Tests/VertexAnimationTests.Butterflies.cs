using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// The movement of the sample CpuButterflies, run in the native library: smooth ways, and a group that stays spread.
internal static partial class VertexAnimationTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FlightCreate(byte[] package, ulong size, uint instances, ulong bytes, uint commands, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FlightAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FlightCount(ulong host, byte[] particle, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FlightAt(ulong host, byte[] particle, uint index, nint snapshot);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FlightRelease(ulong host);

    // [frame][butterfly] places, 60 frames a second.
    internal static (double X, double Y, double Z)[][] Flights(GraphSnapshot graph, int seconds)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        void Native(int result) => Require(result == 0, "Native operation failed: " + result);
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Native(Export<FlightCreate>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var (advance, count, read) = (Export<FlightAdvance>("libera_spawnable_host_advance"), Export<FlightCount>("libera_spawnable_host_cpu_particle_count"), Export<FlightAt>("libera_spawnable_host_cpu_particle_at"));
            var id = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
            return [.. Enumerable.Range(0, seconds * 60).Select(frame =>
            {
                Native(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                Native(count(host, id, out var all));
                Require(all == ParticleSamples.Butterflies, $"{all} butterflies in frame {frame}");
                return Enumerable.Range(0, (int)all).Select(index =>
                {
                    Native(read(host, id, (uint)index, memory));
                    return (Id: Marshal.ReadInt64(memory), Place: (CpuParticleSnapshotLayout.Lane(memory, 0), CpuParticleSnapshotLayout.Lane(memory, 1), CpuParticleSnapshotLayout.Lane(memory, 2)));
                }).OrderBy(one => one.Id).Select(one => one.Place).ToArray();
            })];
        }
        finally { Marshal.FreeHGlobal(memory); Native(Export<FlightRelease>("libera_spawnable_host_release")(host)); NativeLibrary.Free(library); }
    }

    // Seen from 2.1 m in front of the sample, half the height of the picture is 1: how wide the group is, and how many fly to its middle at once.
    private static void ButterflyFlights()
    {
        var sample = ParticleSamples.Create(ParticleSamples.ButterfliesName);
        var frames = Flights(sample, 40);
        double Far((double X, double Y, double Z) a, (double X, double Y, double Z) b) => Math.Sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
        var fastest = Enumerable.Range(2, frames.Length - 2).Max(frame => frames[frame].Zip(frames[frame - 1], Far).Max()) * 60;
        Require(fastest is > 1 and < 3.6, $"no butterfly jumps: the fastest flies {fastest:0.00} m/s");
        var (sin, cos) = Math.SinCos(Math.Atan2(.18, 2.1));
        (double X, double Y) Seen((double X, double Y, double Z) place)
        {
            var (up, away) = (place.Y - 1.3, 2.1 - place.Z);
            var depth = Math.Max(.05, away * cos - up * sin) * Math.Tan(Math.PI / 8);
            return (place.X / depth, (up * cos + away * sin) / depth);
        }
        var seen = frames.Select(all => all.Select(Seen).ToArray()).ToArray();
        var middle = seen.Select(all => (X: all.Average(one => one.X), Y: all.Average(one => one.Y))).ToArray();
        var narrowest = seen.Zip(middle, (all, center) => Math.Sqrt(all.Average(one => (one.X - center.X) * (one.X - center.X)))).Min();
        double Away(int frame, int one) => double.Hypot(seen[frame][one].X - middle[frame].X, seen[frame][one].Y - middle[frame].Y);
        var most = Enumerable.Range(30, frames.Length - 30).Max(frame => Enumerable.Range(0, ParticleSamples.Butterflies).Count(one => Away(frame, one) - Away(frame - 30, one) < -.06));
        Console.WriteLine($"Butterflies: at most {fastest:0.00} m/s; the group is at least {narrowest:0.00} wide; at most {most} of {ParticleSamples.Butterflies} fly to its middle at once.");
        Require(narrowest >= .75 && most <= 8, $"the group stays spread: {narrowest:0.00} wide, {most} fly to its middle at once");
    }
}
