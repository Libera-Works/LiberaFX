using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #647: two decals on one floor cover each other as the Draw Stack and the Global Order say (Tests/Engines/decal_order.py), and a decal draws in the
// Render View of its effect (Tests/Engines/decal_view.py).
public static partial class DrawOrderTests
{
    /// <summary>
    /// decal-stack-&lt;last&gt;.lfxp: a red and a green decal of 2 m at one place, last says which one the Draw Stack has last. decal-global.lfxp: green is
    /// last, and the Global Order of red is 1. decal-gpu-&lt;last&gt;.lfxp: a white one of a GPU particle in the place of the green one.
    /// decal-view.lfxp: decal-stack-green in the Render View Minimap.
    /// </summary>
    private static void WriteDecalFixtures(string directory)
    {
        void Write(string name, GraphSnapshot graph) =>
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        var red = DecalFixtures.Flat("Red", [1, 0, 0]);
        var green = DecalFixtures.Flat("Green", [0, 1, 0]);
        var gpu = VisualCheckFixtures.GpuDecal([2, 1, 2], DecalRenderer.DefaultMaxAngle, out var white);
        Write("decal-stack-red", TwoDecals(green, red));
        Write("decal-stack-green", TwoDecals(red, green));
        Write("decal-global", TwoDecals(red, green, firstInFront: true));
        Write("decal-gpu-red", TwoDecals(gpu, red, white));
        Write("decal-gpu-white", TwoDecals(red, gpu, white));
        Write("decal-view", TwoDecals(red, green) with { RenderView = "Minimap" });
    }

    private static GraphSnapshot TwoDecals(GraphSnapshot first, GraphSnapshot second, Guid gpu = default, bool firstInFront = false)
    {
        GraphNodeSnapshot[] In(GraphSnapshot graph, int order) => [.. graph.Nodes.Select(node =>
            node.Id == gpu || DirectDrawSchema.IsNode(node.Kind) ? WithRenderer(node, order, firstInFront && order == 0 ? "Front" : "Default") : node)];
        return first with
        {
            Nodes = [.. In(first, 0), .. In(second, 1)],
            Connections = [.. first.Connections, .. second.Connections],
            SortGroups = [new("Default", 0), new("Front", 1)],
            AutoDestroyWhenIdle = false
        };
    }
}
