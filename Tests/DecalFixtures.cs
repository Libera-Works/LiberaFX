using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using static TestGraphs;

namespace LiberaFx.Tests;

/// <summary>One Direct Decal Renderer whose Render Graph size is a constant box in metres. ReferenceMagicCircle and ReferenceExplosion had them until #368.</summary>
internal static class DecalFixtures
{
    internal const string GlowName = "Ground glow";
    internal const string ScorchName = "Scorch mark";

    internal static GraphSnapshot GroundGlow() => Decal(GlowName, [3.6, 1, 3.6], [.5, 1.1, 2.4], 1e6);

    /// <summary>Fades over 6 seconds. A Procedural Material that nothing uses lies beside it.</summary>
    internal static GraphSnapshot Scorch() => Decal(ScorchName, [5, 2, 5], [.04, .03, .025], 6, material: true);

    /// <summary>#647 Tests/Engines/decal_angle.py: white, 2 m, and deep enough to reach the ground while its owner leans over.</summary>
    internal static GraphSnapshot Steep(double maxAngle) => Decal("Steep", [2, 3, 2], [1, 1, 1], 1e6, maxAngle: maxAngle);

    /// <summary>#647 Tests/Engines/decal_bright.py and decal_glow.py.</summary>
    internal static GraphSnapshot Grey(double light) => Decal("Grey", [2, 1, 2], [light, light, light], 1e6);

    /// <summary>#647 2 m of one colour; two of them make the fixtures of Tests/Engines/decal_order.py.</summary>
    internal static GraphSnapshot Flat(string name, double[] color) => Decal(name, [2, 1, 2], color, 1e6);

    private static GraphSnapshot Decal(string name, double[] size, double[] color, double fadeSeconds, bool material = false, double maxAngle = DecalRenderer.DefaultMaxAngle)
    {
        var root = new GraphBuilder();
        AddDecal(root, name, size, color, fadeSeconds, maxAngle);
        if (material) root.AddProcedural("ProceduralMaterial", "Look", ProceduralResourceSchema.Default("ProceduralMaterial"));
        return Place(root.Graph with { AutoDestroyWhenIdle = false }, name);
    }

    // #171 a decal projected down onto the ground at the effect origin: a Direct Decal Renderer whose box is size metres
    // (width, depth, length) and whose color fades out over fadeSeconds. No material: the engine's default decal look.
    private static void AddDecal(GraphBuilder root, string name, double[] size, double[] color, double fadeSeconds, double maxAngle)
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
        child = child with
        {
            Nodes = child.Nodes.Select(node => node.Id != card ? node : node with
            {
                ChildGraph = render,
                Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != "maxAngle"), new("maxAngle", "float", JsonSerializer.SerializeToElement(maxAngle))]
            }).ToArray()
        };
        var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), fadeSeconds, color));
    }
}
