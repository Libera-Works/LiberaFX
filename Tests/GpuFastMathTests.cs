using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #252: the Fast math ops (FSin family, GPU opcodes 70-76, #144) on the whole path a user takes: a GPU particle whose
// Update uses every Fast op and whose sprite Render Graph uses every Fast node compiles for every backend and Core
// loads the package (the LGPK simulation and Render-stage validators). The GPU results themselves are the canonical
// math references every engine checks (GpuSamples.CreateMathProbe; Unreal LiberaGpuRuntimeTests, Godot gpu_canonical,
// Unity LiberaGpuMathNoiseVerification), and the C# twin matches Core's functions (FastMathTwinTests).
internal static class GpuFastMathTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Read(byte[]? containers, ulong containerBytes, byte[] programs, ulong programBytes,
        byte[] render, ulong renderBytes, out nint payload, byte[] message, ulong messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(nint payload);

    private static readonly GpuInstructionOpcode[] FastOpcodes =
    [
        GpuInstructionOpcode.FSin, GpuInstructionOpcode.FCos, GpuInstructionOpcode.FTan, GpuInstructionOpcode.FExp,
        GpuInstructionOpcode.FLog, GpuInstructionOpcode.FAtan2, GpuInstructionOpcode.FPow
    ];

    public static void Run()
    {
        foreach (var backend in new[] { GpuBackendCapabilities.Unreal, GpuBackendCapabilities.Unity, GpuBackendCapabilities.Godot })
            Require(FastOpcodes.All(backend.Opcodes.Contains), $"{backend.Id} runs the Fast ops (opcodes 70-76).");

        var package = SpawnableGroupPackage.Compile(Graph());
        var programs = System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms);
        var packets = Packets(JsonDocument.Parse(programs).RootElement).ToArray();
        var used = packets.SelectMany(GpuPacketReader.Instructions).Select(instruction => (uint)instruction.Opcode).ToHashSet();
        Require(FastOpcodes.All(opcode => used.Contains((uint)opcode)),
            "The Update kernel and the Render Graph carry every Fast opcode: " + string.Join(",", used.Order()));

        var render = RenderPackets(JsonDocument.Parse(programs).RootElement)
            .SelectMany(GpuPacketReader.Instructions).Select(instruction => (uint)instruction.Opcode).ToHashSet();
        Require(FastOpcodes.All(opcode => render.Contains((uint)opcode)),
            "The Render Graph packet carries every Fast opcode: " + string.Join(",", render.Order()));

        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var result = Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host);
            Require(result == 0, $"Core loads a GPU particle that uses the Fast ops (result {result}).");
            Require(Export<Release>("libera_spawnable_host_release")(host) == 0, "release");
            // The engines read the scope's GPU programs through Core (libera_gpu_payload_read): the LGPK kernel and
            // Render-stage validators run here.
            var containers = JsonSerializer.SerializeToUtf8Bytes(package.RootGpuContainers,
                new JsonSerializerOptions(JsonSerializerDefaults.Web) { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } });
            var configuration = package.RootRenderConfiguration;
            var message = new byte[512];
            result = Export<Read>("libera_gpu_payload_read")(containers, (ulong)containers.Length, package.RootGpuPrograms,
                (ulong)package.RootGpuPrograms.Length, configuration, (ulong)configuration.Length, out var payload, message, (ulong)message.Length);
            Require(result == 0, "Core reads the Fast-op programs: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
            Export<Destroy>("libera_gpu_payload_destroy")(payload);
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("GPU Fast math: every backend, the Update kernel and the Render Graph, and Core's load passed.");
    }

    private static GraphSnapshot Graph()
    {
        var spawn = GpuDsl.Compile("""
            @Position = float3(particleId * 0.1, 0, 0);
            @Velocity = float3(0, 1, 0);
            @Lifetime = 2;
            @Size = float2(0.1, 0.1);
            @Color = float4(0.25, 0.5, 0.75, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            let a = @Color;
            let b = float4(0.5, 2, -2, 0);
            @Color = fsin(a) + fcos(a) + ftan(a) + fexp(a) + flog(a + float4(1, 1, 1, 1)) + fatan2(a, b) + fpow(a, b);
            @Position = @Position + @Velocity * deltaTime;
            """, "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter(64) with { Id = "fastMath", InitialBurst = 8, SpawnRate = 0, Kernels = [spawn, update] };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var particle = Definition("GpuParticle");
        var step = program.Flow.Single(flow => flow.Kind == FlowKind.RenderSprite).Id;
        var child = new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 8), Renderer(step)], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        var node = new GraphNodeSnapshot(Guid.NewGuid(), particle.Kind, "Fast", 0, 0, particle.PortType, particle.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: child);
        return new GraphSnapshot([node], []);
    }

    // A GPU sprite whose size is FPow(FAtan2(FLog(FExp(FTan(FCos(FSin(normalized age))))), 1), 1) as (s, s): the
    // particle input keeps the chain from folding to a constant.
    private static GraphNodeSnapshot Renderer(string step)
    {
        var definition = Definition(GpuRenderGraph.SpriteRendererName);
        var graph = RenderGraphSchema.CreateDefault(definition.Kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var chain = new[] { "FSin", "FCos", "FTan", "FExp", "FLog", "FAtan2", "FPow" }
            .Select(kind => Node(kind, kind, ("a", "float", 0.5), ("b", "float", 1.0))).ToArray();
        var widen = Node("ScalarToVector2", "size");
        var edges = graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size").ToList();
        edges.Add(new(particle.Id, chain[0].Id, "a", "normalizedAge"));
        for (var index = 1; index < chain.Length; index++) edges.Add(new(chain[index - 1].Id, chain[index].Id, "a", "value"));
        edges.Add(new(chain[^1].Id, widen.Id, "a", "value"));
        edges.Add(new(widen.Id, output.Id, "size", null));
        graph = graph with { Nodes = [.. graph.Nodes, .. chain, widen], Connections = edges };
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Fast sprite", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuRenderGraph.FlowIdParameter, "string", JsonSerializer.SerializeToElement(step))], ChildGraph: graph);
    }

    private static GraphNodeSnapshot Node(string kind, string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = Definition(kind);
        var known = definition.Parameters.Select(parameter => parameter.Id).ToHashSet();
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Where(parameter => known.Contains(parameter.Id)).Select(parameter => new NodeParameterSnapshot(
                parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
    }

    private static GraphNodeDefinition Definition(string kind) => GraphNodeDefinition.All.Single(item =>
        item.Kind.Value == kind || (item.TypeName == kind && item.Namespace == "LiberaFx"));

    // Every LGPK packet of the programs: kernel packets and Render Graph packets (Base64 strings that decode to "LGPK").
    private static IEnumerable<byte[]> Packets(JsonElement element)
    {
        switch (element.ValueKind)
        {
            case JsonValueKind.Object:
                foreach (var property in element.EnumerateObject())
                    foreach (var packet in Packets(property.Value)) yield return packet;
                break;
            case JsonValueKind.Array:
                foreach (var item in element.EnumerateArray())
                    foreach (var packet in Packets(item)) yield return packet;
                break;
            case JsonValueKind.String when element.GetString() is { Length: > 64 } text && text.StartsWith("TEdQSw", StringComparison.Ordinal):
                yield return Convert.FromBase64String(text);
                break;
        }
    }

    // The Render-stage packets: the "base64" of every "renderGraph".
    private static IEnumerable<byte[]> RenderPackets(JsonElement element)
    {
        if (element.ValueKind == JsonValueKind.Object)
        {
            foreach (var property in element.EnumerateObject())
            {
                if (property.NameEquals("renderGraph") && property.Value.ValueKind == JsonValueKind.Object &&
                    property.Value.TryGetProperty("base64", out var text))
                    yield return Convert.FromBase64String(text.GetString()!);
                else
                    foreach (var packet in RenderPackets(property.Value)) yield return packet;
            }
        }
        else if (element.ValueKind == JsonValueKind.Array)
            foreach (var item in element.EnumerateArray())
                foreach (var packet in RenderPackets(item)) yield return packet;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
