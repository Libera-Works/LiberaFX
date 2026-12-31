using LiberaFx.Converter.Gpu;
using System.Numerics;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;

// #167 Collision without a Field, on the native runtime: the CpuCollideSparks sparks stay above the ground and out of
// the crate and come to rest; CpuCollideRain drops never pass the roof or the ground, and their ground Hits spawn
// splash droplets through Event Points; both are deterministic. GpuCollideDebris compiles to existing opcodes only.
// #175 CpuCollideSceneDepth: through an EffectWorld given a synthetic depth image (a floor at y = 0 seen from 10 m
// straight above), the sparks stay on the floor; without the image they fall through it.
internal static partial class CollideShapeTests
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

            // The sizes of the last play, by frame and particle.
            var sizes = new Dictionary<(int Frame, ulong Id), Vector2>();
            // Frames 0..last at 60 Hz; per frame and per system name the particles by id (position, velocity).
            List<Dictionary<string, Dictionary<ulong, (Vector3 Position, Vector3 Velocity)>>> PlayGraph(GraphSnapshot graph, int last)
            {
                sizes.Clear();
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
                                sizes[(frame, id)] = new((float)CpuParticleSnapshotLayout.Lane(memory, 7), (float)CpuParticleSnapshotLayout.Lane(memory, 8));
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
            var sparks = PlayGraph(CollideFixtures.Sparks(), 150);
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

            VerifyRadiusFromSize(graph => (PlayGraph(graph, 150).Select(frame => frame["Sparks"]).ToList(), sizes));
            VerifyMeshWidth(library);

            // 2. Rain: through neither the roof nor the ground; ground Hits spawn splashes one frame later.
            var rain = PlayGraph(CollideFixtures.Rain(), 240);
            var drops = rain.SelectMany(frame => frame["Rain"].Values).ToArray();
            Require(drops.Min(item => item.Position.Y) >= -1e-4f, "No drop goes below the ground.");
            var inRoof = drops.Count(item => MathF.Abs(item.Position.X) < 1.2f && MathF.Abs(item.Position.Z) < 1.2f &&
                MathF.Abs(item.Position.Y - 2f) < 0.25f);
            Require(inRoof == 0, $"No drop is inside the roof ({inRoof}).");
            var under = drops.Count(item => MathF.Abs(item.Position.X) < 1.1f && MathF.Abs(item.Position.Z) < 1.1f && item.Position.Y < 1.7f);
            Require(under == 0, $"The roof keeps the rain off the ground under it ({under} drop frames under it).");
            var splashes = rain.Sum(frame => frame["Splash"].Count);
            Require(splashes > 100, $"Ground hits spawn splash droplets ({splashes} particle frames).");
            var again = PlayGraph(CollideFixtures.Rain(), 240);
            Require(again[^1]["Splash"].Count == rain[^1]["Splash"].Count &&
                again[^1]["Splash"].All(item => rain[^1]["Splash"].TryGetValue(item.Key, out var other) && other == item.Value),
                "Collision and its events are deterministic.");
            Console.WriteLine($"  CpuCollideRain: {splashes} splash particle frames, none under the roof");

            // The samples (#368), whose shapes are drawn: nothing passes through what one sees, and every hit shows.
            var shower = PlayGraph(ParticleSamples.Create("CpuCollideSparks"), 150).SelectMany(frame => frame["Sparks"].Values).ToArray();
            Require(shower.Length > 10000 && shower.All(item => item.Position.Y >= 0.01f - 1e-4f && !(item.Position.X is > .5f and < 1.1f &&
                item.Position.Y < .6f && MathF.Abs(item.Position.Z) < .3f)), $"The sample's sparks stay out of the ground and the crate ({shower.Length}).");
            var onTop = shower.Count(item => item.Position.X is > .5f and < 1.1f && MathF.Abs(item.Position.Z) < .3f && item.Position.Y < .8f);
            Require(onTop > 100, $"The sample's sparks hit the top of the crate ({onTop}).");
            var weather = PlayGraph(ParticleSamples.Create("CpuCollideRain"), 240);
            Require(weather.All(frame => frame["Rain"].Values.All(item => item.Position.Y >= -1e-4f &&
                !(MathF.Abs(item.Position.X) < 1.2f && MathF.Abs(item.Position.Z) < 1.2f && MathF.Abs(item.Position.Y - 2) < .25f))),
                "The sample's drops stay out of the roof and the ground.");
            Require(weather[^1]["Splash"].Count > 100, $"The sample's drops splash ({weather[^1]["Splash"].Count} droplets).");

            // 4. Scene depth (#175): the same sparks, colliding only with the depth the "engine" hands the world.
            var usesSceneDepth = Export<UsesSceneDepth>("libera_spawnable_host_uses_scene_depth");
            var createWorld = Export<CreateWorld>("libera_effect_world_create");
            var advanceWorld = Export<AdvanceWorld>("libera_effect_world_advance");
            var releaseWorld = Export<ReleaseWorld>("libera_effect_world_release");
            var setSceneDepth = Export<SetSceneDepth>("libera_effect_world_set_scene_depth");
            var farthest = 0.0;
            float onStep = 0, onGround = 0; // the lowest well inside the step of the view without perspective, and in the opposite corner
            float SceneLowest(GraphSnapshot graph, bool depth, out uint uses, double step = 1 / 60.0, double seconds = 2.5, bool orthographic = false)
            {
                farthest = 0;
                onStep = onGround = float.MaxValue;
                GraphValidator.ValidateDocument(graph);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                Check(createWorld(4, 0, out var world));
                var pixels = Marshal.AllocHGlobal(64 * 64 * sizeof(float));
                try
                {
                    Check(usesSceneDepth(host, out uses));
                    // Camera 10 m above the origin looking straight down (Right +X, Up +Z, Forward -Y), 90 degrees.
                    Marshal.Copy(Enumerable.Repeat(10f, 64 * 64).ToArray(), 0, pixels, 64 * 64);
                    var image = new SceneDepthImage
                    {
                        CameraTransform = [1, 0, 0, 0, 0, 0, -1, 10, 0, 1, 0, 0, 0, 0, 0, 1],
                        P00 = 1, P11 = 1, Width = depth ? 64u : 0u, Height = depth ? 64u : 0u, Depth = pixels
                    };
                    var basis = new CoordinateBasis { AxisX = 1, AxisY = 2, AxisZ = 3, UnitsPerMetre = 1 };
                    if (orthographic)
                    {
                        // #627: 40 m wide without perspective, 10 m above (8, 8), in centimetres; a step .5 m high where x and z are above 0.
                        basis.UnitsPerMetre = 100;
                        image.CameraTransform = [1, 0, 0, 800, 0, 0, -1, 1000, 0, 1, 0, 800, 0, 0, 0, 1];
                        image.P00 = image.P11 = -2 / 4000.0;
                        double Along(int texel) => 8 + ((texel + .5) / 32 - 1) * 20;
                        Marshal.Copy(Enumerable.Range(0, 64 * 64).Select(texel => Along(texel % 64) > 0 && Along(63 - texel / 64) > 0 ? 950f : 1000f).ToArray(), 0, pixels, 64 * 64);
                    }
                    Check(setSceneDepth(world, ref image, ref basis));
                    var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
                    var lowest = float.MaxValue;
                    var steps = (int)Math.Round(seconds / step);
                    for (var frame = 0; frame <= steps; ++frame)
                    {
                        var frames = new[] { new EffectFrame { Host = host, Time = frame * step, Delta = frame == 0 ? 0 : step } };
                        Check(advanceWorld(world, frames, 1, frames.Max(entry => entry.Delta)));
                        Check(frames[0].Result);
                        Check(count(host, system, out var alive));
                        for (var index = 0u; index < alive; ++index)
                        {
                            Check(particle(host, system, index, memory));
                            lowest = Math.Min(lowest, (float)CpuParticleSnapshotLayout.Lane(memory, 1));
                            var (x, y, z) = (CpuParticleSnapshotLayout.Lane(memory, 0), (float)CpuParticleSnapshotLayout.Lane(memory, 1), CpuParticleSnapshotLayout.Lane(memory, 2));
                            if (x > 1.5 && z > 1.5) onStep = Math.Min(onStep, y);
                            if (x < -1.5 && z < -1.5) onGround = Math.Min(onGround, y);
                            farthest = Math.Max(farthest, Math.Max(Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 0)),
                                Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 2))));
                        }
                    }
                    return lowest;
                }
                finally
                {
                    Marshal.FreeHGlobal(pixels);
                    Check(releaseWorld(world));
                    Check(release(host));
                }
            }
            var onFloor = SceneLowest(CollideFixtures.SceneDepth(), depth: true, out var sceneUses);
            var farthestNormal = farthest;
            var onFloorFast = SceneLowest(CollideFixtures.SceneDepth(), depth: true, out _, step: 1 / 3000.0, seconds: 2);
            Require(onFloorFast >= 0.02f - 2e-3f && farthest < farthestNormal + 1,
                $"At 3000 frames a second sparks rest on the depth floor as at 60 (lowest {onFloorFast:F4} m, farthest {farthest:F2} m against {farthestNormal:F2} m): " +
                "the push-out is along the surface normal, so touching every step does not slide them off the view axis.");
            Require(sceneUses == 1, "CpuCollideSceneDepth reports that it reads the scene depth.");
            // #496: steps of 150 ms, longer than the way through Thickness.
            var onFloorSlow = SceneLowest(CollideFixtures.SceneDepth(), depth: true, out _, step: .15, seconds: 2.55);
            Require(onFloorSlow >= 0.02f - 2e-3f, $"In steps of 150 ms no spark goes below the depth floor (lowest {onFloorSlow:F4} m).");
            Require(onFloor >= 0.02f - 2e-3f, $"With the depth image no spark goes below the floor (lowest {onFloor:F4} m).");
            var flat = SceneLowest(CollideFixtures.SceneDepth(), depth: true, out _, orthographic: true);
            Require(flat >= 0.02f - 2e-3f && onStep >= .52f - 2e-3f && onStep < .8f && onGround < .3f,
                $"Without perspective the sparks rest where the camera sees the ground: lowest {flat:F4} m, on the step {onStep:F4} m, in the opposite corner {onGround:F4} m.");
            var through = SceneLowest(CollideFixtures.SceneDepth(), depth: false, out _);
            Require(through < -1f, $"Without a depth image the sparks fall through (lowest {through:F2} m).");
            SceneLowest(CollideFixtures.Sparks(), depth: false, out var plainUses);
            Require(plainUses == 0, "CpuCollideSparks does not ask for the scene depth.");
            Console.WriteLine($"  CpuCollideSceneDepth: lowest {onFloor:F4} m on the depth floor, {through:F2} m without it");

            // 3. GPU: Collide Shape leaves only existing opcodes.
            var gpu = CollideFixtures.Debris().Nodes.Single(node => node.Kind.Value == "GpuParticle");
            var state = GpuParticleEditorService.ReadState(gpu)!;
            var compiled = LiberaFx.Converter.Gpu.GpuCompiler.Compile(state.Program);
            Require(compiled.RegisterKernels.All(kernel => kernel.Instructions.All(instruction => (uint)instruction.Opcode < 60u)) &&
                state.Program.Kernels.Any(kernel => kernel.Nodes.Count(node => node.Op == LiberaFx.Converter.Gpu.GpuOp.CollideShape) == 4),
                "GpuCollideDebris collides with existing opcodes only.");

            // 4. #175 GpuCollideSplash: the GPU Hit fires Emit Event (op 69); the Drops publish their Emit Events.
            var splash = CollideFixtures.GpuSplash();
            var dropState = GpuParticleEditorService.ReadState(splash.Nodes.Single(node => node.Kind.Value == "GpuParticle"))!;
            var splashKernels = LiberaFx.Converter.Gpu.GpuCompiler.Compile(dropState.Program).RegisterKernels;
            Require(splashKernels.Any(kernel => kernel.Instructions.Count(instruction => (uint)instruction.Opcode == 69u) == 1),
                "GpuCollideSplash's Update runs Emit Event once.");
            var table = PointSetTable.Extract(splash);
            var hits = table.IndexOf(CollideFixtures.GpuSplashEventSet);
            Require(hits >= 0 && table.Sets[hits].Events == 2 && table.Sets[hits].ParticleSystem == "Drops" && table.Sets[hits].CpuRead,
                "Drop hits: the Emit Events of GPU Drops, read on the CPU by Splash.");
            var package = SpawnableGroupPackage.Compile(splash);
            var programs = System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms);
            Require(programs.Contains("\"events\":2", StringComparison.Ordinal), "The Drops program publishes its Emit Events (events 2).");
            Console.WriteLine("  GpuCollideSplash: the GPU Hit fires Emit Event; Drop hits is published for the CPU Splash");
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
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int UsesSceneDepth(ulong host, out uint uses);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateWorld(uint maximumEffects, ulong workerThreads, out ulong world); // #251: 0 = one thread
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceWorld(ulong world, [In, Out] EffectFrame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseWorld(ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSceneDepth(ulong world, ref SceneDepthImage image, ref CoordinateBasis basis);

    [StructLayout(LayoutKind.Sequential)]
    private struct EffectFrame { public ulong Host; public double Time, Delta; public int Result; public uint Reserved; }
    [StructLayout(LayoutKind.Sequential)]
    private struct CoordinateBasis { public int AxisX, AxisY, AxisZ; public double UnitsPerMetre; }
    [StructLayout(LayoutKind.Sequential)]
    private struct SceneDepthImage
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public double[] CameraTransform;
        public double P00, P11;
        public uint Width, Height;
        public nint Depth;
    }
}
