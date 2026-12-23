using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

// #165 (docs/design/bones.md): bones fill an External Points slot through the C interface, and the fixture that the engines
// play. It is the BulletHell sample as it is: particle n follows point n of the slot "Bullets".
internal static partial class PointSetCompilationTests
{
    public static void WriteBoneSlotFixture(string directory)
    {
        var graph = ParticleSamples.Create(ParticleSamples.BulletHellName);
        File.WriteAllBytes(Path.Combine(directory, "bone-slot.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, "bone-slot.system.txt"),
            graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
    }

    private static void BoneSlots(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var setBones = Export<SetBones>("libera_spawnable_host_set_point_set_bones");
        var setPose = Export<SetBonePose>("libera_spawnable_host_set_point_set_bone_pose");
        var graph = ParticleSamples.Create(ParticleSamples.BulletHellName);
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var names = System.Text.Encoding.UTF8.GetBytes("root\0hand_l\0hand_r\0");
            var bones = new uint[256];
            var message = new byte[256];
            Check(setBones(host, "Bullets", "hand_r, tail, hand_l", names, (uint)names.Length, bones, out var points, message, (uint)message.Length));
            Require(points == 3 && bones[0] == 2 && bones[1] == uint.MaxValue && bones[2] == 1, "A list makes its points in its own order.");
            var said = System.Text.Encoding.UTF8.GetString(message, 0, Array.IndexOf(message, (byte)0));
            Require(said.Contains("'tail' was not found"), "The missing bone is named: " + said);
            // A short buffer cuts the message and still ends it.
            var small = new byte[8];
            Check(setBones(host, "Bullets", "hand_r, wing, hand_l", names, (uint)names.Length, bones, out points, small, (uint)small.Length));
            Require(points == 3 && small[7] == 0 && small[6] != 0, "A long message is cut to the buffer.");
            var matrices = new float[3 * 12];
            for (var point = 0; point < 3; ++point)
            {
                matrices[point * 12] = matrices[point * 12 + 5] = matrices[point * 12 + 10] = 1;
                matrices[point * 12 + 3] = point + 1;
                matrices[point * 12 + 7] = 5;
            }
            Require(setPose(host, "Bullets", matrices, 2) != 0, "A pose has one matrix a point.");
            Check(setPose(host, "Bullets", matrices, 3));
            Check(advance(host, 0, 0));
            var places = new[] { (1d, 5d), (0d, 0d), (3d, 5d) };
            for (uint index = 0; index < 3; ++index)
            {
                Check(particle(host, system, index, memory));
                Require(Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 0) - places[index].Item1) < 1e-5 &&
                        Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 1) - places[index].Item2) < 1e-5,
                    $"Particle {index} follows its bone.");
            }
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBones(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string list, byte[] names, uint namesBytes, uint[] bones, out uint count, byte[] message, uint messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBonePose(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot,
        float[] matrices, uint count);
}
