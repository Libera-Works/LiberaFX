using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): the Emission lowering (Events so far × K → eventSpawn),
// the rejected shapes, the package Core loads, and the C# twin of the PrepareSpawn kernel against the CPU semantics
// (the same vectors as Core's LbGpuEventSpawn.h in Core/tests/Gpu/GpuEventSpawnTests.cpp).
internal static class GpuEventSpawnTests
{
    public static void Run()
    {
        var graph = ParticleSamples.GpuEventRockets();
        var table = PointSetTable.Extract(graph);
        var deaths = table.IndexOf(ParticleSamples.GpuFireworksDeaths);
        Require(deaths >= 0 && table.Sets[deaths].Events == 1, "Rocket deaths are GPU Event Points (deaths).");

        var package = SpawnableGroupPackage.Compile(graph);
        var json = JsonDocument.Parse(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms)).RootElement;
        var programs = Programs(json).ToArray();
        var sparks = programs.Single(program => program.TryGetProperty("eventSpawn", out _));
        var spawn = sparks.GetProperty("eventSpawn");
        Require(spawn.GetProperty("set").GetInt32() == deaths && spawn.GetProperty("perEvent").GetInt32() == ParticleSamples.GpuFireworksPerEvent,
            "Sparks spawn 24 children per rocket death on the GPU: " + spawn);
        Require(programs.Count(program => program.TryGetProperty("pointSetPublishes", out _)) == 1, "Rockets publish their deaths.");

        // Core loads it: the event spawn reads a set the scope publishes as Event Points.
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        Check(Export<Release>("libera_spawnable_host_release")(host));
        // Core rejects an event spawn that reads a set no GPU program of the scope publishes as Event Points.
        var text = System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms);
        var wrongSet = $"\"eventSpawn\":{{\"set\":{deaths + 1},";
        var broken = text.Replace($"\"eventSpawn\":{{\"set\":{deaths},", wrongSet, StringComparison.Ordinal);
        Require(broken.Contains(wrongSet, StringComparison.Ordinal), "The program JSON names the set: " + spawn);
        var read = Export<Read>("libera_gpu_payload_read");
        var render = package.RootRenderConfiguration;
        var programBytes = package.RootGpuPrograms;
        var message = new byte[512];
        var containers = JsonSerializer.SerializeToUtf8Bytes(package.RootGpuContainers,
            new JsonSerializerOptions(JsonSerializerDefaults.Web) { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } });
        Require(read(containers, (ulong)containers.Length, programBytes, (ulong)programBytes.Length, render, (ulong)render.Length, 0, out var payload, message, (ulong)message.Length) == 0,
            "Core reads the programs: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
        try
        {
            // The C ABI hands the event spawn to the engines (LiberaGpuProgramInfo, appended fields; 368 bytes).
            var index = Array.FindIndex(programs, program => program.TryGetProperty("eventSpawn", out _));
            var info = new byte[368];
            BitConverter.GetBytes(info.Length).CopyTo(info, 0);
            Check(Export<ProgramInfo>("libera_gpu_payload_program")(payload, (uint)index, info));
            Require(BitConverter.ToUInt32(info, 0) == 368 && (BitConverter.ToUInt32(info, 4) & (1u << 8)) != 0 &&
                BitConverter.ToUInt32(info, 360) == deaths && BitConverter.ToUInt32(info, 364) == ParticleSamples.GpuFireworksPerEvent,
                "LiberaGpuProgramInfo carries LIBERA_GPU_PROGRAM_HAS_EVENT_SPAWN, the set and K.");
        }
        finally { Export<Destroy>("libera_gpu_payload_destroy")(payload); }
        var brokenBytes = System.Text.Encoding.UTF8.GetBytes(broken);
        Require(read(containers, (ulong)containers.Length, brokenBytes, (ulong)brokenBytes.Length, render, (ulong)render.Length, 0, out _, message, (ulong)message.Length) != 0 &&
            System.Text.Encoding.UTF8.GetString(message).Contains("no GPU program of the scope publishes", StringComparison.Ordinal),
            "Core refuses an event spawn of an unpublished set: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));

        // Shapes the lowering does not take stay compile errors (the running count never reaches the CPU).
        Expect(() => SpawnableGroupPackage.Compile(WithPerEvent(graph, 2.5)), "K a whole number from 1 to 1024");
        Expect(() => SpawnableGroupPackage.Compile(WithPerEvent(graph, 2000)), "K a whole number from 1 to 1024");
        Require(GpuEventSpawnLowering.Read(GpuEventSpawnLowering.Bind(WithPerEvent(graph, 3), table).Nodes
            .Single(node => node.Name == ParticleSamples.GpuFireworksSparks))?.PerEvent == 3, "K comes from the Multiply.");

        RunTwin();
        Console.WriteLine("GPU event spawn: lowering, rejected shapes, Core load and PrepareSpawn twin passed.");
    }

    // The PrepareSpawn twin: CPU semantics (K children per event of the previous frame, event children first, host
    // children after them), the take flag (SpawnCount bit 31), the capacity cap and the dropped count.
    private static void RunTwin()
    {
        var state = GpuEventSpawn.InitialState(set: 3, perEvent: 24);
        Require(state[GpuEventSpawn.Set] == 3 && state[GpuEventSpawn.PerEvent] == 24, "Initial state holds the set and K.");
        GpuEventSpawn.Prepare(state, installedEvents: 2, spawnCount: 5 | GpuEventSpawn.TakeEvents, capacity: 512);
        Require(state[GpuEventSpawn.Start] == 0 && state[GpuEventSpawn.Count] == 53 && state[GpuEventSpawn.Head] == 53 &&
            state[GpuEventSpawn.Births] == 53 && state[GpuEventSpawn.Events] == 2, "2 events × 24 + 5 host children.");
        GpuEventSpawn.Prepare(state, installedEvents: 2, spawnCount: 1, capacity: 512);
        Require(state[GpuEventSpawn.Start] == 53 && state[GpuEventSpawn.Count] == 1 && state[GpuEventSpawn.Events] == 2,
            "A step without the take flag takes no events.");
        Require(state[GpuEventSpawn.Takes] == 1, "One step took events.");
        GpuEventSpawn.Prepare(state, installedEvents: 30, spawnCount: GpuEventSpawn.TakeEvents, capacity: 512);
        Require(state[GpuEventSpawn.Start] == 54 && state[GpuEventSpawn.Count] == 512 && state[GpuEventSpawn.Head] == 54 &&
            state[GpuEventSpawn.Dropped] == 30 * 24 - 512, "30 × 24 children are capped at the capacity; the rest are dropped.");
        Require(state[GpuEventSpawn.Births] == 53 + 1 + 512, "Births count every child.");
        var replay = GpuEventSpawn.InitialState(3, 24);
        foreach (var (events, count) in new[] { (2u, 5u | GpuEventSpawn.TakeEvents), (2u, 1u), (30u, GpuEventSpawn.TakeEvents) })
            GpuEventSpawn.Prepare(replay, events, count, 512);
        Require(replay.SequenceEqual(state), "The same events give the same ring.");
    }

    // The Sparks' Emission with K replaced by value.
    private static GraphSnapshot WithPerEvent(GraphSnapshot graph, double value) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Name != ParticleSamples.GpuFireworksSparks ? node : node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = node.ChildGraph.Nodes.Select(stage => !ParticleEmission.IsStage(stage.Kind) ? stage : stage with
                {
                    ChildGraph = stage.ChildGraph! with
                    {
                        Nodes = stage.ChildGraph.Nodes.Select(n => n.Kind.Value != "Multiply" ? n : n with
                        {
                            Parameters = [.. n.Parameters?.Where(p => p.Id is not ("a" or "b")) ?? [],
                                new NodeParameterSnapshot("a", "float", JsonSerializer.SerializeToElement(value)),
                                new NodeParameterSnapshot("b", "float", JsonSerializer.SerializeToElement(value))]
                        }).ToArray()
                    }
                }).ToArray()
            }
        }).ToArray()
    };

    private static IEnumerable<JsonElement> Programs(JsonElement element)
    {
        if (element.ValueKind == JsonValueKind.Object)
        {
            if (element.TryGetProperty("registerKernels", out _)) yield return element;
            foreach (var property in element.EnumerateObject())
                foreach (var nested in Programs(property.Value)) yield return nested;
        }
        else if (element.ValueKind == JsonValueKind.Array)
            foreach (var item in element.EnumerateArray())
                foreach (var nested in Programs(item)) yield return nested;
    }

    private static void Check(int result)
    {
        if (result != 0) throw new InvalidOperationException($"Native call failed: {result}.");
    }

    private static void Expect(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Expected a compile error containing: " + message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Read(byte[]? containers, ulong containerBytes, byte[] programs, ulong programBytes,
        byte[] render, ulong renderBytes, uint featureLevel, out nint payload, byte[] message, ulong messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ProgramInfo(nint payload, uint index, byte[] info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(nint payload);
}
