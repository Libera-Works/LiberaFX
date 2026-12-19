using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Gpu;
using LiberaGpu.UnrealExport;

// #139: a standalone .lfxgpu file is one GPU program delivery. The bytes LiberaGpu.UnrealExport writes, the committed
// Unreal fixture and the gpu_export_bundle delivery are read by Core's readGpuProgram (libera_gpu_payload_read_program)
// in the native library the Unreal importer uses; the old SourceExport bundle envelope is rejected.
internal static class GpuProgramExportTests
{
    private const int Ok = 0;
    private const uint KernelPacket = 2;     // LIBERA_GPU_VALUES_KERNEL_PACKET
    private const uint RendererGraph = 3;    // LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH

    [StructLayout(LayoutKind.Sequential)]
    private struct PayloadInfo
    {
        public uint StructSize, ContainerCount, ProgramCount, Fluid2DCount, Fluid3DCount;
    }

    // The leading members of LiberaGpuProgramInfo (Core copies min(structSize, its size)).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private unsafe struct ProgramInfo
    {
        public uint StructSize, Flags;
        public fixed byte NodeId[16];
        public uint Capacity, CustomFloatStride;
        public double SpawnRate;
        public fixed byte SpawnRateSource[16];
        public uint SpawnRateComponent, ResourceCount, RendererCount, TopologyDrawCount;
    }

    [DllImport("liberafx_native")]
    private static extern int libera_gpu_payload_read_program(byte[] delivery, ulong deliveryBytes, out IntPtr payload,
        byte[] message, ulong messageCapacity);
    [DllImport("liberafx_native")]
    private static extern void libera_gpu_payload_destroy(IntPtr payload);
    [DllImport("liberafx_native")]
    private static extern int libera_gpu_payload_info(IntPtr payload, ref PayloadInfo info);
    [DllImport("liberafx_native")]
    private static extern int libera_gpu_payload_program(IntPtr payload, uint program, ref ProgramInfo info);
    [DllImport("liberafx_native")]
    private static extern int libera_gpu_payload_values(IntPtr payload, uint which, uint owner, uint index, byte[] destination,
        ulong capacity, out ulong count);

    public static void Run()
    {
        string? repositoryRoot = null;
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var directory = new DirectoryInfo(start); directory is not null && repositoryRoot is null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) repositoryRoot = directory.FullName;
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY")))
            throw new InvalidOperationException("--gpu-program-export needs LIBERAFX_NATIVE_TEST_LIBRARY (a fresh liberafx_native).");

        DescriptorsOnlyWhenUsed(repositoryRoot!);

        // The exporter's default bindings: the packets, resource path and default Sprite Render Graph Core reads back.
        var program = GpuSamples.CreateEmitter() with { Resources = [new() { Id = "billboardTexture", Kind = ResourceKind.Texture2D }] };
        var bundle = UnrealGpuExporter.Compile(program, new Dictionary<string, string> { ["billboardTexture"] = "/Game/FX/T_Spark.T_Spark" });
        var bytes = Encoding.UTF8.GetBytes(UnrealGpuExporter.Serialize(bundle));
        ReadAndCheck("exported delivery", bytes, payload =>
        {
            var info = ReadProgram(payload);
            Check(info.Capacity == program.Capacity && info.ResourceCount == 1 && info.RendererCount == 1,
                "Core reads the exported capacity, resource and renderer");
            foreach (var kernel in bundle.RegisterKernels)
                Check(Values(payload, KernelPacket, kernel.Stage == KernelStage.Spawn ? 0u : 1u)
                    .SequenceEqual(Convert.FromBase64String(kernel.Base64)), $"Core reads the exported {kernel.Stage} packet");
            Check(Values(payload, RendererGraph, 0).SequenceEqual(Convert.FromBase64String(bundle.RendererBindings[0].RenderGraph!.Base64)),
                "Core reads the exported Render Graph");
        });

        // Explicit bindings (builtin:white, additive, size scale) as the white Unreal fixture is written.
        var renderId = GpuCompiler.Compile(program).Flow.Single(flow => flow.Kind == FlowKind.RenderSprite).Id;
        var white = UnrealGpuExporter.Compile(program, new Dictionary<string, string> { ["billboardTexture"] = "builtin:white" },
            [new(renderId, Material: "builtin:default-sprite-additive", SizeScale: 100)]);
        var whiteBytes = Encoding.UTF8.GetBytes(UnrealGpuExporter.Serialize(white));
        ReadAndCheck("explicit white delivery", whiteBytes, payload => Check(ReadProgram(payload).RendererCount == 1, "white renderer"));

        // The committed Unreal fixture is what the exporter writes today.
        if (repositoryRoot is null) throw new InvalidOperationException("Run --gpu-program-export from the repository.");
        var fixture = Path.Combine(repositoryRoot, "Runtime", "Integrations", "Unreal", "LiberaRuntimeForUnreal", "Source",
            "LiberaGpuRuntime", "Private", "Tests", "Fixtures", "white-emitter.lfxgpu");
        if (Environment.GetEnvironmentVariable("LIBERAFX_UPDATE_WHITE_FIXTURE") == "1")
            File.WriteAllBytes(fixture, whiteBytes);
        var fixtureBytes = File.ReadAllBytes(fixture);
        ReadAndCheck("committed white-emitter.lfxgpu", fixtureBytes, _ => { });
        Check(JsonNode.DeepEquals(JsonNode.Parse(fixtureBytes), JsonNode.Parse(whiteBytes)),
            "white-emitter.lfxgpu matches the exporter (regenerate it: --gpu-program-export with LIBERAFX_UPDATE_WHITE_FIXTURE=1)");

        // gpu_export_bundle returns the same delivery for a GPU Particle node (with programSequence and nodeId).
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var node = graph.CreateNode(new("GpuParticle"));
        var delivery = GpuProgramDeliveryService.Create(new GraphSnapshot([graph.CreateSnapshot().Nodes.Single(n => n.Id == node.Id)], []), 5).Single();
        ReadAndCheck("gpu_export_bundle delivery", Encoding.UTF8.GetBytes(JsonSerializer.Serialize(delivery, GpuParticleEditorService.Json)),
            payload =>
            {
                var info = ReadProgram(payload);
                unsafe { Check(new Guid(new ReadOnlySpan<byte>(info.NodeId, 16), bigEndian: true) == node.Id, "the delivery's nodeId"); }
            });

        OperatorNames(repositoryRoot, program, bytes);

        // The old source bundle envelope (kernels[].packet, textures[].objectPath) is not a program delivery.
        var old = JsonNode.Parse(bytes)!.AsObject();
        old["kernels"] = new JsonArray(bundle.RegisterKernels.Select(kernel => (JsonNode)new JsonObject
            { ["id"] = kernel.Id, ["stage"] = kernel.Stage.ToString(), ["packet"] = kernel.Base64 }).ToArray());
        old["textures"] = new JsonArray(new JsonObject { ["id"] = "billboardTexture", ["objectPath"] = "/Game/FX/T_Spark.T_Spark" });
        old.Remove("registerKernels");
        old.Remove("resourceAssetPaths");
        var message = new byte[512];
        var oldBytes = Encoding.UTF8.GetBytes(old.ToJsonString());
        var result = libera_gpu_payload_read_program(oldBytes, (ulong)oldBytes.Length, out var rejected, message, (ulong)message.Length);
        Check(result != Ok && rejected == IntPtr.Zero, "the old SourceExport bundle envelope is rejected");
        Console.WriteLine("GPU program export: exported, white and gpu_export_bundle deliveries read through Core; the old bundle envelope is rejected.");
    }

    // #318: an effect without GPU operators writes packets (its sprites' Render Graphs), but must not pay for building the
    // operators' descriptors. First in this process: they are built once.
    private static void DescriptorsOnlyWhenUsed(string repositoryRoot)
    {
        Check(!GpuOperationRegistry.Built, "nothing before this test uses a GPU operator's descriptor");
        var packages = Convert("ReferenceBeam");
        Check(packages.Any(package => Encoding.UTF8.GetString(package.Bytes).Contains("libera.nodes.gpu/", StringComparison.Ordinal)),
            "the effect writes GPU packets");
        Check(!GpuOperationRegistry.Built, "converting an effect without GPU operators does not build the operators' descriptors");
        Convert("GpuCurl100k");
        Check(GpuOperationRegistry.Built, "a GPU Particle's operators build them");

        IReadOnlyList<LiberaFx.Services.Assets.EnginePackageExport.EnginePackage> Convert(string name)
        {
            using var stream = new MemoryStream(File.ReadAllBytes(Path.Combine(repositoryRoot, "Assets", "Samples", name + ".lfxproj")));
            var project = LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            return LiberaFx.Services.Assets.EnginePackageExport.Compile(project.Graph, name);
        }
    }

    // #294: names in graphs and packages, and the refusals a user sees.
    private static void OperatorNames(string repositoryRoot, GpuProgram program, byte[] delivery)
    {
        foreach (var op in Enum.GetValues<GpuOp>())
            Check(GpuOperatorNames.TryParse(GpuOperatorNames.FullName(op), out var read, out _) && read == op, $"{op} has a full name");
        // An instruction and an authoring operator of one name are one operator: one number.
        foreach (var op in Enum.GetValues<GpuInstructionOpcode>())
            Check((uint)op < GpuBuiltInPack.Numbers && (!Enum.TryParse<GpuOp>(op.ToString(), out var authored) || (uint)authored == (uint)op),
                $"{op} keeps its number");
        var canonical = GpuCompiler.Serialize(program);
        Check(canonical.Contains("\"op\": \"libera.nodes.gpu/Constant\"", StringComparison.Ordinal), "graphs store full names");
        Check(!GpuOperatorNames.TryParse("studio.nodes.fx/Add", out _, out var problem) && problem.Contains("'studio.nodes.fx'", StringComparison.Ordinal),
            "a missing pack is named");

        // A package compiled against another instruction table is refused by Core, which names the pack.
        var table = GpuOperatorNames.Packs.Single().Table;
        var other = Encoding.UTF8.GetBytes(Encoding.UTF8.GetString(delivery).Replace($"\"table\":\"{table}\"", "\"table\":\"00000000\"", StringComparison.Ordinal));
        var message = new byte[1024];
        Check(libera_gpu_payload_read_program(other, (ulong)other.Length, out _, message, (ulong)message.Length) != Ok &&
            Encoding.UTF8.GetString(message).Contains("'libera.nodes.gpu' does not match this engine's shaders", StringComparison.Ordinal),
            "another instruction table is refused by pack name");

        // A project saved with bare names: the error gives the GPU Particle, its node, the name and the command.
        var sample = File.ReadAllText(Path.Combine(repositoryRoot, "Assets", "Samples", "GpuCurl100k.lfxproj"))
            .Replace("\"libera.nodes.gpu/", "\"", StringComparison.Ordinal);
        var shown = "";
        try
        {
            using var stream = new MemoryStream(Encoding.UTF8.GetBytes(sample));
            LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        }
        catch (InvalidDataException exception) { shown = exception.Message; }
        Check(shown.Contains("GPU Particle ", StringComparison.Ordinal) && shown.Contains("GPU node '", StringComparison.Ordinal) &&
            shown.Contains("has no pack name", StringComparison.Ordinal) && shown.Contains(GpuOperatorNames.ConvertCommand, StringComparison.Ordinal),
            $"a project with bare names says how to convert it: {shown}");
    }

    private static void ReadAndCheck(string what, byte[] bytes, Action<IntPtr> check)
    {
        var message = new byte[1024];
        var result = libera_gpu_payload_read_program(bytes, (ulong)bytes.Length, out var payload, message, (ulong)message.Length);
        Check(result == Ok, $"{what}: Core reads it ({result}: {Encoding.UTF8.GetString(message).TrimEnd('\0')})");
        try
        {
            var info = new PayloadInfo { StructSize = (uint)Marshal.SizeOf<PayloadInfo>() };
            Check(libera_gpu_payload_info(payload, ref info) == Ok && info.ProgramCount == 1 && info.ContainerCount == 0,
                $"{what}: one program, no scope");
            check(payload);
        }
        finally { libera_gpu_payload_destroy(payload); }
    }

    private static ProgramInfo ReadProgram(IntPtr payload)
    {
        var info = new ProgramInfo { StructSize = (uint)Marshal.SizeOf<ProgramInfo>() };
        Check(libera_gpu_payload_program(payload, 0, ref info) == Ok, "program info");
        return info;
    }

    private static byte[] Values(IntPtr payload, uint which, uint index)
    {
        var buffer = new byte[1 << 20];
        Check(libera_gpu_payload_values(payload, which, 0, index, buffer, (ulong)buffer.Length, out var count) == Ok, "values");
        return buffer[..(int)count];
    }

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("GPU program export: " + message);
    }
}
