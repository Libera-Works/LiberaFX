using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #150 the Light Renderer (docs/site/light-renderer.md), written by --visual-check-fixtures for Core's liberafx_lights_tests and the
/// engines: five still white particles at x = -3 to 1 m, each a light of brightness 2 and radius 3 m, of which 3 are lights at once.
/// lights.lfxp asks for engine lights, lights-fake.lfxp for fake ones; lights.nodes.txt has the particle's node id.
/// </summary>
internal static class LightsFixture
{
    public const int Count = 5, Maximum = 3;
    public const double Brightness = 2;

    public static void Write(string directory)
    {
        foreach (var (file, type) in new[] { ("lights", LightRenderer.Engine), ("lights-fake", LightRenderer.Fake) })
        {
            var graph = Graph(type, out var particle);
            GraphValidator.ValidateDocument(graph);
            File.WriteAllBytes(Path.Combine(directory, file + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            File.WriteAllLines(Path.Combine(directory, file + ".nodes.txt"), [$"Lights {particle:D}"]);
        }
    }

    public static GraphSnapshot Graph(string type, out Guid particle, int maximum = Maximum)
    {
        var owner = FinishFixtures.Node("OwnerMatrix");
        var lights = ScopeDrawsFixture.Cpu("Lights", LightRenderer.TypeName, 0, Count, 1);
        var child = lights.ChildGraph!;
        var card = child.Nodes.Single(node => LightRenderer.Is(node.Kind));
        var changed = card with
        {
            Parameters = [FinishFixtures.Parameter(LightRenderer.TypeParameter, "string", type), FinishFixtures.Parameter(LightRenderer.MaximumParameter, "int", maximum)]
        };
        changed = ScopeDrawsFixture.Output(changed, "color", FinishFixtures.Node("Color", FinishFixtures.Parameter("value", "color", new[] { 1.0, 1, 1, 1 })));
        changed = ScopeDrawsFixture.Output(changed, "brightness", FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", Brightness)));
        lights = lights with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => node.Id == card.Id ? changed : node)] } };
        particle = lights.Id;
        return new GraphSnapshot([owner, lights], [new(owner.Id, lights.Id, "emitterMatrix", "value")]) { AutoDestroyWhenIdle = false }.Alike();
    }
}
