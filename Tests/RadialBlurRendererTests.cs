using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #556 Radial Blur Renderer (docs/design/post-process.md §10.2): the CPU and Direct cards, the 'radialBlur' draw of a package, a new card's
// values against those of the Output Properties, and the sample. Where a camera sees the places is Core's (RadialBlurCardTests.cpp).
public static class RadialBlurRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == RadialBlurRenderer.TypeName);
        Require(definition.Card(RendererCardContext.CpuParticle)?.Name == "CPU Radial Blur Renderer" &&
            definition.Card(RendererCardContext.DirectDraw)?.Name == "Direct Radial Blur Renderer", "The Radial Blur Renderer declares its two cards.");

        // The same values as the Output Properties; AtScreenCenter makes no sense for a particle, and the depth test is a setting of the card.
        var outputs = definition.RenderGraph!.Outputs;
        var properties = PostProcessModules.Properties.Where(item => item.Module == "RadialBlur").Select(item => item.Parameter)
            .Except(["Center", "AtScreenCenter", "DepthTest"]).Order(StringComparer.Ordinal);
        Require(outputs.Skip(1).Select(slot => char.ToUpperInvariant(slot.Id[0]) + slot.Id[1..]).Order(StringComparer.Ordinal).SequenceEqual(properties),
            "The outputs of the Radial Blur Renderer are the values of PostProcess.RadialBlur.");
        double Default(string id) => outputs.Single(slot => slot.Id == id).Default.Value![0];
        Require(Default("strength") == 1 && Default("reach") == RadialBlurRenderer.DefaultReach, "A new card blurs its surroundings, not the whole screen.");

        var child = DirectDrawSchema.CreateRadialBlurChild(out _);
        var owner = FinishFixtures.Node("OwnerMatrix");
        var direct = FinishFixtures.Node(DirectDrawSchema.KindName) with { Name = "Blur", ChildGraph = child };
        var graph = new GraphSnapshot([owner, direct], [new(owner.Id, direct.Id, "drawMatrix", "value")]);
        GraphValidator.ValidateDocument(graph);
        var draw = Blurs(graph).Single();
        Require(draw.GetProperty("depthTest").GetBoolean() && draw.GetProperty("renderGraph").GetString() is { Length: > 0 } &&
            draw.GetProperty("target").GetProperty("kind").GetString() == "framebuffer", "A new Direct Radial Blur packages its defaults: " + draw.GetRawText());
        Require(!Blurs(RadialBlurCardFixture.Graph(depthTest: false)).Single().GetProperty("depthTest").GetBoolean(), "The depth test can be switched off.");
        Require(Blurs(ParticleSamples.Create(ParticleSamples.BlastFieldName)).Count == 2, "BlastField has a card for the big and one for the small blasts.");
        Console.WriteLine("PASS Radial Blur Renderer: cards, outputs, package, sample");
    }

    private static List<JsonElement> Blurs(GraphSnapshot graph)
    {
        using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration);
        return [.. scene.RootElement.GetProperty("cpuParticles").EnumerateArray()
            .Where(draw => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "radialBlur").Select(draw => draw.Clone())];
    }
}
