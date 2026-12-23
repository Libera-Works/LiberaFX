using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

/// <summary>One Direct Decal Renderer whose Render Graph size is a constant box in metres. ReferenceMagicCircle and ReferenceExplosion had them until #368.</summary>
internal static class DecalFixtures
{
    internal const string GlowName = "Ground glow";
    internal const string ScorchName = "Scorch mark";

    internal static GraphSnapshot GroundGlow() => Decal(GlowName, [3.6, 1, 3.6], [.5, 1.1, 2.4], 1e6);

    /// <summary>Fades over 6 seconds. A Procedural Material that nothing uses lies beside it.</summary>
    internal static GraphSnapshot Scorch() => Decal(ScorchName, [5, 2, 5], [.04, .03, .025], 6, material: true);

    private static GraphSnapshot Decal(string name, double[] size, double[] color, double fadeSeconds, bool material = false)
    {
        var root = new Builder();
        AddDecal(root, name, size, color, fadeSeconds);
        if (material) root.AddProcedural("ProceduralMaterial", "Look", ProceduralResourceSchema.Default("ProceduralMaterial"));
        return Place(root.Graph with { AutoDestroyWhenIdle = false }, name);
    }

    // #171 a decal projected down onto the ground at the effect origin: a Direct Decal Renderer whose box is size metres
    // (width, depth, length) and whose color fades out over fadeSeconds. No material: the engine's default decal look.
    private static void AddDecal(Builder root, string name, double[] size, double[] color, double fadeSeconds)
    {
        var child = DirectDrawSchema.CreateDecalChild(out var card, out _);
        var render = child.Nodes.Single(node => node.Id == card).ChildGraph!;
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var sizeDefinition = GraphNodeDefinition.All.Single(item => item.Kind.Value == "FloatX3");
        var sizeNode = new GraphNodeSnapshot(Guid.NewGuid(), sizeDefinition.Kind, name + " size", 600, 300,
            sizeDefinition.PortType, sizeDefinition.PortCategory,
            Parameters: [new("value", "vector3", JsonSerializer.SerializeToElement(size))]);
        render = render with
        {
            Nodes = [.. render.Nodes, sizeNode],
            Connections = [.. render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "size")),
                new(sizeNode.Id, output.Id, "size")]
        };
        child = child with { Nodes = child.Nodes.Select(node => node.Id == card ? node with { ChildGraph = render } : node).ToArray() };
        var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), fadeSeconds, color));
    }
}
