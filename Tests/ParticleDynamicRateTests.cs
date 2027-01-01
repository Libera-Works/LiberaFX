using System.Buffers.Binary;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;

namespace LiberaFx.Tests;

// The low-level lowering fixtures deliberately bypass editor pin validation;
// authoring assertions separately ensure that the unfinished pins stay hidden.
internal static class ParticleDynamicRateTests
{
    public static void Run()
    {
        VerifyCpuPackage();
        VerifyGpuPackage();
        VerifyHistory(RunsOnSetting.Cpu, "rate");
        VerifyHistory(RunsOnSetting.Gpu, "spawnRate");
    }

    private static void VerifyCpuPackage()
    {
        var source = Float();
        var graph = BundledSamples.Open("CpuFountain");
        var emitter = graph.Nodes.Single(n => CpuParticleSchema.IsContainer(n.Kind));
        var unchanged = SpawnableGroupPackage.Compile(graph);
        Require(BinaryPrimitives.ReadUInt32LittleEndian(unchanged.CpuPrograms) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "Unconnected CPU payload uses the one CPU package version.");
        // The wire gives the rate in place of the Emission graph that the file has.
        var bare = graph with { Nodes = [.. graph.Nodes.Select(node => node.Id != emitter.Id ? node : node with { ChildGraph = emitter.ChildGraph! with
            { Nodes = [.. emitter.ChildGraph.Nodes.Where(inner => !ParticleEmission.IsStage(inner.Kind))] } })] };
        var connected = Connect(bare, source, emitter, "rate");
        var unoptimized = CpuParticleCompilation.Lower(connected, null,
            new VfxCompileOptions { OptimizeCpuParticleKernels = false }).Payload;
        Require(BinaryPrimitives.ReadUInt32LittleEndian(unoptimized) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "Connected CPU payload uses the one CPU package version.");
        var draft = unchanged with { CpuPrograms = unoptimized, DynamicEmissionKeepAlive = true };
        var encoded = SpawnableGroupPackageBinary.Serialize(draft);
        Require(BinaryPrimitives.ReadUInt16LittleEndian(encoded.AsSpan(4)) == LiberaFx.Models.FormatVersions.SpawnablePackageBinary, "Dynamic package uses the one container version.");
        var optimized = CpuParticleCompilation.Lower(connected, null, new VfxCompileOptions()).Payload;
        Require(optimized.AsSpan(80, 20).SequenceEqual(unoptimized.AsSpan(80, 20)),
            "CPU optimization must preserve the rate binding.");
        var restored = SpawnableGroupPackageBinary.Deserialize(encoded);
        Require(restored.DynamicEmissionKeepAlive && restored.CpuPrograms.SequenceEqual(unoptimized),
            "CPU rate package did not round-trip.");
    }

    private static void VerifyGpuPackage()
    {
        var source = Float();
        var graph = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(BundledSamples.Open("GpuCurl100k"));
        var gpu = graph.Nodes.Single(n => n.KindDomain == "GpuParticle");
        var connected = Connect(graph, source, gpu, "spawnRate");
        var render = RenderProgramBindings.CreateSceneForPackage(connected, 0);
        var programs = GpuProgramDeliveryService.CreateExecutablePayload(connected);
        using var configuration = JsonDocument.Parse(render);
        var binding = configuration.RootElement.GetProperty("gpuSpawnRates").EnumerateArray().Single();
        Require(binding.GetProperty("nodeId").GetGuid() == gpu.Id &&
            binding.GetProperty("sourceNodeId").GetGuid() == source.Id &&
            binding.GetProperty("sourceComponent").GetInt32() == 0, "GPU rate binding is incorrect.");
        using var payload = JsonDocument.Parse(programs);
        var program = payload.RootElement.GetProperty("programs").EnumerateArray().Single();
        var metadata = program.GetProperty("delivery").GetProperty("metadata");
        Require(metadata.GetProperty("version").GetInt32() == LiberaFx.Models.FormatVersions.GpuMetadata &&
            metadata.GetProperty("dynamicSpawnRate").GetBoolean() &&
            metadata.TryGetProperty("particleStride", out _), "GPU dynamic-rate metadata is incomplete.");
        var baseline = SpawnableGroupPackage.Compile(graph);
        var draft = baseline with { RootRenderConfiguration = render, RootGpuPrograms = programs, DynamicEmissionKeepAlive = true };
        var restored = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(draft));
        Require(restored.DynamicEmissionKeepAlive && SpawnablePackageBinaryTests.SameRender(restored.RootRenderConfiguration, render) &&
            SpawnablePackageBinaryTests.SameGpu(restored.RootGpuContainers, restored.RootGpuPrograms, draft.RootGpuContainers, programs), "GPU rate package did not round-trip.");
    }

    private static void VerifyHistory(int runsOn, string pin)
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var source = graph.CreateNode(GraphNodeKind.Float);
        var target = graph.CreateNode(new GraphNodeKind("CpuParticle"));
        graph.SetParameter(target, RunsOnSetting.ParameterId, JsonSerializer.SerializeToElement(runsOn));
        target = graph.GetNode(target.Id);
        graph.EnterGraph(target);
        graph.EnterGraph(graph.Nodes.Single(n => ParticleEmission.IsStage(n.Definition.Kind)));
        var emissionInput = graph.CreateNode(new GraphNodeKind("GroupInputFloat")).Id;
        graph.NavigateToGraph(0);
        target = graph.GetNode(target.Id);
        source = graph.GetNode(source.Id);
        var provider = new ActiveGraphProvider(graph);
        using var ports = JsonDocument.Parse(Complete(LiberaFxMcpTools.DescribeNodePorts(provider, target.Id.ToString())));
        Require(!ports.RootElement.GetProperty("inputPorts").EnumerateArray().Any(port =>
            port.GetProperty("id").GetString() == pin), "MCP must not expose the unfinished rate pin.");
        var before = graph.CreateSnapshot();
        Require(!graph.TryConnectNodes(source, target, out _, pin), "Unfinished rate pin must reject connections.");
        var mcpRejected = false;
        try { Complete(LiberaFxMcpTools.ConnectNodes(provider, source.Id.ToString(), target.Id.ToString(), pin)); }
        catch (McpException) { mcpRejected = true; }
        Require(mcpRejected, "MCP must reject the unfinished rate pin.");
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Rejected connection changed the graph.");
        Complete(LiberaFxMcpTools.ConnectNodes(provider, source.Id.ToString(), target.Id.ToString(), ParticleEmission.PortId(emissionInput)));
        var connected = graph.CreateSnapshot();
        var saved = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(connected))!;
        Require(GraphSnapshot.ContentEquals(connected, saved), "Existing connection did not serialize.");
        using (var stream = new MemoryStream())
        {
            var files = new ProjectFileService();
            Complete(files.SaveAsync(stream, graph));
            stream.Position = 0;
            var project = Complete(files.LoadAsync(stream));
            Require(SavedGraph.Same(connected, project.Graph), "Project save/load changed an existing connection.");
        }
        Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Existing connection undo failed.");
        Require(history.Redo() && GraphSnapshot.ContentEquals(connected, graph.CreateSnapshot()), "Existing connection redo failed.");
    }

    private static GraphNodeSnapshot Float()
    {
        var definition = GraphNodeDefinition.Core.Single(n => n.Kind == GraphNodeKind.Float);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType,
            definition.PortCategory, Parameters: [new("value", "float", JsonSerializer.SerializeToElement(12.5))]);
    }

    private static GraphSnapshot Connect(GraphSnapshot graph, GraphNodeSnapshot source, GraphNodeSnapshot target, string pin) =>
        graph with { Nodes = graph.Nodes.Append(source).ToArray(),
            Connections = graph.Connections.Append(new GraphConnectionSnapshot(source.Id, target.Id, pin)).ToArray() };

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static T Complete<T>(Task<T> task)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromSeconds(10));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("Particle rate MCP operation timed out.");
        return task.GetAwaiter().GetResult();
    }
}
