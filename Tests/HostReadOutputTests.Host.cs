using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

internal static partial class HostReadOutputTests
{
    /// <summary>Plays a package a few frames on the native host and reads what it feeds the engines.</summary>
    private sealed class Host : IDisposable
    {
        private readonly nint _library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        private readonly nint _memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);

        private T Export<T>(string name) where T : Delegate =>
            Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, "libera_spawnable_host_" + name));

        public void Play(SpawnableGroupPackage package, string name, Action<Playing> verify, Guid watched)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            var result = Export<Create>("create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host);
            Require(result == 0, $"{name}: the host does not start ({result}).");
            try
            {
                var playing = new Playing(this, host);
                for (var frame = 0; frame < 8; ++frame)
                {
                    result = Export<Advance>("advance")(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0);
                    Require(result == 0, $"{name}: the effect stops at frame {frame} ({result}).");
                    if (frame == 0) playing.Begin(watched);
                }
                verify(playing);
            }
            finally { Export<Release>("release")(host); }
        }

        public sealed class Playing(Host owner, ulong host)
        {
            private readonly Dictionary<Guid, double[]> _first = [];
            private readonly Dictionary<Guid, ulong> _instances = [];

            public void Begin(Guid watched)
            {
                _first[watched] = Root(watched);
                while (owner.Export<NextEvent>("next_event")(host, out var item, out var has) == 0 && has != 0)
                    if (item.Instance != 0) _instances.TryAdd(new Guid(item.Container, true), item.Instance);
            }

            public double[] First(Guid id) => _first[id];
            public ulong Instance(Guid group) => _instances[group];
            public double[] Root(Guid id) =>
                Read(owner.Export<RootValue>("root_value")(host, id.ToByteArray(true), out var value), value, id);
            public double[] Child(Guid group, ulong instance, Guid id) =>
                Read(owner.Export<ChildValue>("child_value")(host, group.ToByteArray(true), instance, id.ToByteArray(true), out var value), value, id);

            public (double[] Color, double[] Size) Particle(Guid system, (Guid Group, ulong Instance)? scope)
            {
                var id = system.ToByteArray(true);
                var result = scope is { } at
                    ? owner.Export<ScopedParticle>("scoped_cpu_particle_at")(host, at.Group.ToByteArray(true), at.Instance, id, 0, owner._memory)
                    : owner.Export<RootParticle>("cpu_particle_at")(host, id, 0, owner._memory);
                Require(result == 0, $"The comparing particle does not live ({result}).");
                double[] Lanes(int first, int count) => Enumerable.Range(first, count)
                    .Select(lane => (double)CpuParticleSnapshotLayout.Lane(owner._memory, lane)).ToArray();
                return (Lanes(3, 4), Lanes(7, 2));
            }

            private static double[] Read(int result, Value value, Guid id)
            {
                Require(result == 0, $"The host has no value for node {id} ({result}).");
                return new[] { value.X, value.Y, value.Z, value.W }[..(int)value.ComponentCount];
            }
        }

        public void Dispose()
        {
            Marshal.FreeHGlobal(_memory);
            NativeLibrary.Free(_library);
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct Value { public double X, Y, Z, W; public uint ComponentCount, Reserved; }
        [StructLayout(LayoutKind.Sequential)]
        private struct HostEvent
        {
            public uint Kind, Reserved;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
            public ulong Instance;
            public double Time;
            public ulong Seed;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
            public ulong Parent;
        }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, out HostEvent item, out uint has);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootValue(ulong host, byte[] id, out Value value);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ChildValue(ulong host, byte[] container, ulong instance, byte[] id, out Value value);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootParticle(ulong host, byte[] id, uint index, nint output);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedParticle(ulong host, byte[] container, ulong instance, byte[] id, uint index, nint output);
    }
}
