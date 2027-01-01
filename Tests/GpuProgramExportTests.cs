using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Gpu;
using LiberaFx.Tests;

// #139: the GPU programs of a scope as the exporters write them are read by Core in the native library that the engines use, with the
// packets, resources and bindings they were written with. Another instruction table and a block of an older tool (JSON) are refused by name.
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
        public uint Capacity, ParticleLayout;
        public double SpawnRate;
        public fixed byte SpawnRateSource[16];
        public uint SpawnRateComponent, ResourceCount, RendererCount, TopologyDrawCount;
    }

    [DllImport("liberafx_native")]
    private static extern int libera_gpu_payload_read(byte[] gpu, ulong gpuBytes, byte[]? renderConfiguration, ulong renderConfigurationBytes,
        uint featureLevel, out IntPtr payload, byte[] message, ulong messageCapacity);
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

        // A GPU Particle with a texture: what Core reads back is what was compiled.
        var program = GpuSamples.CreateEmitter() with { Resources = [new() { Id = "billboardTexture", Kind = ResourceKind.Texture2D }] };
        var written = UnityGpuFixtureExport.Payload("emitter", program);
        var delivery = JsonNode.Parse(written)!["programs"]![0]!["delivery"]!;
        Check((string)delivery["metadata"]!["contentHash"]! == GpuCompiler.Compile(program).ContentHash &&
            (string)delivery["metadata"]!["purpose"]! == "SourceExport" && !(bool)delivery["metadata"]!["runtimeExecuted"]! &&
            (string)delivery["resourceAssetPaths"]!["billboardTexture"]! == "builtin:white", "the program's hash, purpose and texture path");
        Read("exported program", UnityGpuFixtureExport.ScopeBlock(written), payload =>
        {
            var info = ReadProgram(payload);
            Check(info.Capacity == program.Capacity && info.ResourceCount == 1 && info.RendererCount == 1,
                "Core reads the exported capacity, resource and renderer");
            foreach (var kernel in delivery["registerKernels"]!.AsArray())
                Check(Values(payload, KernelPacket, (string)kernel!["stage"]! == "Spawn" ? 0u : 1u)
                    .SequenceEqual(Convert.FromBase64String((string)kernel["base64"]!)), $"Core reads the exported {kernel["stage"]} packet");
            Check(Values(payload, RendererGraph, 0).SequenceEqual(Convert.FromBase64String((string)delivery["rendererBindings"]![0]!["renderGraph"]!["base64"]!)),
                "Core reads the exported Render Graph");
        });

        // gpu_export_bundle returns the same delivery for a GPU Particle node (with programSequence and nodeId).
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var node = graph.CreateNode(new("GpuParticle"));
        var bundle = GpuProgramDeliveryService.Create(new GraphSnapshot([graph.CreateSnapshot().Nodes.Single(n => n.Id == node.Id)], []), 5).Single();
        Read("gpu_export_bundle delivery", UnityGpuFixtureExport.ScopeBlock(JsonSerializer.SerializeToUtf8Bytes(
                new { version = 1, programs = new[] { new { nodeId = node.Id, delivery = bundle } } }, GpuParticleEditorService.Json)),
            payload =>
            {
                var info = ReadProgram(payload);
                unsafe { Check(new Guid(new ReadOnlySpan<byte>(info.NodeId, 16), bigEndian: true) == node.Id, "the delivery's nodeId"); }
            });

        OperatorNames(repositoryRoot!, program, written);

        Refused(written, "export the effect again", "a block of an older tool (JSON) is refused");
        Console.WriteLine("GPU program export: a package's program and the gpu_export_bundle delivery read through Core; a JSON block of an older tool is refused.");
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
            using var stream = new MemoryStream(File.ReadAllBytes(Path.Combine(repositoryRoot, "Editor", "Assets", "Samples", name + ".lfxproj")));
            var project = LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            return LiberaFx.Services.Assets.EnginePackageExport.Compile(project.Graph, name);
        }
    }

    // #294: names in graphs and packages, and the refusals a user sees.
    private static void OperatorNames(string repositoryRoot, GpuProgram program, byte[] programs)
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
        Refused(UnityGpuFixtureExport.ScopeBlock(Encoding.UTF8.GetBytes(Encoding.UTF8.GetString(programs)
                .Replace($"\"table\":\"{table}\"", "\"table\":\"00000000\"", StringComparison.Ordinal))),
            "'libera.nodes.gpu' does not match this engine's shaders", "another instruction table is refused by pack name");

        // A project saved with bare names of operators opens: the step that makes a Particle card of the kernels (#562) knows both.
        var sample = File.ReadAllText(Path.Combine(repositoryRoot, "Tests", "PastAssets", "GpuCurl100k", "GpuCurl100k.lfxproj"));
        LiberaFx.Models.Graph.GraphSnapshot Opened(string text)
        {
            using var stream = new MemoryStream(Encoding.UTF8.GetBytes(text));
            return LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        }
        var named = Opened(sample);
        Check(named.Nodes.Any(LiberaFx.Models.Graph.RunsOnSetting.OnGpu) && SavedGraph.Same(named, Opened(sample.Replace("\"libera.nodes.gpu/", "\"", StringComparison.Ordinal))),
            "a project with bare names of operators gives the same card");
    }

    private static void Refused(byte[] block, string reason, string what)
    {
        var message = new byte[1024];
        var result = libera_gpu_payload_read(block, (ulong)block.Length, null, 0, 0, out var payload, message, (ulong)message.Length);
        Check(result != Ok && payload == IntPtr.Zero && Encoding.UTF8.GetString(message).Contains(reason, StringComparison.Ordinal), what);
    }

    /// <summary>Core reads the GPU block of a scope that has one program; check gets the payload.</summary>
    internal static void Read(string what, byte[] block, Action<IntPtr> check)
    {
        var message = new byte[1024];
        var result = libera_gpu_payload_read(block, (ulong)block.Length, null, 0, 0, out var payload, message, (ulong)message.Length);
        Check(result == Ok, $"{what}: Core reads it ({result}: {Encoding.UTF8.GetString(message).TrimEnd('\0')})");
        try
        {
            var info = new PayloadInfo { StructSize = (uint)Marshal.SizeOf<PayloadInfo>() };
            Check(libera_gpu_payload_info(payload, ref info) == Ok && info.ProgramCount == 1 && info.ContainerCount == 1,
                $"{what}: one program in one scope");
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
