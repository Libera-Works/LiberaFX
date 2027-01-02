using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #556 the Radial Blur Renderer (docs/design/post-process.md §10.2), written by --post-process-fixtures for Core's
/// liberafx_radial_blur_card_tests and the engines: three still particles at x = -2, -1 and 0 m, each a place of the blur with
/// strength 0.5, reach 2 m, length 0.4 and spin 30 degrees. radial-blur-cards.lfxp has them in the root, radial-blur-cards-group.lfxp in an
/// instance of a Spawnable Group. Neither has an Output Property.
/// </summary>
internal static class RadialBlurCardFixture
{
    public const int Count = 3;

    public static void Write(string directory)
    {
        foreach (var grouped in new[] { false, true })
        {
            var graph = Graph(grouped);
            GraphValidator.ValidateDocument(graph);
            File.WriteAllBytes(Path.Combine(directory, grouped ? "radial-blur-cards-group.lfxp" : "radial-blur-cards.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
    }

    public static GraphSnapshot Graph(bool grouped = false, bool depthTest = true)
    {
        var owner = FinishFixtures.Node("OwnerMatrix");
        var blasts = ScopeDrawsFixture.Cpu("Blasts", "CpuParticleRadialBlurRenderer", 0, Count, 1);
        var child = blasts.ChildGraph!;
        var card = child.Nodes.Single(node => RadialBlurRenderer.Is(node.Kind));
        var changed = card with { Parameters = [FinishFixtures.Parameter(RadialBlurRenderer.DepthTestParameter, "bool", depthTest)] };
        foreach (var (port, value) in new[] { ("strength", .5), ("reach", 2d), ("length", .4), ("spin", 30d) })
            changed = ScopeDrawsFixture.Output(changed, port, FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", value)));
        blasts = blasts with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => node.Id == card.Id ? changed : node)] } };
        if (!grouped)
            return new GraphSnapshot([owner, blasts], [new(owner.Id, blasts.Id, "emitterMatrix", "value")]) { AutoDestroyWhenIdle = false }.Alike();
        var read = FinishFixtures.Node(InstanceMatrixLowering.KindName);
        var group = FinishFixtures.Node("SpawnableGroup") with { Name = "Blasts", ChildGraph = new([read, blasts], [new(read.Id, blasts.Id, "emitterMatrix", "value")]) };
        var start = FinishFixtures.Node("OnStart");
        return new GraphSnapshot([owner, start, group],
            [new(start.Id, group.Id, "spawn", "then"), new(owner.Id, group.Id, InstanceMatrixLowering.PortId, "value")]) { AutoDestroyWhenIdle = false }.Alike();
    }
}
