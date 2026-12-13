using System.Numerics;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

// #167 Collision without a Field, on the native runtime: the CpuCollideSparks sparks stay above the ground and out of
// the crate and come to rest; CpuCollideRain drops never pass the roof or the ground, and their ground Hits spawn
// splash droplets through Event Points; both are deterministic. GpuCollideDebris compiles to existing opcodes only.
internal static class CollideShapeTests
{
    public static void Run()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size * 1024);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");

            // Frames 0..last at 60 Hz; per frame and per system name the particles by id (position, velocity).
            List<Dictionary<string, Dictionary<ulong, (Vector3 Position, Vector3 Velocity)>>> Play(string sample, int last)
            {
                var graph = ParticleSamples.Create(sample);
                GraphValidator.ValidateDocument(graph);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                try
                {
                    var systems = graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).ToArray();
                    var frames = new List<Dictionary<string, Dictionary<ulong, (Vector3, Vector3)>>>();
                    for (var frame = 0; frame <= last; ++frame)
                    {
                        Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                        var bySystem = new Dictionary<string, Dictionary<ulong, (Vector3, Vector3)>>(StringComparer.Ordinal);
                        foreach (var system in systems)
                        {
                            var key = system.Id.ToByteArray(true);
                            Check(count(host, key, out var alive));
                            var particles = new Dictionary<ulong, (Vector3, Vector3)>();
                            for (var index = 0u; index < alive; ++index)
                            {
                                Check(particle(host, key, index, memory));
                                var id = (ulong)Marshal.ReadInt64(memory);
                                var position = new Vector3((float)CpuParticleSnapshotLayout.Lane(memory, 0),
                                    (float)CpuParticleSnapshotLayout.Lane(memory, 1), (float)CpuParticleSnapshotLayout.Lane(memory, 2));
                                // The snapshot has no velocity: the step's displacement × 60 stands in for it.
                                var velocity = frames.Count > 0 && frames[^1].TryGetValue(system.Name, out var previous) &&
                                    previous.TryGetValue(id, out var before) ? (position - before.Item1) * 60 : Vector3.Zero;
                                particles[id] = (position, velocity);
                            }
                            bySystem[system.Name] = particles;
                        }
                        frames.Add(bySystem);
                    }
                    return frames;
                }
                finally { Check(release(host)); }
            }

            // 1. Sparks: radius 0.02 above the ground, never inside the crate, and resting on the ground by 2.5 s.
            var sparks = Play("CpuCollideSparks", 150);
            var all = sparks.SelectMany(frame => frame["Sparks"].Values).ToArray();
            Require(all.Length > 1000, $"Sparks played ({all.Length} particle frames).");
            var lowest = all.Min(item => item.Position.Y);
            Require(lowest >= 0.02f - 1e-4f, $"No spark goes below the ground (lowest {lowest:F4} m).");
            var crateMin = new Vector3(0.9f, 0f, -0.3f);
            var crateMax = new Vector3(1.5f, 0.6f, 0.3f);
            var inCrate = all.Count(item => Vector3.Clamp(item.Position, crateMin, crateMax) == item.Position);
            Require(inCrate == 0, $"No spark is inside the crate ({inCrate}).");
            var resting = sparks[^1]["Sparks"].Values.Count(item => item.Position.Y < 0.05f && MathF.Abs(item.Velocity.Y) < 0.5f);
            Require(resting > sparks[^1]["Sparks"].Count / 2, $"Most sparks rest on the ground by 2.5 s ({resting} of {sparks[^1]["Sparks"].Count}).");
            Console.WriteLine($"  CpuCollideSparks: lowest {lowest:F4} m, {resting} of {sparks[^1]["Sparks"].Count} resting");

            // 2. Rain: through neither the roof nor the ground; ground Hits spawn splashes one frame later.
            var rain = Play("CpuCollideRain", 240);
            var drops = rain.SelectMany(frame => frame["Rain"].Values).ToArray();
            Require(drops.Min(item => item.Position.Y) >= -1e-4f, "No drop goes below the ground.");
            var inRoof = drops.Count(item => MathF.Abs(item.Position.X) < 1.2f && MathF.Abs(item.Position.Z) < 1.2f &&
                MathF.Abs(item.Position.Y - 2f) < 0.25f);
            Require(inRoof == 0, $"No drop is inside the roof ({inRoof}).");
            var under = drops.Count(item => MathF.Abs(item.Position.X) < 1.1f && MathF.Abs(item.Position.Z) < 1.1f && item.Position.Y < 1.7f);
            Require(under == 0, $"The roof keeps the rain off the ground under it ({under} drop frames under it).");
            var splashes = rain.Sum(frame => frame["Splash"].Count);
            Require(splashes > 100, $"Ground hits spawn splash droplets ({splashes} particle frames).");
            var again = Play("CpuCollideRain", 240);
            Require(again[^1]["Splash"].Count == rain[^1]["Splash"].Count &&
                again[^1]["Splash"].All(item => rain[^1]["Splash"].TryGetValue(item.Key, out var other) && other == item.Value),
                "Collision and its events are deterministic.");
            Console.WriteLine($"  CpuCollideRain: {splashes} splash particle frames, none under the roof");

            // 3. GPU: Collide Shape leaves only existing opcodes.
            var gpu = ParticleSamples.Create("GpuCollideDebris").Nodes.Single(node => node.Kind.Value == "GpuParticle");
            var state = GpuParticleEditorService.ReadState(gpu)!;
            var compiled = LiberaGpu.Core.GpuCompiler.Compile(state.Program);
            Require(compiled.RegisterKernels.All(kernel => kernel.Instructions.All(instruction => (uint)instruction.Opcode < 60u)) &&
                state.Program.Kernels.Any(kernel => kernel.Nodes.Count(node => node.Op == LiberaGpu.Core.GpuOp.CollideShape) == 4),
                "GpuCollideDebris collides with existing opcodes only.");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            NativeLibrary.Free(library);
        }
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
