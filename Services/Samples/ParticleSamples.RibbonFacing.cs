using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #128 ribbon orientation samples (docs/site/render-graph.md, Orientation presets): the CpuCurveRibbon loop (96 particles
// along a closed curve joined by a Chain) drawn as a wide ribbon whose Render Graph faces it with a preset:
//   CpuRibbonFaceCamera: Ribbon Facing (Camera), the ribbon turns its face to the camera around the curve;
//   CpuRibbonFaceTarget: Ribbon Facing (Target position) toward a point at the loop's centre, a band like a crown;
//   CpuRibbonAlongGround: Ribbon Facing (Fixed axis (0, 1, 0)), the ribbon lies flat like a road along the curve.
public static partial class ParticleSamples
{
    public static IReadOnlyList<string> RibbonFacingNames { get; } = ["CpuRibbonFaceCamera", "CpuRibbonFaceTarget", "CpuRibbonAlongGround"];

    /// <summary>The point CpuRibbonFaceTarget's ribbon faces: the loop's centre, 1 m up.</summary>
    public static readonly double[] RibbonFacingTarget = [0, 1, 0];

    private static GraphSnapshot RibbonFacing(string name)
    {
        var root = new Builder();
        var particle = CurveRibbonSystem(root, orbit: false);
        var (preset, comment) = name switch
        {
            "CpuRibbonFaceCamera" => (RenderGraphPresets.FaceCamera,
                "CpuRibbonFaceCamera · Ribbon Facing (Camera)\n" +
                "The loop ribbon's Render Graph wires Ribbon Facing (Face: Camera) to the Normal of Render Output. Each strip point keeps the curve's Tangent and turns its face toward the camera, so the ribbon looks equally wide from every side. Select the CPU Ribbon Renderer: the Inspector's Orientation card shows what drives it and offers the other presets.\n" +
                "ループのリボンの Render Graph で、Ribbon Facing（向ける先：カメラ）を Render Output の Normal につないでいます。帯の点は曲線の接線を保ったまま、面をカメラへ向けるので、どこから見ても同じ幅に見えます。CPU Ribbon Renderer を選ぶと、Inspector の「向き」カードに、向きを決めているものとほかのプリセットが出ます。"),
            "CpuRibbonFaceTarget" => (RenderGraphPresets.FaceTarget,
                "CpuRibbonFaceTarget · Ribbon Facing (Target position)\n" +
                "Ribbon Facing (Face: Target position, Target (0, 1, 0)) turns the ribbon's face toward the loop's centre, like a crown around a crystal. Target is a position in effect world space (it does not move with the owner); change Target (or wire a value into it) to move the point.\n" +
                "Ribbon Facing（向ける先：対象の位置、Target (0, 1, 0)）で、リボンの面をループの中心へ向けます。水晶をかこむ冠のような帯になります。Target はエフェクトのワールド空間の位置です（オーナーといっしょには動きません）。Target を変える（値をつなぐ）と、向ける点を動かせます。"),
            _ => (RenderGraphPresets.AlongGround,
                "CpuRibbonAlongGround · Ribbon Facing (Fixed axis)\n" +
                "Ribbon Facing (Face: Fixed axis, Axis (0, 1, 0)) makes the world up the ribbon's Normal, projected off the curve's Tangent, so the ribbon lies flat along the ground like a road that rises and falls with the curve.\n" +
                "Ribbon Facing（向ける先：固定の軸、Axis (0, 1, 0)）で、ワールドの上方向を（曲線の接線の成分を除いて）リボンの法線にします。リボンは地面に沿って平らになり、曲線に合わせて上り下りする道のようになります。")
        };
        root.Comment(comment);
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes());
        var graph = WithChainRibbon(root.Graph, particle, CurveTopology, .3);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != particle ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = node.ChildGraph.Nodes.Select(child => child.Kind != TopologyLayer.DrawKind ? child : child with
                    {
                        ChildGraph = RenderGraphPresets.Apply(child.Kind, child.ChildGraph, preset, RibbonFacingTarget)
                    }).ToArray()
                }
            }).ToArray()
        };
    }
}
