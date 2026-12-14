using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Samples;

// #206 a beam between two moving points: Compose Vector3 builds each point from Sin/Cos of Effect Age (#205), and
// Transform Between Points turns Start/End into the Draw Matrix of a procedural Cylinder (centre pivot, 1 m along Y),
// so the beam stays attached to both points while they move. No particles.
public static partial class ParticleSamples
{
    public const string TwoPointBeamName = "DirectBeamBetweenPoints";

    private static GraphSnapshot TwoPointBeam()
    {
        var root = new Builder();
        var age = root.Add("EffectAge", "Effect age");
        // Start circles in XZ (radius 1.5 m, 1 m up); End sways 4 m ahead.
        var start = Point(root, age, "Start", (1.2, 1.5, 0), (2.4, .3, 1), (1.2, 1.5, 0));
        var end = Point(root, age, "End", (.9, 2, 0), (1.7, .6, 1.2), (0, 0, 4));
        foreach (var (name, diameter, color) in new[]
                 {
                     ("Beam core", .06, new[] { 2.5, 3, 5 }), ("Beam glow", .25, new[] { .5, .8, 2 })
                 })
        {
            var placement = root.Add("TwoPointTransform", name + " placement",
                ("lengthAxis", "enum:b0af61d2-29f6-4cc9-a71e-000000000205", 1), ("width", "float", diameter));
            root.Wire(start, placement, "start", "value");
            root.Wire(end, placement, "end", "value");
            AddDirectModel(root, name, new ProceduralRecipe
            {
                Shape = 8, SegmentsU = 24, SegmentsV = 1, Size = [1, 1, 1], PivotMode = 0
            }, color, placement);
        }
        root.Comment("DirectBeamBetweenPoints · a beam between two moving points (#206)\n" +
            "Compose Vector3 builds Start and End from Sin/Cos of Effect Age. Transform Between Points turns them into a Matrix: at the midpoint, Y along End − Start and scaled to the distance, X and Z scaled by Width. That Matrix is the Draw Matrix of a procedural Cylinder (1 m along Y, centre pivot), so the beam always reaches from one point to the other. Wire your own points (Owner Matrix, Game Input, a particle) to Start and End.\n" +
            "Compose Vector3 で Effect Age の Sin/Cos から始点と終点を作ります。2 点の間の変換がそれを行列にします：位置は中点、Y を終点 − 始点の向きにして距離ぶん伸ばし、X と Z を太さぶんにします。その行列を Procedural Cylinder（Y に 1 m、中心ピボット）の Draw Matrix にするので、ビームは常に 2 点の間に張られます。始点と終点には自分の点（Owner Matrix、Game Input、パーティクルなど）をつなげます。");
        return root.Graph;
    }

    // center + (sin(a·t)·x, sin(b·t)·y, cos(c·t)·z) with the lanes joined by Compose Vector3.
    private static Guid Point(Builder root, Guid age, string name, (double X, double Y, double Z) amplitude,
        (double X, double Y, double Z) speed, (double X, double Y, double Z) center)
    {
        var compose = root.Add("ComposeVector3", name);
        foreach (var (lane, amp, rate, offset, cos) in new[]
                 {
                     ("x", amplitude.X, speed.X, center.X, false), ("y", amplitude.Y, speed.Y, center.Y, false),
                     ("z", amplitude.Z, speed.Z, center.Z, true)
                 })
        {
            var phase = root.Add("Multiply", $"{name} {lane} speed", ("b", "float", rate));
            root.Wire(age, phase, "a", "value");
            var wave = root.Add(cos ? "Cos" : "Sin", $"{name} {lane} wave");
            root.Wire(phase, wave, "a");
            var value = root.Add("Mad", $"{name} {lane}", ("b", "float", amp), ("c", "float", offset));
            root.Wire(wave, value, "a", "value");
            root.Wire(value, compose, lane, "value");
        }
        return compose;
    }
}
