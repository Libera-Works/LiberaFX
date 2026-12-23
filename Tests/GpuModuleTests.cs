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

// #175 box 5 GPU standard modules (docs/design/gpu-standard-modules.md): every GPU module snippet compiles alone, with
// settings and twice in one kernel; its settings are named as the CPU module's; the GpuStandardModules sample (the same
// stack on a CPU and a GPU row) compiles and its CPU row runs. The engine checks (Unreal Libera.Runtime.GpuModules,
// Godot gpu_modules_smoke, Unity LiberaGpuModulesVerification) compare the two rows particle by particle.
// --gpu-modules-fixtures DIR writes gpu-modules.lfxp and gpu-modules.txt ("cpu <system id>", "gpu <node id>").
internal static class GpuModuleTests
{
    public static void Run()
    {
        VerifySnippets();
        VerifySample();
    }

    private static void VerifySnippets()
    {
        var program = new Services.Gpu.GpuEditorState().Program;
        foreach (var module in GpuModuleLibrary.Modules)
        {
            Require(CpuParticleModuleLibrary.TryCreate(module.CpuModuleId, out var cpu), $"{module.Name} mirrors a CPU standard module.");
            CpuParticleModuleLibrary.TryCreate(module.CpuModuleId, out var asset);
            Require(asset.Name == module.Name, $"{module.Name} has the CPU module's name ({asset.Name}).");
            var cpuSettings = asset.Graph.ExposedItems!.Select(item => item.Name).ToHashSet(StringComparer.Ordinal);
            foreach (var parameter in module.Parameters)
                Require(cpuSettings.Contains(parameter.Name), $"{module.Name}: setting '{parameter.Name}' is named as on the CPU ({string.Join(", ", cpuSettings)}).");
            Require(module.Writes.Count > 0, $"{module.Name} writes an attribute.");
            Compile(program, module.Stage, GpuModuleLibrary.Text(module.Id), module.Name);
            var changed = module.Parameters.ToDictionary(parameter => parameter.Key, parameter => parameter.Default.Select(value => value + .25).ToArray());
            Compile(program, module.Stage, GpuModuleLibrary.Text(module.Id, changed), module.Name + " with settings");
            Compile(program, module.Stage, GpuModuleLibrary.Compose((module.Id, null), (module.Id, changed)), module.Name + " twice");
            Require(GpuModuleLibrary.Text(module.Id).Contains("random(", StringComparison.Ordinal) == module.UsesRandom,
                $"{module.Name} marks its random draws.");
        }
        Expect(() => GpuModuleLibrary.Compose(("initializeParticle", null), ("sizeOverLife", null)), "share a stage");
        Expect(() => GpuModuleLibrary.Text("limitVelocity", new Dictionary<string, double[]> { ["nope"] = [1] }), "has no setting");
        Expect(() => GpuModuleLibrary.Text("limitVelocity", new Dictionary<string, double[]> { ["maxSpeed"] = [1, 2] }), "needs 1 finite");
        Expect(() => GpuModuleLibrary.Find("nope"), "Unknown GPU module");
        // CPU modules with no snippet are shared with the CPU, and every #170 module is covered one way or the other.
        var covered = GpuModuleLibrary.Modules.Select(module => module.CpuModuleId).Concat(GpuModuleLibrary.SharedWithCpu.Select(item => item.CpuModuleId)).ToHashSet();
        Require(CpuParticleModuleLibrary.CommonModuleIds.All(covered.Contains), "Every #170 module has a GPU snippet or is shared with the CPU.");
        Console.WriteLine($"  {GpuModuleLibrary.Modules.Count} GPU module snippets compile alone, with settings and twice; {GpuModuleLibrary.SharedWithCpu.Count} shared with the CPU");
    }

    private static void Compile(GpuProgram program, KernelStage stage, string text, string label)
    {
        try
        {
            var kernel = GpuDsl.Compile(text, stage == KernelStage.Spawn ? "spawn" : "update", stage);
            var candidate = program with { Kernels = program.Kernels.Select(existing => existing.Stage == stage ? kernel : existing).ToList() };
            var errors = GpuCompiler.Validate(candidate);
            Require(errors.Count == 0, $"{label}: " + string.Join("; ", errors.Select(error => error.Message)));
            GpuCompiler.Compile(candidate).GetExportMetadata();
        }
        catch (GpuValidationException exception)
        {
            throw new InvalidOperationException($"{label} does not compile: {string.Join("; ", exception.Diagnostics.Select(d => d.Message))}\n{text}");
        }
    }

    private static void VerifySample()
    {
        var graph = ParticleSamples.Create(ParticleSamples.GpuStandardModules);
        GraphValidator.ValidateDocument(graph);
        // The bundled file is what this code makes today; if not: --regenerate-samples Editor/Assets/Samples GpuStandardModules.
        var bundled = File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", ParticleSamples.GpuStandardModules + ".lfxproj"));
        Require(GraphSnapshot.SameModule(Load(SampleRegeneration.Bytes(graph)), Load(bundled)),
            "The bundled GpuStandardModules sample is as its generator makes it.");
        static GraphSnapshot Load(byte[] file) => new ProjectFileService().LoadAsync(new MemoryStream(file)).GetAwaiter().GetResult().Graph;
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0 && package.RootGpuPrograms.Length > 0, "The sample compiles its CPU and GPU rows.");
        var program = ParticleSamples.GpuModulesProgram();
        Require(GpuCompiler.Validate(program).Count == 0, "The GPU row's program validates.");

        // The CPU row on the native runtime: 16 particles that rise, are pulled toward (0, 2, −1) and slowed to 2.5 m/s.
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        static byte[] Key(GraphSnapshot graph) => graph.Nodes.Single(node => node.Name == ParticleSamples.GpuModulesCpuName).Id.ToByteArray(true);
        var key = Key(graph);
        // Plays the package for 1 s with the game's seed (null = not set) and returns the instance seed in use and the
        // CPU row's (id, Life) and positions.
        (uint Seed, List<(ulong Id, double Life)> Lives, List<Vector3> Positions) Play(SpawnableGroupPackage played, uint? seed)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(played);
            Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                if (seed is { } value) Check(Export<SetSeed>("libera_spawnable_host_set_seed")(host, value));
                Check(Export<InstanceSeed>("libera_spawnable_host_instance_seed")(host, out var used));
                var positions = new List<Vector3>();
                for (var frame = 0; frame <= 60; ++frame)
                    Check(Export<Advance>("libera_spawnable_host_advance")(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, key, out var alive));
                Require(alive == ParticleSamples.GpuModulesCount, $"All {ParticleSamples.GpuModulesCount} CPU particles live at 1 s ({alive}).");
                var lives = new List<(ulong Id, double Life)>();
                for (var index = 0u; index < alive; ++index)
                {
                    Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(host, key, index, memory));
                    float Lane(int lane) => (float)CpuParticleSnapshotLayout.Lane(memory, lane);
                    positions.Add(new(Lane(0), Lane(1), Lane(2)));
                    Check(Export<Timing>("libera_spawnable_host_scoped_cpu_particle_timing")(host, new byte[16], 0, key, index, out _, out var life));
                    lives.Add(((ulong)Marshal.ReadInt64(memory), life));
                }
                return (used, lives, positions);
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
            // and from the others that a wrong text fails their comparison.
            var located = ParticleSamples.GpuModulesWithLocations();
            key = Key(located);
            var placed = Play(SpawnableGroupPackage.Compile(located), null).Positions;
            var apart = placed.SelectMany((one, i) => placed.Skip(i + 1).Select(other => Vector3.Distance(one, other))).Min();
            var moved = placed.Min(one => positions.Min(other => Vector3.Distance(one, other)));
            Require(apart > .02f && moved > .01f, $"The Location modules place the row (apart {apart}, moved {moved}).");
            Console.WriteLine($"  Engine tests' effect with the Location modules: particles at least {apart:F3} m apart, {moved:F3} m from the sample's");
            Console.WriteLine($"  GpuStandardModules: CPU row at 1 s, first {positions[0].X:F3}, {positions[0].Y:F3}; instance seeds 0, 5, Fixed 9 checked");
        }
        finally { Marshal.FreeHGlobal(memory); }
        Console.WriteLine("PASS GPU standard modules (snippets, sample, CPU row)");
    }

    internal static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = ParticleSamples.GpuModulesWithLocations();
        File.WriteAllBytes(Path.Combine(directory, "gpu-modules.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "gpu-modules.txt"),
            [$"cpu {graph.Nodes.Single(node => node.Name == ParticleSamples.GpuModulesCpuName).Id:D}",
             $"gpu {graph.Nodes.Single(node => node.Name == ParticleSamples.GpuModulesGpuName).Id:D}",
             $"offset {ParticleSamples.GpuModulesRowOffset.ToString(System.Globalization.CultureInfo.InvariantCulture)}"]);
        Console.WriteLine($"GPU module fixtures written to {directory}.");
    }

    private static void Expect(Action action, string fragment)
    {
        try { action(); }
        catch (ArgumentException exception) when (exception.Message.Contains(fragment, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected an error containing '{fragment}'.");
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
