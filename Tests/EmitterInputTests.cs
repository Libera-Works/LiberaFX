using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// Emitter Input > Effect Time is the effect's time in Spawn and in Update, on the batch path and on the interpreter
// (a Loop Clock keeps a stage there). It was the stage's own clock: 0 in Spawn and the particle's age in Update.
internal static class EmitterInputTests
{
    private const int LastFrame = 60;

    public static void Run()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var interpreted in new[] { false, true })
                foreach (var stage in new[] { "CpuParticleSpawn", "CpuParticleUpdate" })
                    Verify(library, stage, interpreted);
        }
        finally { NativeLibrary.Free(library); }
    }

    private static void Verify(nint library, string stage, bool interpreted)
    {
        var label = $"{stage} on the {(interpreted ? "interpreter" : "batch path")}";
        var graph = Effect(stage, interpreted);
        GraphValidator.ValidateDocument(graph);
        var paths = EffectStatisticsMeasurement.Measure(graph, PreviewNativeLibrary.ResolveLibraryPath(), 1).Systems
            .Select(system => stage == "CpuParticleSpawn" ? system.Spawn : system.Update).ToArray();
        Require(paths.Length == 1 && paths[0] is { } path && path.Batched != interpreted &&
            (interpreted ? path.InterpretedRuns : path.BatchedRuns) > 0, $"{label}: the stage ran on another path.");

        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var key = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
            var born = new Dictionary<long, float>(); // the effect's time of the step each particle was born in
            var checkedOld = 0;
            for (var frame = 0; frame <= LastFrame; ++frame)
            {
                var time = frame / 60.0;
                Check(advance(host, time, frame == 0 ? 0 : 1 / 60.0));
                Check(count(host, key, out var alive));
                for (var index = 0u; index < alive; ++index)
                {
                    Check(particle(host, key, index, memory));
                    var id = Marshal.ReadInt64(memory);
                    born.TryAdd(id, (float)time);
                    var expected = stage == "CpuParticleSpawn" ? born[id] : (float)time;
                    var value = (float)CpuParticleSnapshotLayout.Lane(memory, 7); // Size X
                    Require(MathF.Abs(value - expected) < 1e-5f, $"{label}: Effect Time is {value}, not {expected}, at {time:F3} s.");
                    // Only these tell the effect's time from the particle's age.
                    if (born[id] > .25f && time - born[id] > .1) ++checkedOld;
                }
            }
            Require(checkedOld > 50, $"{label}: too few particles were born late ({checkedOld}).");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            Check(Export<Release>("libera_spawnable_host_release")(host));
        }
        Console.WriteLine($"  Emitter Input > Effect Time is the effect's time in {label}");
    }

    // The fountain with Size = Effect Time, written by one stage only.
    private static GraphSnapshot Effect(string stageName, bool interpreted)
    {
        var graph = ParticleSamples.Create("CpuFountain");
        GraphNodeSnapshot Edit(GraphNodeSnapshot stage)
        {
            if (CpuParticleSchema.Name(stage.Kind) is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var nodes = stage.ChildGraph!.Nodes.ToList();
            var edges = stage.ChildGraph.Connections.ToList();
            var output = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "size");
            if (CpuParticleSchema.Name(stage.Kind) == stageName)
            {
                var input = Node("CpuParticleEmitterInput");
                var size = Node("ScalarToVector2");
                nodes.AddRange([input, size]);
                edges.Add(new(input.Id, size.Id, "a", "time"));
                edges.Add(new(size.Id, output.Id, "size"));
                if (interpreted) nodes.Add(Node("LoopClock"));
            }
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = [.. nodes], Connections = [.. edges] } };
        }
        return graph with
        {
            Nodes = graph.Nodes.Select(node => !CpuParticleSchema.IsContainer(node.Kind) ? node : node with
            {
                ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(Edit).ToArray() }
            }).ToArray()
        };
    }

    private static GraphNodeSnapshot Node(string name)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
