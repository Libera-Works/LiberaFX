using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>5: what a renderer's Render Graph calculates, as a card in that graph: the axes of a sprite lean with the wind.</summary>
internal static partial class TrialNodeTests
{
    private static void EachGraphOfLean(Action<string, GraphSnapshot> look)
    {
        _ = Node("Lean");
        // Both axes are read: the part of each is in the Position.
        foreach (var place in RenderGraphs) look($"Lean in {place}", NodeContentTests.Host(place, ["lean = TrialNodes.Lean(right: (1, 0, 0), up: (0, 1, 0), wind: (1, 0, 0), amount: NUMBER)", "final = addVector3(lean.right, lean.up)"]));
    }

    private static void Lean(IntPtr library)
    {
        Right(Node("Lean"));
        var half = Math.Sqrt(0.5);
        foreach (var (amount, right, up) in new (double, double[], double[])[] { (0, [1, 0, 0], [0, 1, 0]), (1, [half, -half, 0], [half, half, 0]), (-1, [half, half, 0], [-half, half, 0]) })
            foreach (var (port, wanted) in new[] { ("right", right), ("up", up) })
            {
                var number = amount.ToString(System.Globalization.CultureInfo.InvariantCulture);
                InARenderGraph(library, $"Lean by {amount}, {port}", [$"lean = TrialNodes.Lean(right: (1, 0, 0), up: (0, 1, 0), wind: (1, 0, 0), amount: {number})", $"final = addVector3(lean.{port}, (0, 0, 0))"], wanted);
                OnTheGpu(Node("Lean"), port, wanted, ("right", "vector3", new[] { 1.0, 0, 0 }), ("up", "vector3", new[] { 0.0, 1, 0 }), ("wind", "vector3", new[] { 1.0, 0, 0 }), ("amount", "float", amount));
            }
        EachGraphOfLean((name, each) => Require(NodeContentTests.Package(each).Length > 0, $"{name}: no package."));
    }
}
