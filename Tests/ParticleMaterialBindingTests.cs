using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

internal static class ParticleMaterialBindingTests
{
    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
    private static NodeParameterSnapshot Param(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var d = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), d.Kind, d.Name, 0, 0, d.PortType, d.PortCategory, Parameters: parameters);
    }

    internal static void Run()
    {
        var read = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Scroll", ParameterWidth = 2 };
        var material = Node("ProceduralMaterial", Param("proceduralState", "proceduralState",
            ProceduralResourceSchema.Encode(new() { Operations = [read], OutputRegister = 1 })));
        var system = Node("CpuParticle") with { ChildGraph = CpuParticleSchema.CreateChild(new("CpuParticle")) };
        var child = system.ChildGraph!;
        var first = child.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var second = first with { Id = Guid.NewGuid() };
        var boundary = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        GraphNodeSnapshot Link(GraphNodeSnapshot draw, string channels) => draw with
        {
            Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
                [new(read.Id, "Custom", 0, channels)]))]
        };
        first = Link(first, "XZ"); second = Link(second, "WY");
        var spawn = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
        // All raw lanes may already be in use; links must not allocate another named buffer.
        spawn = spawn with { ChildGraph = spawn.ChildGraph! with
        {
            Nodes = spawn.ChildGraph!.Nodes.Select(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleAttributesOutput"
                ? n with { Parameters = [Param("customCount", "int", 16)] } : n).ToArray()
        } };
        system = system with { ChildGraph = child with
        {
            Nodes = child.Nodes.Select(n => n.Id == first.Id ? first : n.Id == spawn.Id ? spawn : n).Append(second).ToArray(),
            Connections = [.. child.Connections, new(boundary.Id, second.Id, "material", "value")]
        } };
        var snapshot = new GraphSnapshot([material, system], [new(material.Id, system.Id, CpuParticleSchema.PortId(boundary.Id), "value")]);
        var package = SpawnableGroupPackage.Compile(snapshot);
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var draws = render.RootElement.GetProperty("cpuParticles").EnumerateArray().ToArray();
        Require(draws.Length == 2 && draws[0].GetProperty("proceduralMaterial").GetGuid() != draws[1].GetProperty("proceduralMaterial").GetGuid(),
            "Two renderers sharing one Material must retain independent links.");
        foreach (var (draw, channels) in draws.Zip(new[] { new[] { 8, 10 }, new[] { 11, 9 } }))
        {
            var resource = render.RootElement.GetProperty("proceduralResources").EnumerateArray()
                .Single(r => r.GetProperty("nodeId").GetGuid() == draw.GetProperty("proceduralMaterial").GetGuid());
            var values = resource.GetProperty("recipe").GetProperty("operations")[0].GetProperty("values");
            Require(values[3].GetInt32() == 1 && values[4].GetInt32() == channels[0] && values[5].GetInt32() == channels[1],
                "Renderer swizzles must be baked into shared pixel operations.");
            var definition = Convert.FromBase64String(resource.GetProperty("definition").GetString()!);
            Require(BitConverter.ToSingle(definition, 64 + 3 * 4) == 1 && BitConverter.ToSingle(definition, 64 + 4 * 4) == channels[0],
                "Native PFX1 definitions must contain the renderer mapping too.");
            var block = resource.GetProperty("inputs").EnumerateArray().Single(i => i.GetProperty("id").GetString() == ProceduralResourceSchema.Port(read.Id, 1));
            Require(block.GetProperty("defaults")[0].GetInt32() == channels[0], "Retained input defaults must not overwrite the mapping.");
        }
        var roundtrip = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(snapshot))!;
        Require(GraphSnapshot.ContentEquals(snapshot, roundtrip), "Renderer links must persist in project snapshots.");
        var renamed = material with { Parameters = [Param("proceduralState", "proceduralState", ProceduralResourceSchema.Encode(
            new() { Operations = [read with { ParameterName = "Renamed" }], OutputRegister = 1 }))] };
        SpawnableGroupPackage.Compile(snapshot with { Nodes = [renamed, system] });
        Require(ParticleMaterialBindings.Channels(new(read.Id, "Age", 0, "XX"), 2).SequenceEqual(new[] { 1, 1 }), "Scalar attributes can broadcast.");
        try { ParticleMaterialBindings.Channels(new(read.Id, "Age", 0, "XY"), 2); throw new Exception("Invalid scalar swizzle accepted."); }
        catch (InvalidDataException) { }
        VerifyGpu(material, read.Id);
        VerifyUi(snapshot, system.Id, first.Id, read.Id);
        Console.WriteLine("Renderer material links: independent swizzles, native definitions, GPU delivery, rename, UI editing and Undo passed.");
    }

    private static void VerifyGpu(GraphNodeSnapshot material, Guid parameter)
    {
        var state = new GpuEditorState();
        state = state with { ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white") };
        var flow = state.Program.Flow.Single(f => f.Kind == LibraGpu.Core.FlowKind.RenderBillboard);
        var gpu = Node("GpuParticle", new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)),
            new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null, [new(parameter, "Custom", 0, "XZ")], flow.Id)));
        var package = SpawnableGroupPackage.Compile(new([material, gpu], [new(material.Id, gpu.Id, "proceduralMaterial", "value")]));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        var materialId = programs.RootElement.GetProperty("programs")[0].GetProperty("unreal").GetProperty("rendererBindings")[0].GetProperty("proceduralMaterial").GetGuid();
        Require(render.RootElement.GetProperty("proceduralResources").EnumerateArray().Any(r => r.GetProperty("nodeId").GetGuid() == materialId),
            "GPU deliveries must reference their specialized Material in the same render configuration.");
        if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_FIXTURES") is { } output)
        {
            var spawn = LibraGpu.Core.GpuDsl.Compile("""
                @Position = float3(0, 0, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 5;
                @Size = float2(0.8, 0.8);
                @Color = float4(1, 1, 1, 1);
                @Custom2 = 0.75;
                """, "spawn", LibraGpu.Core.KernelStage.Spawn);
            var update = LibraGpu.Core.GpuDsl.Compile("@Velocity = float3(0, 0, 0);", "update", LibraGpu.Core.KernelStage.Update);
            var gpuState = state with { Program = state.Program with
            {
                Capacity = 8, InitialBurst = 0, SpawnRate = 0, Kernels = [spawn, update]
            } };
            var scalar = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Brightness" };
            var gpuMaterial = Node("ProceduralMaterial", Param("proceduralState", "proceduralState",
                ProceduralResourceSchema.Encode(new() { Operations = [scalar], OutputRegister = 1 })));
            var gpuNode = gpu with { Parameters = [Param("burstCount", "float", 1d), new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(gpuState, GpuParticleEditorService.Json)),
                new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null, [new(scalar.Id, "Custom", 0, "Z")], flow.Id))] };
            var compiled = GpuParticleEditorService.Compile(gpuState);
            File.WriteAllText(Path.Combine(output, "GpuRendererLinked.compute"), compiled.EmitUnityCompute().Text);
            File.WriteAllText(Path.Combine(output, "GpuRendererLinked.json"), compiled.ExportMetadataJson(LibraGpu.Core.ShaderFormat.UnityCompute));
            File.WriteAllText(Path.Combine(output, "GpuRendererLinked.node.txt"), gpuNode.Id.ToString("D"));
            var start = Node("OnStart");
            var sequence = Node("Sequence");
            var delay = Node("Delay", Param("seconds", "float", 5d));
            File.WriteAllBytes(Path.Combine(output, "GpuRendererLinked.lfxp"), SpawnableGroupPackageBinary.Serialize(
                SpawnableGroupPackage.Compile(new GraphSnapshot([gpuMaterial, gpuNode, start, sequence, delay],
                    [new(gpuMaterial.Id, gpuNode.Id, "proceduralMaterial", "value"), new(start.Id, sequence.Id, "signal", "then"),
                        new(sequence.Id, gpuNode.Id, "burstTrigger", "then_0"), new(sequence.Id, delay.Id, "signal", "then_1")])
                    { AutoDestroyWhenIdle = false })));
        }
    }

    private static void VerifyUi(GraphSnapshot snapshot, Guid systemId, Guid drawId, Guid parameterId)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()); graph.InitializeFromSnapshot(snapshot);
        Require(graph.EnterGraph(graph.GetNode(systemId)), "CPU flow must open.");
        var panel = new ParticleMaterialBindingsView(graph, drawId);
        var window = new Window { Content = panel, Width = 680, Height = 560 };
        try
        {
            window.Show(); Dispatcher.UIThread.RunJobs();
            var details = panel.GetVisualDescendants().OfType<Expander>().Last(); details.IsExpanded = true;
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            var source = panel.GetVisualDescendants().OfType<ComboBox>().First();
            source.SelectedIndex = 2; // Age
            Dispatcher.UIThread.RunJobs();
            Require(ParticleMaterialBindings.Read(graph.GetNode(drawId).Parameters).Single().Attribute == "Age", "The renderer card must save attribute selection.");
            graph.History.Undo(); Dispatcher.UIThread.RunJobs();
            Require(ParticleMaterialBindings.Read(graph.GetNode(drawId).Parameters).Single().Components == "XZ", "Undo must restore the prior source and swizzle.");
            var context = ParticleMaterialBindingAuthoring.Resolve(graph.CreateSnapshot(), drawId)!;
            Require(context.Parameters.Single().Id == parameterId, "The card must resolve the Material outside the CPU child graph.");
            if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_UI_PROOF") is { } output)
            {
                Directory.CreateDirectory(output); window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize(680, 560)); bitmap.Render(panel);
                bitmap.Save(Path.Combine(output, "renderer-material-links.png"), PngBitmapEncoderOptions.Default);
            }
        }
        finally { window.Close(); }
    }
}
