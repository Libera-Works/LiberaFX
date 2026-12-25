using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Samples;

// #163, #206 ReferenceBeam: a beam between two moving points. Compose Vector3 builds each point from Sin of Instance Age (#205);
// a Transform places it at the owner and is the Emitter Matrix of the particles there. Transform Between Points turns Start and
// End into the Draw Matrix of a ribbon that is 1 m long along X and faces the camera, with the material Glowing Line (GlowingLineMaterial), so it stays attached to both ends.
public static partial class ParticleSamples
{
    private static void AddReferenceBeam(Builder root)
    {
        const double length = 10;
        root.Block("Start point", "Sways in front of the owner. Put your own point here.\nオーナーの前で揺れます。自分の点に置き換えられます。");
        var age = root.Add("InstanceAge", "Seconds since the start");
        var owner = root.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
        var (source, start) = End("Start", (.3, 1.2), (.2, 1.7), 0);
        root.Block("End point", "Sways about 10 m ahead. Put your own point here.\n約 10 m 先で揺れます。自分の点に置き換えられます。");
        var (impact, end) = End("End", (2, .9), (.6, 1.5), length);
        root.Block("Beam", "One ribbon from Start to End that faces the camera.\n始点から終点までの、カメラを向く 1 本のリボンです。");
        Beam();
        root.Block("Particles at both ends", "They emit from the Matrix of their point.\nそれぞれの点の行列の所から出ます。");
        Particles(source, new Layer("Source glow")
        {
            Rate = 30, Life = (.1, .15), Size = [.9, .9], SizeRandom = .2, ColorStart = [.5, .9, 2.2, 1], ColorEnd = [.2, .5, 2, 1],
            Alpha = [(0, 1), (1, 0)]
        });
        Particles(impact, new Layer("Impact flash")
        {
            Rate = 30, Life = (.08, .12), Size = [1.4, 1.4], SizeRandom = .3,
            ColorStart = [.5, .9, 2.2, 1], ColorEnd = [.2, .5, 2, 1], Alpha = [(0, 1), (1, 0)]
        });
        Particles(impact, new Layer("Impact sparks")
        {
            Rate = 80, Velocity = [0, 0, -2], VelocitySpread = [3, 3, 1.5], Life = (.2, .4),
            Size = [.02, .2], Gravity = [0, -4, 0], Drag = 3, ColorStart = [3, 3.5, 5, 1], ColorEnd = [1, 1.5, 4, 1],
            Alpha = [(0, 1), (1, 0)], AlongVelocity = true
        });
        root.Comment("Reference · Beam (looping)\nA beam between two moving points, about 10 m along the owner's +Z (forward), " +
            "a glow at the source and a flash and sparks where it hits. Compose Vector3 builds each point from Sin of Instance Age, and a Transform places it at the owner; that Matrix is also the Emitter Matrix of the particles at that end, so they move with it. " +
            "Transform Between Points turns Start and End into a Matrix: at Start, X along End − Start and scaled to the distance. That Matrix is the Draw Matrix of a ribbon from (0, 0, 0) to (1, 0, 0), so the beam always reaches from one point to the other. " +
            "The Direct Ribbon Renderer turns it to the camera, and its width pulses. " +
            "The material Glowing Line gives the light across the beam: a nearly white core, a light color, the full color, then a soft end. Weak spots run along it, so one sees the energy flow. Pick the color at its Line color. " +
            "Wire your own points (Game Input, a hit position) in place of the two that sway.\n" +
            "動く 2 点の間のビーム。オーナーの +Z（前）へ約 10 m。根元の光、当たった所の閃光と火花。Compose Vector3 で Instance Age の Sin から点を作り、Transform でオーナーの所に置きます。その行列はその端のパーティクルの Emitter Matrix にもなるので、パーティクルも一緒に動きます。" +
            "2 点の間の変換が始点と終点を行列にします：位置は始点、X を終点 − 始点の向きにして距離ぶん伸ばします。その行列を (0, 0, 0) から (1, 0, 0) までのリボンの Draw Matrix にするので、ビームは常に 2 点の間に張られます。Direct Ribbon Renderer がリボンをカメラに向け、太さは脈打ちます。" +
            "マテリアル「光る線」がビームを横切る光を作ります。中央はほぼ白、次に明るい色、本来の色、そしてなめらかに消えます。弱い所がビームに沿って走るので、エネルギーの流れが見えます。色は Line color で選びます。揺れる 2 点の代わりに、自分の点（Game Input、当たった位置など）をつなげます。");

        // A point that sways across the beam, `ahead` metres in front of the owner: its Matrix and its place in the world.
        (Guid Matrix, Guid Point) End(string name, (double Metres, double Speed) across, (double Metres, double Speed) up, double ahead)
        {
            var sway = root.Add("ComposeVector3", name + " sway", ("z", "float", ahead));
            foreach (var (lane, metres, speed) in new[] { ("x", across.Metres, across.Speed), ("y", up.Metres, up.Speed) })
            {
                var phase = root.Add("Multiply", $"{name} {lane} speed", ("b", "float", speed));
                root.Wire(age, phase, "a", "value");
                var wave = root.Add("Sin", $"{name} {lane} wave");
                root.Wire(phase, wave, "a");
                var value = root.Add("Multiply", $"{name} {lane}", ("b", "float", metres));
                root.Wire(wave, value, "a", "value");
                root.Wire(value, sway, lane);
            }
            var matrix = root.Add("Transform", name + " at the owner");
            root.Wire(sway, matrix, "position", "value");
            root.Wire(owner, matrix, "parent", "value");
            var point = root.Add("TransformPoint", name);
            root.Wire(matrix, point, "matrix", "value");
            return (matrix, point);
        }

        void Beam()
        {
            var phase = root.Add("Multiply", "Pulse speed", ("b", "float", 30d));
            root.Wire(age, phase, "a", "value");
            var wave = root.Add("Sin", "Pulse");
            root.Wire(phase, wave, "a");
            var width = root.Add("Mad", "Beam width", ("b", "float", .12), ("c", "float", .8));
            root.Wire(wave, width, "a", "value");
            var placement = root.Add("TwoPointTransform", "Beam placement", ("lengthAxis", "enum:b0af61d2-29f6-4cc9-a71e-000000000205", 0),
                ("pivot", "enum:b0af61d2-29f6-4cc9-a71e-000000000206", 1));
            root.Wire(start, placement, "start", "value");
            root.Wire(end, placement, "end", "value");
            var points = root.Add("RibbonPointList", "1 m along X");
            var beam = root.DirectRibbon("Beam");
            var card = root.Node(beam).ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind)).Id;
            root.Wire(points, beam, RibbonRendererSchema.PointsPin(card));
            root.Wire(placement, beam, "drawMatrix", "value");
            root.Wire(width, beam, RibbonRendererSchema.InputPin(card, "width"), "value");
            root.WireRibbon(root.AddProcedural("ProceduralMaterial", "Glowing line", GlowingLineMaterial.Create([.09f, .3f, 1], soft: GlowingLineMaterial.SoftEnds.None, flow: 14)), beam);
        }

        void Particles(Guid matrix, Layer layer) => root.Wire(matrix, AddLayer(root, layer), "emitterMatrix", "value");
    }
}
