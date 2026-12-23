using System.Numerics;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #175 box 5, #360 standard modules in GPU kernels (docs/design/gpu-standard-modules.md): each module gives the CPU's values in a
// kernel (StandardModuleKernelTests); the GpuStandardModules sample (the same stack on a CPU and a GPU row) compiles and its CPU row
// runs. The engine checks (Unreal Libera.Runtime.GpuModules, Godot gpu_modules_smoke, Unity LiberaGpuModulesVerification) compare the
// two rows particle by particle.
// Their effect also has a variable (#359) in each of the three graphs, read before and after its Set.
// --gpu-modules-fixtures DIR writes gpu-modules.lfxp and gpu-modules.txt ("cpu <system id>", "gpu <node id>", "effect <system id>").
internal static class GpuModuleTests
{
    public static void Run()
    {
        StandardModuleKernelTests.Run();
        VerifySample();
    }

    private static void VerifySample()
    {
        var graph = ParticleSamples.Create(ParticleSamples.GpuStandardModules);
        GraphValidator.ValidateDocument(graph);
        Require(Services.Gpu.GpuRootLifetime.Of(graph) is { Unbounded.Count: 0, Seconds: > 2.9 and < 3.1 }, "The edited graph knows the longest life of the GPU row, which a group in its kernel sets.");
        VerifyLifeInEditor(graph);
        // The bundled file is what this code makes today; if not: --regenerate-samples Editor/Assets/Samples GpuStandardModules.
        var bundled = File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", ParticleSamples.GpuStandardModules + ".lfxproj"));
        Require(GraphSnapshot.SameModule(Load(SampleRegeneration.Bytes(graph)), Load(bundled)),
            "The bundled GpuStandardModules sample is as its generator makes it.");
        static GraphSnapshot Load(byte[] file) => new ProjectFileService().LoadAsync(new MemoryStream(file)).GetAwaiter().GetResult().Graph;
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0 && package.RootGpuPrograms.Length > 0, "The sample compiles its CPU and GPU rows.");
        var row = ParticleSamples.GpuModulesProgram();
        var program = Services.Gpu.GpuKernelGroups.Expand(new Services.Gpu.GpuEditorState { Program = row.Program }, row.Groups).Program;
        Require(GpuCompiler.Validate(program).Count == 0, "The GPU row's program validates.");

        // The CPU row on the native runtime: 16 particles that rise, are pulled toward (0, 2, −1) and slowed to 2.5 m/s.
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        static byte[] Key(GraphSnapshot graph) => graph.Nodes.Single(node => node.Name == ParticleSamples.GpuModulesCpuName).Id.ToByteArray(true);
        var key = Key(graph);
        // Plays the package for 1 s with the game's seed (null = not set) and returns the instance seed in use and the
        // (id, Life), positions and colors of the particles of the system in key.
        (uint Seed, List<(ulong Id, double Life)> Lives, List<Vector3> Positions, List<Vector4> Colors) Play(SpawnableGroupPackage played, uint? seed, int frames = 60, int count = ParticleSamples.GpuModulesCount)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(played);
            Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                if (seed is { } value) Check(Export<SetSeed>("libera_spawnable_host_set_seed")(host, value));
                Check(Export<InstanceSeed>("libera_spawnable_host_instance_seed")(host, out var used));
                var (positions, colors) = (new List<Vector3>(), new List<Vector4>());
                for (var frame = 0; frame <= frames; ++frame)
                    Check(Export<Advance>("libera_spawnable_host_advance")(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, key, out var alive));
                Require(alive == count, $"All {count} CPU particles live in step {frames} ({alive}).");
                var lives = new List<(ulong Id, double Life)>();
                for (var index = 0u; index < alive; ++index)
                {
                    Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(host, key, index, memory));
                    float Lane(int lane) => (float)CpuParticleSnapshotLayout.Lane(memory, lane);
                    positions.Add(new(Lane(0), Lane(1), Lane(2)));
                    colors.Add(new(Lane(3), Lane(4), Lane(5), Lane(6)));
                    Check(Export<Timing>("libera_spawnable_host_scoped_cpu_particle_timing")(host, new byte[16], 0, key, index, out _, out var life));
                    lives.Add(((ulong)Marshal.ReadInt64(memory), life));
                }
                return (used, lives, positions, colors);
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
        }
        // #213: the CPU row's random Life is the shared rule's value for the instance seed in use, the one the GPU row's
        // particle of the same birth order draws (the shared rule, from Core over the C ABI, #291).
        void RequireSharedLives(uint instanceSeed, List<(ulong Id, double Life)> lives)
        {
            foreach (var (id, life) in lives)
            {
                var unit = CoreValues.RandomUnit(CoreValues.ParticleSeed(CoreValues.InstanceSystemSeed(1, instanceSeed), id), 1000);
                var expected = 2.0 * (1 - unit) + 3.0 * unit;
                Require(Math.Abs(life - expected) < 1e-6, $"CPU particle {id} (instance seed {instanceSeed}): Life {life} is the shared random value {expected}.");
            }
            Require(lives.Select(item => item.Life).Distinct().Count() == lives.Count, "The random Lives differ per particle.");
        }
        try
        {
            var unset = Play(package, null);
            Require(unset.Seed == 0, $"An unset instance seed is 0 ({unset.Seed}).");
            RequireSharedLives(0, unset.Lives);
            var positions = unset.Positions;
            Require(positions.All(position => position.Y > .5f && position.Y < 3f && MathF.Abs(position.Z + 1) < 1e-4f),
                "The CPU row rises toward the attracting point and stays at z = −1: " + string.Join(" ", positions.Select(p => $"({p.X:F2},{p.Y:F2})")));
            // The game's seed: another seed, other values; the same seed, the same values.
            var five = Play(package, 5);
            var again = Play(package, 5);
            Require(five.Seed == 5, "The game's seed is the instance seed.");
            RequireSharedLives(5, five.Lives);
            Require(!five.Lives.SequenceEqual(unset.Lives), "Another instance seed draws other values.");
            Require(five.Lives.SequenceEqual(again.Lives) && five.Positions.SequenceEqual(again.Positions), "The same instance seed repeats.");
            // The effect's Fixed Seed wins over the game's.
            var fixedSeed = Play(package with { FixedSeed = 9 }, 5);
            Require(fixedSeed.Seed == 9, $"The Fixed Seed is the instance seed ({fixedSeed.Seed}).");
            RequireSharedLives(9, fixedSeed.Lives);
            Require(graph.FixedSeed is null && !GraphSnapshot.ContentEquals(graph, graph with { FixedSeed = 9 }) &&
                SpawnableGroupPackage.Compile(graph with { FixedSeed = 9 }).FixedSeed == 9, "The Fixed Seed is off by default, document content, and compiled into the package.");
            Require(SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package with { FixedSeed = 9 })).FixedSeed == 9 &&
                SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package)).FixedSeed is null,
                "The Fixed Seed round-trips through the package.");
            // The engine tests' effect has the Location modules too: each particle stands far enough from its place in the sample
            // and from the others that a wrong module fails their comparison.
            var located = ParticleSamples.GpuModulesForEngines();
            key = Key(located);
            var placed = Play(SpawnableGroupPackage.Compile(located), null).Positions;
            var apart = placed.SelectMany((one, i) => placed.Skip(i + 1).Select(other => Vector3.Distance(one, other))).Min();
            var moved = placed.Min(one => positions.Min(other => Vector3.Distance(one, other)));
            Require(apart > .02f && moved > .01f, $"The Location modules place the row (apart {apart}, moved {moved}).");
            foreach (var (frames, value) in new[] { (20, (float)ParticleSamples.VariableBefore), (60, (float)ParticleSamples.VariableAfter) })
            {
                key = Key(located);
                Require(Play(SpawnableGroupPackage.Compile(located), null, frames).Colors.All(color => color.Z == value), $"The blue of the CPU row is its variable, {value} in step {frames}.");
                key = located.Nodes.Single(node => node.Name == ParticleSamples.VariableEffectName).Id.ToByteArray(true);
                var red = Play(SpawnableGroupPackage.Compile(located), null, frames, 1).Colors[0].X;
                Require(red == value, $"The variable of the Effect Graph is {value} in step {frames}, not {red}.");
            }
            Console.WriteLine($"  Engine tests' effect with the Location modules: particles at least {apart:F3} m apart, {moved:F3} m from the sample's");
            Console.WriteLine($"  GpuStandardModules: CPU row at 1 s, first {positions[0].X:F3}, {positions[0].Y:F3}; instance seeds 0, 5, Fixed 9 checked");
        }
        finally { Marshal.FreeHGlobal(memory); }
        Console.WriteLine("PASS standard modules in GPU kernels (values, sample, CPU row)");
    }

    // The hints of the open graph work the program out once, and again when a value of a group in its kernel changes.
    private static void VerifyLifeInEditor(GraphSnapshot graph)
    {
        double Seconds(GraphSnapshot edited) => Services.Gpu.GpuRootLifetime.InEditor(edited)!.Seconds;
        var first = Seconds(graph);
        var before = Services.Gpu.GpuRootLifetime.WorkedOut;
        Require(first is > 2.9 and < 3.1 && Seconds(graph) == first && Services.Gpu.GpuRootLifetime.WorkedOut == before, $"The editor knows the longest life ({first}) and remembers it.");
        GraphNodeSnapshot Longer(GraphNodeSnapshot node) => node.GroupOverrides is { } values && node.Name == "Initialize Particle"
            ? node with { GroupOverrides = [.. values.Select(item => item.Components is [{ } only] && only.Value is { ValueKind: System.Text.Json.JsonValueKind.Number } number && number.GetDouble() == 3
                ? item with { Components = [only with { Value = System.Text.Json.JsonSerializer.SerializeToElement(5d) }] } : item)] } : node;
        var longer = graph with { Nodes = graph.Nodes.Select(node => node.Kind == Services.Gpu.GpuParticleEditorService.Kind
            ? node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(Longer).ToArray() } } : node).ToArray() };
        Require(Seconds(longer) is > 4.9 and < 5.1, $"A longer life in the group counts at once ({Seconds(longer)}).");
    }

    internal static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = ParticleSamples.GpuModulesForEngines();
        File.WriteAllBytes(Path.Combine(directory, "gpu-modules.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "gpu-modules.txt"),
            [$"cpu {graph.Nodes.Single(node => node.Name == ParticleSamples.GpuModulesCpuName).Id:D}",
             $"gpu {graph.Nodes.Single(node => node.Name == ParticleSamples.GpuModulesGpuName).Id:D}",
             $"effect {graph.Nodes.Single(node => node.Name == ParticleSamples.VariableEffectName).Id:D}",
             $"offset {ParticleSamples.GpuModulesRowOffset.ToString(System.Globalization.CultureInfo.InvariantCulture)}"]);
        Console.WriteLine($"GPU module fixtures written to {directory}.");
    }

    private static void Check(int result) { if (result != 0) throw new InvalidOperationException($"Native call failed: {result}."); }
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSeed(ulong host, uint seed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int InstanceSeed(ulong host, out uint seed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Timing(ulong host, byte[] container, ulong instance, byte[] id, uint index, out double age, out double life);
}
