using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #150 Light Renderer (docs/site/light-renderer.md): the CPU and Direct cards, the 'light' draw of a package with its Render Graph
// (position, color, brightness, radius), Light type and Engine lights at once, the rejections, and a light that reads the camera.
public static class LightRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == LightRenderer.TypeName);
        Require(definition.Card(RendererCardContext.CpuParticle)?.Name == "CPU Light Renderer" &&
            definition.Card(RendererCardContext.DirectDraw)?.Name == "Direct Light Renderer", "The Light Renderer declares its two cards.");
        Require(definition.RenderGraph!.Outputs.Select(slot => slot.Id).SequenceEqual(["position", "color", "brightness", "radius"]),
            "The Light Render Graph contract is position, color, brightness and radius.");

        // A new card: a fake light, 8 engine lights at once where there are none, framebuffer only.
        var direct = Direct(out _);
        GraphValidator.ValidateDocument(direct);
        var draw = Lights(direct).Single();
        Require(draw.GetProperty("lightType").GetString() == LightRenderer.Fake && draw.GetProperty("maxLights").GetInt32() == LightRenderer.DefaultMaximum &&
            draw.GetProperty("renderGraph").GetString() is { Length: > 0 } && !draw.TryGetProperty("viewDependent", out _) &&
            draw.GetProperty("target").GetProperty("kind").GetString() == "framebuffer", "A new Direct Light packages its defaults: " + draw.GetRawText());

        // The settings as authored, and their limits.
        foreach (var (type, maximum) in new[] { (LightRenderer.Engine, 1), (LightRenderer.Fake, LightRenderer.MaximumLights) })
        {
            draw = Lights(LightsFixture.Graph(type, out _, maximum)).Single();
            Require(draw.GetProperty("lightType").GetString() == type && draw.GetProperty("maxLights").GetInt32() == maximum, $"{type}, {maximum} are packaged.");
        }
        Rejected(() => Lights(LightsFixture.Graph("spot", out _)), "Light type must be");
        foreach (var bad in new[] { 0, LightRenderer.MaximumLights + 1 })
            Rejected(() => Lights(LightsFixture.Graph(LightRenderer.Engine, out _, bad)), "from 1 to 4096");

        // The sample lights its surroundings with the heads of its trails.
        Require(Lights(ParticleSamples.Create(ParticleSamples.CpuTrailLights)).Count == 1, "CpuTrailLights has one Light Renderer.");
        ReadsCamera();
        Gpu();
        Console.WriteLine("PASS Light Renderer: cards, package, limits, camera, sample, GPU card");
    }

    // The card of GPU particles: the same settings and the same contract, in a "builtin:light" binding.
    private static void Gpu()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == LightRenderer.GpuTypeName);
        var cpu = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == LightRenderer.TypeName);
        Require(definition.Card(RendererCardContext.GpuParticle)?.Targets.SequenceEqual(["framebuffer"]) == true &&
            definition.RenderGraph!.Outputs.Select(slot => (slot.Id, slot.PortType)).SequenceEqual(cpu.RenderGraph!.Outputs.Select(slot => (slot.Id, slot.PortType))),
            "GPU particles have the same light card, with the same outputs.");
        foreach (var (type, maximum) in new[] { (LightRenderer.Engine, 3), (LightRenderer.Fake, LightRenderer.MaximumLights) })
        {
            var graph = LightsFixture.GpuGraph(type, out _, maximum);
            GraphValidator.ValidateDocument(graph);
            var programs = SpawnableGroupPackage.Compile(graph).RootGpuPrograms;
            var binding = JsonDocument.Parse(programs).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0];
            Require(binding.GetProperty("renderer").GetString() == "builtin:light" && binding.GetProperty("material").GetString() == "builtin:light" &&
                binding.GetProperty("light").GetProperty("lightType").GetString() == type && binding.GetProperty("light").GetProperty("maxLights").GetInt32() == maximum &&
                binding.GetProperty("renderGraph").GetProperty("outputs").EnumerateArray().Select(output => output.GetProperty("id").GetString()).Order()
                    .SequenceEqual(["brightness", "color", "position", "radius"]), $"GPU {type}, {maximum} are packaged: " + binding.GetRawText());
        }
        Rejected(() => SpawnableGroupPackage.Compile(LightsFixture.GpuGraph("spot", out _)), "Light type must be");
        Rejected(() => SpawnableGroupPackage.Compile(LightsFixture.GpuGraph(LightRenderer.Engine, out _, 0)), "from 1 to 4096");
    }

    // As a decal (#285): it compiles with its view dependence, it is no problem of the editor, and its card says that it follows one camera.
    private static void ReadsCamera()
    {
        var graph = Direct(out var card, camera: true);
        var draw = graph.Nodes.Single(node => node.Kind == DirectDrawSchema.Kind);
        Require(Lights(graph).Single().GetProperty("viewDependent").GetUInt32() == (uint)ViewDependence.ViewRows, "A light that reads the Render View carries the view rows bit.");
        var renderer = draw.ChildGraph!.Nodes.Single(node => node.Id == card);
        Require(CpuParticleCompilation.OneCamera(renderer) == ViewDependence.ViewRows && CpuParticleCompilation.CameraProblem(renderer) is null,
            "A light that reads the camera is no camera problem.");
        foreach (var (snapshot, noted) in new[] { (graph, true), (Direct(out _), false) })
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(snapshot);
            var node = workspace.Nodes.Single(item => item.Definition.Kind == DirectDrawSchema.Kind);
            Require(!node.HasDiagnostics && node.HasCardNote == noted && (!noted || node.CardNote.Contains("light", StringComparison.OrdinalIgnoreCase)),
                $"Only a light that reads the camera has the note: '{node.CardNote}' '{node.DiagnosticText}'.");
        }
    }

    internal static GraphSnapshot Direct(out Guid card, bool camera = false)
    {
        var owner = FinishFixtures.Node("OwnerMatrix");
        var child = DirectDrawSchema.CreateLightChild(out var light);
        if (camera) child = child with { Nodes = [.. child.Nodes.Select(node => node.Id == light ? DrawOrderTests.CameraScaleRenderer(node, "radius") : node)] };
        card = light;
        var draw = FinishFixtures.Node(DirectDrawSchema.KindName) with { Name = "Light", ChildGraph = child };
        return new([owner, draw], [new(owner.Id, draw.Id, "drawMatrix", "value")]);
    }

    private static List<JsonElement> Lights(GraphSnapshot graph)
    {
        using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration);
        return [.. scene.RootElement.GetProperty("cpuParticles").EnumerateArray()
            .Where(draw => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "light").Select(draw => draw.Clone())];
    }

    private static void Rejected(Action compile, string expected)
    {
        try
        {
            compile();
        }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidOperationException($"A Light Renderer must be rejected with '{expected}'.");
    }
}
