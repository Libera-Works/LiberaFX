using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaGpu.UnrealExport;

namespace LiberaFx.Tests;

// #465 (docs/design/particle-stay.md): particles that stay until the effect ends.
internal static class ParticleStayTests
{
    private const double Step = 1 / 60.0;

    [System.Runtime.InteropServices.DllImport("liberafx_native")]
    private static extern int libera_gpu_payload_read_program(byte[] delivery, ulong deliveryBytes, out IntPtr payload, byte[] message, ulong messageCapacity);
    [System.Runtime.InteropServices.DllImport("liberafx_native")]
    private static extern void libera_gpu_payload_destroy(IntPtr payload);

    internal static void Run()
    {
        Setting();
        Package();
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        Ages(library);
        Ends(library);
        Groups(library);
        Hints(library);
        Console.WriteLine("Particles that stay: setting, package, ages, Finish, Stop, groups and hints passed.");
    }

    private static void Setting()
    {
        foreach (var kind in new[] { "CpuParticle", "GpuParticle" })
        {
            var parameters = GraphNodeDefinition.All.Single(item => item.TypeName == kind).Parameters;
            Require(parameters.Single(item => item.Id == ParticleStaySetting.ParameterId) is { Type: ParticleStaySetting.ParameterType } choice && choice.DefaultValue.GetInt32() == 0,
                $"{kind}: particles disappear by default.");
            Require(parameters.Single(item => item.Id == ParticleStaySetting.StopsAtId) is { EnabledWhen.Parameter: ParticleStaySetting.ParameterId } part && part.DefaultValue.GetDouble() == 1,
                $"{kind}: the Age stops at 1, set only for particles that stay.");
        }
        var system = ParticleStayFixtures.Cpu("cpu", null);
        Require(ParticleStaySetting.StopsAt(system) is null && ParticleStaySetting.StopsAt(ParticleStayFixtures.With(system, 0.25)) == 0.25, "The setting is read.");
        foreach (var wrong in new[] { -0.1, 1.5 })
            Require(Throws(() => ParticleStaySetting.StopsAt(ParticleStayFixtures.With(system, wrong))), $"{wrong} is refused.");
        static bool Throws(Action action) { try { action(); return false; } catch (InvalidDataException) { return true; } }
    }

    private static void Package()
    {
        // What the Age does in a GPU Update; the engines run it.
        foreach (var update in new[] { "@Color.r = @Age;", "@Age += dt;", "@Lifetime = min(@Lifetime, 2 - @Age);" })
        {
            var program = GpuSamples.CreateEmitter() with
            {
                Kernels = [GpuDsl.Compile("@Lifetime = 2;", "spawn", KernelStage.Spawn), GpuDsl.Compile(update, "update", KernelStage.Update)]
            };
            var stays = GpuStayLowering.Lower(program, 1);
            Require(GpuCompiler.Compile(stays).RegisterKernels.All(kernel => BitConverter.ToUInt32(kernel.SerializeLittleEndian(), 48) == (kernel.Stage == KernelStage.Update ? 2u : 0u)),
                $"{update}: the shader knows that the Age is held, so the last part of a step (#562) ends no particle.");
            var delivery = System.Text.Encoding.UTF8.GetBytes(UnrealGpuExporter.Serialize(UnrealGpuExporter.Compile(stays, new Dictionary<string, string>())));
            var said = new byte[512];
            Require(libera_gpu_payload_read_program(delivery, (ulong)delivery.Length, out var payload, said, (ulong)said.Length) == 0,
                $"{update}: Core reads the program: {System.Text.Encoding.UTF8.GetString(said).TrimEnd('\0')}");
            libera_gpu_payload_destroy(payload);
            Require(stays.Kernels.Single(kernel => kernel.Id == "update").Writes.Count(write => write.Attribute == "Age") == 1, $"{update}: one Age is written.");
            Require(double.IsPositiveInfinity(GpuLifetimeBound.Of(stays)), $"{update}: it has no longest lifetime while the effect plays.");
            Require(GpuLifetimeBound.Of(stays, finishing: true) is >= 2 and < 2.001, $"{update}: when the effect is finishing it has 2 s.");
        }

        var package = SpawnableGroupPackage.Compile(One(ParticleStayFixtures.Gpu("gpu", 1, 8), automatic: true));
        Require(package is { DynamicEmissionKeepAlive: true, RootGpuLifetime: { Known: true, FinishKnown: true, FinishSeconds: >= 0.45 and < 0.46 } },
            $"GPU particles that stay keep the effect, and Finish waits for their rest: {package.RootGpuLifetime}.");
        Require(SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package)).RootGpuLifetime == package.RootGpuLifetime, "The package keeps it.");
        Require(System.Text.Encoding.UTF8.GetString(package.RootRenderConfiguration).Contains("\"gpuDiscontinuity\":[{", StringComparison.Ordinal),
            "The GPU program gets the rows that say when the effect is finishing.");
        var ordinary = SpawnableGroupPackage.Compile(One(ParticleStayFixtures.Gpu("gpu", null, 8), automatic: true));
        Require(!ordinary.DynamicEmissionKeepAlive && !System.Text.Encoding.UTF8.GetString(ordinary.RootRenderConfiguration).Contains("\"gpuDiscontinuity\":[{", StringComparison.Ordinal),
            "Without the setting nothing changes.");
    }

    // Particles that stay and particles that die in one effect; what Update reads as Age is what a renderer gets.
    private static void Ages(string library)
    {
        var graph = ParticleStayFixtures.Graph();
        var own = ParticleStayFixtures.Cpu("own", 0.5, ownAge: true);
        graph = graph with { Nodes = [.. graph.Nodes, own] };
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        List<double[]> Read(string name) => session.CpuParticles(Guid.Empty, 0, graph.Nodes.Single(node => node.Name == name).Id);
        session.Advance(0);
        for (var frame = 1; frame <= 60; frame++)
        {
            session.Advance(frame * Step, Step);
            foreach (var (name, part) in new[] { ("cpu-part", ParticleStayFixtures.Part), ("cpu-full", 1) })
            {
                var particles = Read(name);
                Require(particles.Count == ParticleStayFixtures.Count, $"{name}, frame {frame}: {particles.Count} particles live.");
                for (var index = 0; index < particles.Count; index++)
                {
                    var (age, ratio, life) = (particles[index][3], particles[index][4], ParticleStayFixtures.Life(index + 1));
                    // The burst is born in the first step, or in the one after it.
                    Require(Math.Abs(age - Math.Min(frame * Step, part * life)) < 1e-5 || Math.Abs(age - Math.Min((frame - 1) * Step, part * life)) < 1e-5,
                        $"{name}, frame {frame}, particle {index + 1}: the Age is {age}, its Lifetime {life}.");
                    Require(Math.Abs(ratio - age / life) < 1e-5 && ratio < 1, $"{name}, frame {frame}, particle {index + 1}: Age / Lifetime is {ratio}.");
                    if (frame == 60) Require((int)(ratio * 16) == (part < 1 ? 9 : 15), $"{name}: the frame of a flipbook of 16 stays, {ratio * 16}.");
                }
            }
            var living = Read("cpu-short").Count;
            var expected = Enumerable.Range(1, ParticleStayFixtures.Count).Count(id => ParticleStayFixtures.Life(id) > frame * Step + 1e-6);
            Require(living >= expected && living <= expected + 1, $"Those that disappear do so in the same effect: frame {frame}, {living} live, {expected} expected.");
        }
        var written = Read("own");
        Require(written.Count == ParticleStayFixtures.Count && written.Select((item, index) => Math.Abs(item[3] - 0.5 * ParticleStayFixtures.Life(index + 1))).Max() < 1e-5,
            "An Age that Update writes stops there too.");
    }

    // Finish plays the rest, Stop does not; an effect that ends by itself waits.
    private static void Ends(string library)
    {
        foreach (var part in new[] { ParticleStayFixtures.Part, 1 })
        {
            var system = ParticleStayFixtures.Cpu("cpu", part);
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(One(system, automatic: true)), library);
            session.Advance(0);
            var frame = 1;
            for (; frame <= 180; frame++) session.Advance(frame * Step, Step);
            Require(session.RootVisible && session.CpuParticlePositions(system.Id).Count == ParticleStayFixtures.Count, "An effect that ends when idle goes on while particles stay.");
            session.Finish(-1);
            var ended = 0;
            for (var after = 1; after <= 60 && ended == 0; after++, frame++)
            {
                session.Advance(frame * Step, Step);
                var living = session.RootVisible ? session.CpuParticles(Guid.Empty, 0, system.Id) : [];
                var expected = Enumerable.Range(1, ParticleStayFixtures.Count).Where(id => (1 - part) * ParticleStayFixtures.Life(id) > after * Step + 1e-6).ToArray();
                Require(living.Count >= expected.Length && living.Count <= expected.Length + 1, $"Stops at {part}, {after} frames after Finish: {living.Count} live, {expected.Length} expected.");
                if (living.Count > 0)
                    Require(Math.Abs(living[^1][3] - (part * ParticleStayFixtures.Life(8) + after * Step)) < 1e-4, "After Finish the Age goes on from where it stopped.");
                if (!session.RootVisible) ended = after;
            }
            Require(ended > 0 && Math.Abs(ended * Step - (1 - part) * ParticleStayFixtures.Life(8)) < 3 * Step, $"Stops at {part}: the effect is over {ended} frames after Finish.");
        }

        var stopped = ParticleStayFixtures.Cpu("cpu", ParticleStayFixtures.Part);
        using (var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(One(stopped, automatic: false)), library))
        {
            session.Advance(0);
            for (var frame = 1; frame <= 60; frame++) session.Advance(frame * Step, Step);
            session.Stop();
            Require(!session.RootVisible, "Stop removes them at once.");
        }

        // GPU particles that stay: the effect goes on, and Finish waits for their rest.
        using (var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(One(ParticleStayFixtures.Gpu("gpu", ParticleStayFixtures.Part, 8), automatic: true)), library))
        {
            session.Advance(0);
            var frame = 1;
            for (; frame <= 180; frame++) session.Advance(frame * Step, Step);
            Require(session.RootVisible, "GPU particles that stay keep an effect that ends when idle.");
            session.Finish(-1);
            for (var after = 1; session.RootVisible && after <= 60; after++, frame++) session.Advance(frame * Step, Step);
            Require(!session.RootVisible, "After Finish it ends.");
        }
    }

    // "The effect ends" is the end of the instance for particles in a Spawnable Group: none is left behind.
    private static void Groups(string library)
    {
        const double life = 0.5;
        var system = ParticleStayFixtures.Cpu("inner", ParticleStayFixtures.Part);
        var group = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "group", ChildGraph = new GraphSnapshot([system, FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", life))], [])
        };
        var start = FinishFixtures.Node("OnStart");
        var graph = new GraphSnapshot([start, group], [new(start.Id, group.Id, "spawn", "then")]) with { AutoDestroyWhenIdle = true };
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        session.Advance(0);
        var most = 0;
        var frame = 1;
        for (; session.RootVisible && frame <= 120; frame++)
        {
            session.Advance(frame * Step, Step);
            if (session.ActiveInstances is [var instance]) most = Math.Max(most, session.CpuParticlePositions(instance.Container, instance.Instance, system.Id).Count);
            if (frame == 29) Require(session.ActiveCount == 1 && most == ParticleStayFixtures.Count, $"All stay while the instance plays: {most}.");
        }
        var rest = (1 - ParticleStayFixtures.Part) * ParticleStayFixtures.Life(8);
        Require(!session.RootVisible && Math.Abs(frame * Step - life - rest) < 4 * Step, $"The instance ends after its Life Time and their rest: {frame} frames.");

        // An Effect node that ends when idle: its particles that stay keep it, until Finish of the effect.
        foreach (var stays in new[] { ParticleStayFixtures.Cpu("inner", ParticleStayFixtures.Part), ParticleStayFixtures.Gpu("inner", ParticleStayFixtures.Part, 8) })
        {
            var node = FinishFixtures.Node("SpawnableGroup") with { Name = "effect", ChildGraph = new GraphSnapshot([stays], []) with { EndWhenIdle = true } };
            var compiled = SpawnableGroupPackage.Compile(new GraphSnapshot([start, node], [new(start.Id, node.Id, "spawn", "then")]) with { AutoDestroyWhenIdle = true });
            var cpu = stays.Kind.Value == "CpuParticle";
            Require(cpu || compiled.Templates.Single() is { DynamicEmissionKeepAlive: false, GpuLifetime: { Known: false, FinishKnown: true } }, "The package says how long GPU particles stay.");
            using var played = new EditorNativeHostSession(compiled, library);
            played.Advance(0);
            var at = 1;
            for (; at <= 180; at++) played.Advance(at * Step, Step);
            Require(played.RootVisible && played.ActiveCount == 1, $"{stays.Kind.Value}: the Effect node goes on.");
            if (cpu)
            {
                var (container, number) = played.ActiveInstances.Single();
                Require(played.CpuParticlePositions(container, number, stays.Id).Count == ParticleStayFixtures.Count,
                    "An effect that ends by itself lets nothing go in an instance that still plays.");
            }
            played.Finish(-1);
            var after = 0;
            for (; played.RootVisible && after < 60; after++, at++) played.Advance(at * Step, Step);
            Require(!played.RootVisible && (!cpu || Math.Abs(after * Step - rest) < 4 * Step), $"{stays.Kind.Value}: after Finish it ends, {after} frames.");
        }
    }

    private static void Hints(string library)
    {
        // With an Emission of its own, as in the editor: without one its rate counts as unknown.
        var cpu = ParticleStayFixtures.Cpu("cpu", 1);
        cpu = cpu with { ChildGraph = cpu.ChildGraph! with { Nodes = [.. cpu.ChildGraph.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind)), ParticleEmission.Create(cpu.Id, 0, ParticleStayFixtures.Count)] } };
        foreach (var system in new[] { cpu, ParticleStayFixtures.Gpu("gpu", 1, 8) })
        {
            var graph = One(system, automatic: true);
            Require(IdleEndHints.GoesOn(graph) is [{ Cause: IdleEndHints.Cause.Stays }], $"{system.Name}: the editor says why the effect does not end by itself.");
            Require(EffectLengthMeasurement.Measure(graph, library, maximumSeconds: 2).Kind == EffectLengthKind.NeverEnds, $"{system.Name}: it has no length.");
            Require(IdleEndHints.GoesOn(One(ParticleStayFixtures.With(system, null), automatic: true)).Count == 0, $"{system.Name}: without the setting it ends.");
        }
    }

    private static GraphSnapshot One(GraphNodeSnapshot system, bool automatic) => new GraphSnapshot([system], []) with { AutoDestroyWhenIdle = automatic };
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
