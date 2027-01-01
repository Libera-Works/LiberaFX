using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #128, #368 ribbon orientation sample (docs/site/render-graph.md): 96 particles along a closed curve,
// joined by one Chain (◆ Rail) and drawn three times, two below and one above, by three CPU Ribbon Renderers. Each has a Render Graph
// that faces the wide ribbon another way:
//   Face the camera: Ribbon Facing (Camera), above, the same width all round;
//   Face a target: Ribbon Facing (Target position) toward the loop's centre, a band like a crown, on the left;
//   Lie along the ground: Ribbon Facing (Fixed axis (0, 1, 0)), flat like a road, on the right.
public static partial class ParticleSamples
{
    public const string RibbonFacingName = "CpuRibbonFaceCamera";

    /// <summary>The point the target ribbon faces: the loop's centre, 1 m up.</summary>
    public static readonly double[] RibbonFacingTarget = [0, 1, 0];

    private const double RibbonFacingAside = 1.75, RibbonFacingUp = 2.2;

    private static GraphSnapshot RibbonFacing()
    {
        var root = new Builder();
        var particle = CurveRibbonSystem(root, .4);
        root.Comment("CpuRibbonFaceCamera · one curve, three wide ribbons, three presets of Ribbon Facing\n" +
            "96 particles are born evenly along the Point Set Loop (Curve uniform) and stay there. Their Topology graph joins them in birth order (Chain ◆ Rail), and three CPU Ribbon Renderers draw this one topology, each with Loop on, so that no ring has a gap. In each Render Graph, Ribbon Facing drives the Normal of Render Output:\n" +
            "• left, Face a target: Target position (0, 1, 0), the middle of the loop. A band like a crown around a crystal;\n" +
            "• above, Face the camera: every point turns its face to the camera, so the ribbon looks equally wide from every side;\n" +
            "• right, Lie along the ground: Fixed axis (0, 1, 0). Flat like a road that rises and falls with the curve.\n" +
            "Orbit the view to see the difference. Open the Render Graph of a CPU Ribbon Renderer: Ribbon Facing, wired to Normal, decides where the ribbon faces. Each Render Graph also moves its ribbon at Position; the facing is found on the loop, before the move. Edit the knots (double-click the Point Set Output) and all three follow.\n" +
            "96 個のパーティクルが Point Set「Loop」に等間隔に生まれ（曲線に等間隔）、そこにとどまります。Topology Graph が生まれた順につなぎ（Chain ◆ Rail）、この 1 つの Topology を 3 つの CPU Ribbon Renderer が描きます。どれも「ループ」がオンなので、輪にすき間ができません。それぞれの Render Graph で、Ribbon Facing を Render Output の Normal につないでいます。\n" +
            "・左「Face a target」：対象の位置 (0, 1, 0)、つまりループの中心。水晶をかこむ冠のような帯になります。\n" +
            "・上「Face the camera」：どの点も面をカメラへ向けるので、どこから見ても同じ幅に見えます。\n" +
            "・右「Lie along the ground」：固定の軸 (0, 1, 0)。曲線に合わせて上り下りする、平らな道のようになります。\n" +
            "ビューを回すと違いが分かります。CPU Ribbon Renderer の Render Graph を開くと、Normal につながる Ribbon Facing が向きを決めているのが分かります。どの Render Graph も Position でリボンをずらしています。向きは、ずらす前のループの上で決まります。knot を編集すると（Point Set Output をダブルクリック）、3 つとも追従します。");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes(1.3, .35));
        var material = root.AddProcedural("ProceduralMaterial", "Edges and cross lines", FacingRibbonMaterial);
        var graph = WithChainRibbon(root.Graph, particle, CurveTopology,
            Card("Face a target", [("mode", RenderGraphOrientationLowering.RibbonTarget), ("target", RibbonFacingTarget)], [-RibbonFacingAside, 0, 0], [1, .75, .3, 1]),
            Card("Face the camera", [("mode", RenderGraphOrientationLowering.RibbonCamera)], [0, RibbonFacingUp, 0], [.4, .85, 1, 1]),
            Card("Lie along the ground", [("mode", RenderGraphOrientationLowering.RibbonAxis), ("axis", new double[] { 0, 1, 0 })], [RibbonFacingAside, 0, 0], [.6, 1, .5, 1]));
        var flow = graph.Nodes.Single(node => node.Id == particle).ChildGraph!;
        var pins = flow.Nodes.Where(node => RibbonRendererSchema.Is(node.Kind))
            .Select(card => flow.Connections.Single(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == RendererInputs.MaterialPort).SourceNodeId);
        return graph with { Connections = [.. graph.Connections, .. pins.Select(pin => new GraphConnectionSnapshot(material, particle, CpuParticleSchema.PortId(pin), "value"))] };

        static GraphNodeSnapshot Card(string name, (string Id, object Value)[] facing, double[] move, double[] tint)
        {
            var card = LoopRibbon(name, CurveTopology, ("tint", "vector4", tint));
            return card with { ChildGraph = Moved(WithRibbonFacing(card.ChildGraph!, facing), move) };
        }
    }

    // Position + metres on its way to Render Output.
    private static GraphSnapshot Moved(GraphSnapshot render, double[] metres)
    {
        var particle = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var nodes = new Builder();
        var moved = nodes.Add("AddVector3", metres[0] < 0 ? "Move to the left" : metres[0] > 0 ? "Move to the right" : "Move up", ("b", "vector3", metres));
        return render with
        {
            Nodes = [.. render.Nodes, nodes.Graph.Nodes.Single()],
            Connections = [.. render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "position")),
                new(particle.Id, moved, "a", "position"), new(moved, output.Id, "position")]
        };
    }

    // Two bright edges and thin lines across, over a see-through middle: the lines show how the ribbon lies.
    private static readonly ProceduralRecipe FacingRibbonMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            Pixel(4, 0, 0, [0, 1, -.5f]), Pixel(18, 1, 1, []), Pixel(27, 2, 0, [0, 0, 0, 0, 1, 1, 1, 1, .16f, .19f]), // 3: the edges
            Pixel(7, 0, 0, [48, 0, 0]), Pixel(27, 4, 0, [0, 0, 0, 0, .7f, .7f, .7f, .7f, .8f, .95f]),                 // 5: the lines
            Pixel(1, 0, 0, [.3f, .3f, .3f, .3f]), Pixel(17, 3, 5, []), Pixel(17, 7, 6, []), Pixel(24, 8, 0, []),
            Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, 10, 9, [])
        ],
        OutputRegister = 11, Blend = "alpha", DoubleSided = true
    };
}
