using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Models.Commands;

namespace LiberaFx.Tests;

// #171 Decal Renderer (docs/site/decal-renderer.md): the CPU and Direct cards, the 'decal' draw descriptor with its
// Render Graph (position, xAxis, yAxis, zAxis, size, color) and Max angle, its use in the reference Explosion
// (scorch mark) and Magic Circle (ground glow), and the rejections (Procedural Material, Max angle out of range).
public static class DecalRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == DecalRenderer.TypeName);
        Require(definition.Card(RendererCardContext.CpuParticle)?.Name == "CPU Decal Renderer",
            "The Decal Renderer declares its cpuParticle card.");
        Require(definition.Card(RendererCardContext.DirectDraw)?.Name == "Direct Decal Renderer",
            "The Decal Renderer declares its directDraw card.");
        Require(definition.RenderGraph!.Outputs.Select(slot => slot.Id).Order()
                .SequenceEqual(["color", "position", "size", "xAxis", "yAxis", "zAxis"]),
            "The Decal Render Graph contract is position, xAxis, yAxis, zAxis, size and color.");

        // 1. A Direct Draw draws a decal.
        foreach (var (name, effect) in new[] { (DecalFixtures.ScorchName, DecalFixtures.Scorch()), (DecalFixtures.GlowName, DecalFixtures.GroundGlow()) })
        {
            var decals = Decals(effect).ToArray();
            Require(decals.Length == 1, $"{name} draws one decal: {decals.Length}.");
            var decal = decals[0];
            Require(decal.GetProperty("maxAngle").GetDouble() == DecalRenderer.DefaultMaxAngle &&
                decal.GetProperty("renderGraph").GetString() is { Length: > 0 },
                $"{name} packages its Max angle and Render Graph: {decal.GetRawText()}");
        }

        // 2. Max angle is packaged as authored and must lie in (0, 180].
        var graph = DecalFixtures.Scorch();
        Require(Decals(WithMaxAngle(graph, 60)).All(decal => decal.GetProperty("maxAngle").GetDouble() == 60), "Max angle 60 is packaged.");
        foreach (var bad in new[] { 0d, 181 })
            RequireRejected(() => SpawnableGroupPackage.Compile(WithMaxAngle(graph, bad)), "Max angle in (0, 180]",
                $"Max angle {bad}");

        // 3. A Procedural Material on the decal's Material pin is rejected: decals take an Engine Material.
        var direct = Scorch(graph);
        var materialInput = direct.ChildGraph!.Nodes.First(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial");
        var procedural = graph.Nodes.First(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "ProceduralMaterial");
        var wired = graph with
        {
            Connections = [.. graph.Connections, new(procedural.Id, direct.Id, CpuParticleSchema.PortId(materialInput.Id), "value")]
        };
        RequireRejected(() => SpawnableGroupPackage.Compile(wired), DecalRenderer.ProceduralMaterialUnsupported(
            direct.ChildGraph.Nodes.First(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == DecalRenderer.TypeName).Name),
            "A Procedural Material");

        Gpu();
        ReadsCamera();
    }

    // #285 a decal that reads the camera (docs/site/decal-renderer.md): it compiles on the CPU and the GPU with its view
    // dependence, it is no problem of the editor, and its card says that it follows one camera.
    private static void ReadsCamera()
    {
        var cpu = DrawOrderTests.CameraDecal(out var direct);
        Require(Decals(cpu).Single().GetProperty("viewDependent").GetUInt32() == (uint)ViewDependence.ViewRows,
            "A CPU decal that reads the Render View compiles and carries the view rows bit.");
        var gpu = DrawOrderTests.CameraGpuDecal(out var particle);
        var binding = JsonDocument.Parse(SpawnableGroupPackage.Compile(gpu).RootGpuPrograms).RootElement.GetProperty("programs")[0]
            .GetProperty("delivery").GetProperty("rendererBindings")[0];
        Require(binding.GetProperty("viewDependent").GetUInt32() == (uint)ViewDependence.ViewRows,
            "A GPU decal that reads the Render View carries the view rows bit.");
        foreach (var (graph, owner) in new[] { (cpu, direct), (gpu, particle) })
        {
            var renderer = owner.ChildGraph!.Nodes.Single(node => DrawOrder.IsRenderer(node.Kind) || GpuRenderGraph.IsRenderer(node.Kind));
            Require(CpuParticleCompilation.OneCamera(renderer) == ViewDependence.ViewRows &&
                CpuParticleCompilation.CameraProblem(renderer) is null, $"{owner.Name}: a decal that reads the camera is no camera problem.");
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(graph);
            var node = workspace.Nodes.Single(item => item.Id == owner.Id);
            Require(node.CardNote.Contains(renderer.Name, StringComparison.Ordinal) && !node.HasDiagnostics,
                $"{owner.Name} notes that its decal follows one camera, without a red frame: '{node.CardNote}' '{node.DiagnosticText}'.");
        }
        var inside = new GraphWorkspaceViewModel(new UndoRedoManager());
        inside.InitializeFromSnapshot(cpu);
        Require(inside.EnterGraph(inside.Nodes.Single(item => item.Id == direct.Id)) &&
            inside.Nodes.Single(item => DrawOrder.IsRenderer(item.Definition.Kind)).HasCardNote, "The Direct Decal card shows the note.");
        foreach (var (name, effect) in new[] { (DecalFixtures.ScorchName, DecalFixtures.Scorch()), (ParticleSamples.GpuDecalLights, ParticleSamples.Create(ParticleSamples.GpuDecalLights)) })
        {
            var plain = new GraphWorkspaceViewModel(new UndoRedoManager());
            plain.InitializeFromSnapshot(effect);
            Require(plain.Nodes.All(item => !item.HasCardNote), $"{name}: a decal that does not read the camera has no note.");
        }
    }

    // #175 (#171 on the GPU): the GPU Decal Renderer card, its "builtin:decal" binding (Render Graph contract, Max angle,
    // default decal material), the rejections, and Core reading the binding as a decal renderer (kind 3).
    private static void Gpu()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == GpuRenderGraph.DecalRendererName);
        Require(definition.Card(RendererCardContext.GpuParticle)?.Name == "GPU Decal Renderer" &&
            definition.Card(RendererCardContext.GpuParticle)!.Targets.SequenceEqual(["framebuffer"]),
            "The GPU Decal Renderer declares its gpuParticle card, framebuffer only.");
        var graph = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(ParticleSamples.Create(ParticleSamples.GpuDecalLights));
        GraphValidator.ValidateDocument(graph);
        var original = graph.Nodes.Single(node => node.Kind.Value == "GpuParticle");
        var gpu = original with { ChildGraph = GpuRenderGraph.Synchronize(original.ChildGraph, GpuParticleEditorService.ReadState(original)!, original.Id) };
        graph = graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == gpu.Id ? gpu : node)] };
        var renderer = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        Require(GraphNodeDefinition.Find(renderer.Kind)!.TypeName == GpuRenderGraph.DecalRendererName,
            "GpuDecalLights draws through a GPU Decal Renderer node.");
        var package = SpawnableGroupPackage.Compile(graph);
        var binding = JsonNode.Parse(JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0]
            .GetProperty("delivery").GetProperty("rendererBindings")[0].GetRawText())!;
        Require((string)binding["renderer"]! == "builtin:decal" && (string)binding["material"]! == "builtin:default-decal" &&
            (double)binding["decal"]!["maxAngle"]! == DecalRenderer.DefaultMaxAngle &&
            binding["renderGraph"]!["outputs"]!.AsArray().Select(output => (string)output!["id"]!).Order()
                .SequenceEqual(["color", "position", "size", "xAxis", "yAxis", "zAxis"]),
            "The GPU Decal Renderer packages builtin:decal, the default decal, Max angle and the decal contract: " + binding.ToJsonString());

        GraphSnapshot WithRendererParameter(string id, string type, object value)
        {
            var child = gpu.ChildGraph!;
            var changed = gpu with
            {
                ChildGraph = child with
                {
                    Nodes = [.. child.Nodes.Select(node => node.Id == renderer.Id
                        ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))] }
                        : node)]
                }
            };
            return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == gpu.Id ? changed : node)] };
        }
        var sixty = JsonNode.Parse(JsonDocument.Parse(SpawnableGroupPackage.Compile(WithRendererParameter("maxAngle", "float", 60d)).RootGpuPrograms)
            .RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetRawText())!;
        Require((double)sixty["decal"]!["maxAngle"]! == 60, "Max angle 60 is packaged on the GPU card.");
        foreach (var bad in new[] { 0d, 181 })
            RequireRejected(() => SpawnableGroupPackage.Compile(WithRendererParameter("maxAngle", "float", bad)), "Max angle in (0, 180]",
                $"GPU Max angle {bad}");
        RequireRejected(() => SpawnableGroupPackage.Compile(WithRendererParameter(ParticleMaterialBindings.ParameterId, "string",
                JsonSerializer.Serialize(new[] { new ParticleMaterialBinding(Guid.NewGuid(), "Age") }, new JsonSerializerOptions(JsonSerializerDefaults.Web)))),
            "Particle material links are not available on a Decal Renderer", "GPU particle material links");

        // Core reads the binding as a decal renderer with its Max angle.
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var read = Marshal.GetDelegateForFunctionPointer<PayloadRead>(NativeLibrary.GetExport(library, "libera_gpu_payload_read"));
        var info = Marshal.GetDelegateForFunctionPointer<RendererInfo>(NativeLibrary.GetExport(library, "libera_gpu_payload_renderer"));
        var destroy = Marshal.GetDelegateForFunctionPointer<Destroy>(NativeLibrary.GetExport(library, "libera_gpu_payload_destroy"));
        foreach (var (compiled, angle) in new[] { (package, 180d), (SpawnableGroupPackage.Compile(WithRendererParameter("maxAngle", "float", 45d)), 45d) })
        {
            var message = new byte[512];
            var programs = UnityGpuFixtureExport.ScopeBlock(compiled.RootGpuPrograms);
            var draws = SpawnableGroupPackageBinary.DrawBlock(compiled.RootRenderConfiguration);
            var result = read(programs, (ulong)programs.Length, draws, (ulong)draws.Length, 0, out var payload, message, (ulong)message.Length);
            Require(result == 0, "Core reads the GPU decal program: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
            var buffer = Marshal.AllocHGlobal(4096);
            try
            {
                for (var i = 0; i < 4096; i += 4) Marshal.WriteInt32(buffer, i, 0);
                Marshal.WriteInt32(buffer, 0, 4096);
                Require(info(payload, 0, 0, buffer) == 0, "Core returns the GPU decal renderer.");
                var size = Marshal.ReadInt32(buffer, 0);
                var kind = Marshal.ReadInt32(buffer, 4);
                // decalMaxAngle is followed by the #219 sprite fields (softDistance, cameraFadeStart, cameraFadeLength) and
                // #226 sortMethod, sortResolution, #285 viewDependent, reserved1, and #150 lightType, lightMaximum.
                var maxAngle = BitConverter.Int64BitsToDouble(Marshal.ReadInt64(buffer, size - 56));
                Require(kind == 3 && maxAngle == angle, $"Core reads a decal renderer (kind 3, Max angle {angle}): kind {kind}, {maxAngle}.");
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
                destroy(payload);
            }
        }
        Console.WriteLine("  GPU Decal Renderer: builtin:decal binding, Max angle, rejections, Core reads kind 3");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int PayloadRead(byte[] gpu, ulong gpuBytes, byte[] render, ulong renderBytes, uint featureLevel, out IntPtr payload, byte[] message, ulong messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int RendererInfo(IntPtr payload, uint program, uint renderer, IntPtr info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void Destroy(IntPtr payload);

    private static IEnumerable<JsonElement> Decals(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var scene = JsonDocument.Parse(package.RootRenderConfiguration);
        return scene.RootElement.TryGetProperty("cpuParticles", out var draws)
            ? draws.EnumerateArray().Where(draw => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "decal").Select(draw => draw.Clone()).ToArray()
            : [];
    }

    private static GraphNodeSnapshot Scorch(GraphSnapshot graph) =>
        graph.Nodes.Single(node => DirectDrawSchema.IsNode(node.Kind) && node.Name == DecalFixtures.ScorchName);

    private static GraphSnapshot WithMaxAngle(GraphSnapshot graph, double maxAngle)
    {
        var direct = Scorch(graph);
        var child = direct.ChildGraph!;
        var changed = direct with
        {
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == DecalRenderer.TypeName
                    ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != "maxAngle"),
                        new("maxAngle", "float", JsonSerializer.SerializeToElement(maxAngle))] }
                    : node)]
            }
        };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == direct.Id ? changed : node)] };
    }

    private static void RequireRejected(Action compile, string expected, string what)
    {
        try
        {
            compile();
        }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidOperationException($"{what} on a Decal Renderer must be rejected with '{expected}'.");
    }
}
