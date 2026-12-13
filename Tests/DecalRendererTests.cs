using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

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

        // 1. The reference effects draw a decal through a Direct Draw.
        foreach (var (sample, name) in new[] { ("ReferenceExplosion", "Scorch mark"), ("ReferenceMagicCircle", "Ground glow") })
        {
            var decal = Decals(ParticleSamples.Create(sample)).SingleOrDefault();
            Require(decal.ValueKind == JsonValueKind.Object, $"{sample} draws one decal ({name}).");
            Require(decal.GetProperty("maxAngle").GetDouble() == DecalRenderer.DefaultMaxAngle &&
                decal.GetProperty("renderGraph").GetString() is { Length: > 0 },
                $"{sample}'s decal packages its Max angle and Render Graph: {decal.GetRawText()}");
        }

        // 2. Max angle is packaged as authored and must lie in (0, 180].
        var graph = ParticleSamples.Create("ReferenceExplosion");
        Require(Decals(WithMaxAngle(graph, 60)).Single().GetProperty("maxAngle").GetDouble() == 60, "Max angle 60 is packaged.");
        foreach (var bad in new[] { 0d, 181 })
            RequireRejected(() => SpawnableGroupPackage.Compile(WithMaxAngle(graph, bad)), "Max angle in (0, 180]",
                $"Max angle {bad}");

        // 3. A Procedural Material on the decal's Material pin is rejected: decals take an Engine Material.
        var direct = Scorch(graph);
        var materialInput = direct.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial");
        var procedural = graph.Nodes.First(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "ProceduralMaterial");
        var wired = graph with
        {
            Connections = [.. graph.Connections, new(procedural.Id, direct.Id, CpuParticleSchema.PortId(materialInput.Id), "value")]
        };
        RequireRejected(() => SpawnableGroupPackage.Compile(wired), DecalRenderer.ProceduralMaterialUnsupported(
            direct.ChildGraph.Nodes.Single(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == DecalRenderer.TypeName).Name),
            "A Procedural Material");
    }

    private static IEnumerable<JsonElement> Decals(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var scene = JsonDocument.Parse(package.RootRenderConfiguration);
        return scene.RootElement.TryGetProperty("cpuParticles", out var draws)
            ? draws.EnumerateArray().Where(draw => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "decal").Select(draw => draw.Clone()).ToArray()
            : [];
    }

    private static GraphNodeSnapshot Scorch(GraphSnapshot graph) =>
        graph.Nodes.Single(node => DirectDrawSchema.IsNode(node.Kind) && node.Name == "Scorch mark");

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
