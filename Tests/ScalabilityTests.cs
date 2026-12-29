using LiberaFx.Converter.Gpu;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Mcp;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #109 stage 1 (docs/design/scalability.md): the Scalability node compiles its five tier values into the program,
// and the platform profile parses through the C ABI the engines use.
internal static class ScalabilityTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Parse(byte[] text, uint length, out ulong profile, byte[] error, uint capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Release(ulong profile);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Limit(ulong profile, uint limit, byte tier, out ulong value, out byte found);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int DefaultTier(ulong profile, out byte tier, out byte found);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int GraphQuality(IntPtr graph, byte availability, byte tier, byte source, ulong serial);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);

    private static readonly double[] RenderTierValues = [0.5, 1, 2, 4, 8];

    public static void Run()
    {
        // Compile: a Scalability node feeding Add carries Low..Cinematic as constants.
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var scalability = graph.CreateNode(new("Scalability"));
        var tier = graph.CreateNode(new("QualityTier"));
        var add = graph.CreateNode(GraphNodeKind.Add);
        foreach (var (id, value) in new[] { ("low", 11.5), ("medium", 22.5), ("high", 33.5), ("ultra", 44.5), ("cinematic", 55.5) })
        {
            var task = LiberaFxMcpTools.SetParameter(new ActiveGraphProvider(graph), scalability.Id.ToString(), id, JsonSerializer.SerializeToElement(value));
            Dispatcher.UIThread.RunJobs();
            task.GetAwaiter().GetResult();
        }
        if (!graph.TryConnectNodes(scalability, add, out var error, targetPortId: "a", sourcePortId: "value") ||
            !graph.TryConnectNodes(tier, add, out error, targetPortId: "b", sourcePortId: "value"))
            throw new Exception(error);
        var bytes = VfxProgram.Compile(graph.CreateSnapshot()).ToBinary();
        foreach (var expected in new[] { 11.5, 22.5, 33.5, 44.5, 55.5 })
            if (!Contains(bytes, BitConverter.GetBytes((float)expected))) // #144: constants are binary32
                throw new Exception($"Scalability value {expected} is missing from the compiled program.");

        // Profile through the C ABI.
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var parse = Export<Parse>("libera_runtime_profile_parse");
        var release = Export<Release>("libera_runtime_profile_release");
        var limit = Export<Limit>("libera_runtime_profile_limit");
        var defaultTier = Export<DefaultTier>("libera_runtime_profile_default_tier");
        var text = Encoding.UTF8.GetBytes("[profile]\nname = Handheld\ndefaultTier = Medium\n[limits]\nmaxCpuParticles = 20000\n[tier.Low]\nmaxCpuParticles = 8000\n");
        var message = new byte[256];
        if (parse(text, (uint)text.Length, out var profile, message, (uint)message.Length) != 0)
            throw new Exception("Profile parse failed: " + Encoding.UTF8.GetString(message).TrimEnd('\0'));
        if (limit(profile, 4, 0, out var low, out var lowFound) != 0 || lowFound != 1 || low != 8000 ||
            limit(profile, 4, 2, out var high, out _) != 0 || high != 20000 ||
            limit(profile, 6, 2, out _, out var fluidFound) != 0 || fluidFound != 0 ||
            defaultTier(profile, out var tierValue, out var tierFound) != 0 || tierFound != 1 || tierValue != 1)
            throw new Exception("Profile limits read back wrong.");
        if (release(profile) != 0 || release(profile) == 0) throw new Exception("Profile release is not single-use.");
        var bad = Encoding.UTF8.GetBytes("[limits]\nmaxEffects = lots\n");
        if (parse(bad, (uint)bad.Length, out _, message, (uint)message.Length) != 1 ||
            !Encoding.UTF8.GetString(message).StartsWith("line 2:", StringComparison.Ordinal))
            throw new Exception("A bad profile must fail with its line number.");
        // Editor tier preview (#146): option 0 = the game's tier (-1), then the project's used tiers by their names.
        var savedTiers = QualityLevels.Tiers;
        try
        {
            QualityLevels.Tiers = QualityLevels.DefaultTiers;
            var playback = new EditorPlayback();
            if (playback.Snapshot.QualityTier != -1 || playback.QualityOptions.Count != 6)
                throw new Exception("Tier preview must start at the game's tier.");
            playback.Quality = 4;
            if (playback.Snapshot.QualityTier != 3) throw new Exception("Tier preview Ultra must send tier 3.");
            playback.Quality = 9;
            if (playback.Quality != 4) throw new Exception("An out-of-range tier preview must be ignored.");
            QualityLevels.Tiers = [new("Low", false), new("Medium"), new("High"), new("Epic"), new("Cinematic", false)];
            var named = new EditorPlayback();
            var options = named.QualityOptions;
            if (options.Count != 4 || options[3] != "Epic") throw new Exception("The preview must list the project's used tier names.");
            named.Quality = 3;
            if (named.Snapshot.QualityTier != 3) throw new Exception("A renamed tier must still send its slot index.");
        }
        finally { QualityLevels.Tiers = savedTiers; }
        // GPU programs: the Scalability op lowers to the qualityTier uniform (slot 22), and the MCP description lists both.
        var gpuUpdate = LiberaFx.Converter.Gpu.GpuDsl.Compile("@Rotation = scalability(1, 2, 3, 4, 5);", "update", LiberaFx.Converter.Gpu.KernelStage.Update);
        var gpuSample = LiberaFx.Converter.Gpu.GpuSamples.CreateEmitter();
        var gpuCompiled = LiberaFx.Converter.Gpu.GpuCompiler.Compile(gpuSample with { Kernels = [gpuSample.Kernels[0], gpuUpdate] });
        if (!gpuCompiled.RegisterKernels.Single(k => k.Stage == LiberaFx.Converter.Gpu.KernelStage.Update).Instructions.Any(i =>
                i.Opcode == LiberaFx.Converter.Gpu.GpuInstructionOpcode.ReadUniform && i.Aux == (uint)LiberaFx.Converter.Gpu.GpuUniformSlot.QualityTier))
            throw new Exception("GPU Scalability must read the quality tier uniform.");
        var describe = GpuParticleMcpTools.Describe();
        if (!describe.Contains("\"Scalability\"", StringComparison.Ordinal) || !describe.Contains("qualityTier", StringComparison.Ordinal))
            throw new Exception("gpu_describe must list Scalability and qualityTier.");
        VerifyRenderGraphs(Export<GraphCreate>("libera_render_graph_create"), Export<GraphDestroy>("libera_render_graph_destroy"),
            Export<GraphQuality>("libera_render_graph_set_quality"), Export<GraphEvaluate>("libera_render_graph_evaluate"));
        Console.WriteLine("Scalability: tier values compiled (CPU, GPU, Render Graphs); Render Graphs follow the tier; profile parsed, limits per tier, errors with line numbers.");
    }

    // Render Graphs (#109): a Scalability node drives the sprite size. CPU: the native evaluator returns the tier's value
    // after libera_render_graph_set_quality (High without one). GPU: the render kernel reads render uniform 22.
    private static void VerifyRenderGraphs(GraphCreate create, GraphDestroy destroy, GraphQuality quality, GraphEvaluate evaluate)
    {
        var cpu = RenderGraphCompilation.Compile(ScalableRenderer(GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleSpriteDraw").Kind));
        var size = cpu.Outputs.Single(output => output.Id == "size").Offset;
        var created = create(cpu.Binary, (ulong)cpu.Binary.Length, out var graph);
        if (created != 0) throw new Exception($"The Scalability Render Graph did not load ({created}).");
        try
        {
            var particle = new byte[160]; // RenderParticle: position, velocity, color, size, age, life, id, rotation, orientation (#127).
            foreach (var (offset, value) in new[] { (48, 1.0), (56, 1.0), (64, 1.0), (72, 1.0), (80, 1.0), (88, 1.0) })
                BitConverter.TryWriteBytes(particle.AsSpan(offset), value);
            var output = new double[cpu.Stride];
            double Size()
            {
                if (evaluate(graph, particle, 1, IntPtr.Zero, 0, output) != 0) throw new Exception("Render Graph evaluation failed.");
                return output[size];
            }
            if (Size() != RenderTierValues[2]) throw new Exception("A Render Graph without a quality snapshot must read High.");
            for (var tier = 0; tier < 5; tier++)
                if (quality(graph, 1, (byte)tier, 0, (ulong)tier) != 0 || Size() != RenderTierValues[tier])
                    throw new Exception($"The Render Graph must follow tier {tier} ({output[size]}).");
            if (quality(graph, 2, 0, 0, 9) != 0 || Size() != RenderTierValues[2]) throw new Exception("An unknown tier must read High.");
            if (quality(graph, 9, 0, 0, 10) == 0) throw new Exception("An invalid quality snapshot must be rejected.");
        }
        finally
        {
            destroy(graph);
        }
        // Ease's easing type is one more constant input; its value-type record must list it or the graph does not load.
        // #448: the shape Speeds is a node of its own there, with the two speeds instead of the type.
        foreach (var (type, endSpeed, wanted) in new[] { (0, 0.0, 0.25), (EaseSchema.Speeds, 0.0, 0.15625), (EaseSchema.Speeds, 2.0, 0.0625) })
        {
            var eased = RenderGraphCompilation.Compile(EasedRenderer(GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleSpriteDraw").Kind, type, endSpeed));
            var easedSize = eased.Outputs.Single(output => output.Id == "size").Offset;
            var easedCreated = create(eased.Binary, (ulong)eased.Binary.Length, out var easedGraph);
            if (easedCreated != 0) throw new Exception($"A Render Graph with Ease {type} did not load ({easedCreated}).");
            try
            {
                var particle = new byte[160];
                var output = new double[eased.Stride];
                if (evaluate(easedGraph, particle, 1, IntPtr.Zero, 0, output) != 0 || Math.Abs(output[easedSize] - wanted) > 1e-7)
                    throw new Exception($"Ease {type} of 0.25 must give {wanted} ({output[easedSize]}).");
            }
            finally
            {
                destroy(easedGraph);
            }
        }

        var gpu = GpuRenderGraph.Compile(ScalableRenderer(GpuRenderGraph.SpriteRendererKind), new GpuEditorState());
        var packet = Convert.FromBase64String(gpu.Base64);
        var reads = LiberaFx.Converter.Gpu.GpuPacketReader.Instructions(packet).Count(instruction =>
            instruction.Opcode == LiberaFx.Converter.Gpu.GpuInstructionOpcode.ReadUniform &&
            instruction.Aux == (uint)LiberaFx.Converter.Gpu.GpuUniformSlot.QualityTier);
        if (reads != 1) throw new Exception("A GPU Render Graph Scalability must read render uniform 22 once.");
    }

    /// <summary>A renderer whose Render Graph sizes sprites by an Ease of 0.25.</summary>
    internal static GraphNodeSnapshot EasedRenderer(GraphNodeKind kind, int type, double endSpeed)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        var graph = RenderGraphSchema.CreateDefault(kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var easeDefinition = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "Ease");
        var vectorDefinition = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "ScalarToVector2");
        var ease = new GraphNodeSnapshot(Guid.NewGuid(), easeDefinition.Kind, easeDefinition.Name, 0, 0, easeDefinition.PortType, easeDefinition.PortCategory,
            Parameters: [new NodeParameterSnapshot("t", "float", JsonSerializer.SerializeToElement(0.25)),
                new NodeParameterSnapshot("type", easeDefinition.Parameters.Single(p => p.Id == "type").Type, JsonSerializer.SerializeToElement(type)),
                .. type == EaseSchema.Speeds ? [new NodeParameterSnapshot(EaseSchema.EndSpeed, "float", JsonSerializer.SerializeToElement(endSpeed))] : Array.Empty<NodeParameterSnapshot>()]);
        var vector = new GraphNodeSnapshot(Guid.NewGuid(), vectorDefinition.Kind, vectorDefinition.Name, 0, 0, vectorDefinition.PortType, vectorDefinition.PortCategory);
        var child = graph with
        {
            Nodes = [.. graph.Nodes, ease, vector],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                new(ease.Id, vector.Id, "a", "value"), new(vector.Id, output.Id, "size", null)]
        };
        return new GraphNodeSnapshot(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child);
    }

    /// <summary>A renderer whose Render Graph sizes sprites by Scalability (0.5, 1, 2, 4, 8); also the Core fixture.</summary>
    internal static GraphNodeSnapshot ScalableRenderer(GraphNodeKind kind)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        var graph = RenderGraphSchema.CreateDefault(kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        GraphNodeSnapshot Node(string typeName, params (string Id, double Value)[] values)
        {
            var node = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == typeName);
            return new GraphNodeSnapshot(Guid.NewGuid(), node.Kind, node.Name, 0, 0, node.PortType, node.PortCategory,
                Parameters: values.Length == 0 ? null : values.Select(item => new NodeParameterSnapshot(item.Id,
                    node.Parameters.Single(parameter => parameter.Id == item.Id).Type, JsonSerializer.SerializeToElement(item.Value))).ToArray());
        }
        var scalability = Node("Scalability", ("low", RenderTierValues[0]), ("medium", RenderTierValues[1]), ("high", RenderTierValues[2]),
            ("ultra", RenderTierValues[3]), ("cinematic", RenderTierValues[4]));
        var vector = Node("ScalarToVector2");
        var child = graph with
        {
            Nodes = [.. graph.Nodes, scalability, vector],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                new(scalability.Id, vector.Id, "a", "value"), new(vector.Id, output.Id, "size", null)]
        };
        return new GraphNodeSnapshot(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child);
    }

    private static bool Contains(byte[] haystack, byte[] needle)
    {
        for (var i = 0; i + needle.Length <= haystack.Length; i++)
            if (haystack.AsSpan(i, needle.Length).SequenceEqual(needle)) return true;
        return false;
    }
}
