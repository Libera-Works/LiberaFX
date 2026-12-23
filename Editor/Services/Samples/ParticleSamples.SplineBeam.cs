using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #192, #368 CpuSplineBeam (DirectSplineBeam until #368): a glowing line along the Engine Spline slot Path, which the game can move while the effect plays.
// Particles that never die stand along the spline (Sample Curve in Update, so they follow it), a Chain joins them, and a CPU
// Ribbon that faces the camera draws them with the material Glowing Line (GlowingLineMaterial).
public static partial class ParticleSamples
{
    public const string SplineBeamName = "CpuSplineBeam", SplineBeamSlot = "Path";
    private const int SplineBeamPoints = 64;

    private static GraphSnapshot SplineBeam()
    {
        const double width = .44;
        var root = new Builder();
        var spawn = new FireStage(false);
        spawn.AtEmitter(null, null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Beam width", ("value", "vector2", new[] { width, width })), null);
        spawn.Set("life", spawn.G.Add("Float", "Never dies", ("value", "float", 1e9)), null);

        var update = new FireStage(true);
        var g = update.G;
        g.Block("Place on the spline", "The number of a particle gives its place, from 0 at the start to 1 at the end.\n番号から場所が決まります。始まりが 0、終わりが 1 です。");
        var number = g.Add("Subtract", "Number from 0", ("b", "float", 1d));
        g.Wire(g.Add("CpuParticleId", "Particle ID"), number, "a", "value");
        var along = g.Add("Divide", "Place along the spline", ("b", "float", SplineBeamPoints - 1d));
        g.Wire(number, along, "a");
        var curve = g.Add("PointSetCurveSample", "On the spline", ("pointSet", "string", SplineBeamSlot));
        g.Wire(along, curve, "u");
        var place = g.Add("TransformPoint", "Place at the emitter");
        g.Wire(curve, place, "point", "position");
        g.Wire(g.Add("CpuParticleEmitterInput", "Emitter Input"), place, "matrix", "matrix");
        update.Set("position", place, "value");
        g.Block("Waves of light", "Strong and weak places run along the beam. The width stays the same: the material makes a weaker line narrower.\n光の強い所と弱い所が、ビームに沿って流れます。幅は変えません。弱い所はマテリアルが細くします。");
        var waves = g.Add("Multiply", "Waves on the beam", ("b", "float", 26d));
        g.Wire(along, waves, "a");
        var time = g.Add("Multiply", "Their speed", ("b", "float", 9d));
        g.Wire(update.In, time, "a", "age");
        var phase = g.Add("Subtract", "They run to the end");
        g.Wire(waves, phase, "a");
        g.Wire(time, phase, "b");
        var wave = g.Add("Sin", "Wave");
        g.Wire(phase, wave, "a");
        var strength = g.Add("Mad", "Strength", ("b", "float", .13), ("c", "float", .87));
        g.Wire(wave, strength, "a", "value");
        g.Block("Soft ends", "0 at both ends, 1 from a tenth of the way on.\n両端で 0、1 割ほど進んだ所から 1 です。");
        var rest = g.Add("Subtract", "Way to the end", ("a", "float", 1d));
        g.Wire(along, rest, "b");
        var middle = g.Add("Multiply", "0 at both ends");
        g.Wire(along, middle, "a");
        g.Wire(rest, middle, "b");
        var ends = g.Add("Smoothstep", "Soft ends", ("b", "float", 0d), ("c", "float", .1));
        g.Wire(middle, ends, "a");
        var shown = g.Add("Multiply", "Strength with soft ends");
        g.Wire(strength, shown, "a", "value");
        g.Wire(ends, shown, "b", "value");
        var light = g.Add("ComposeVector4", "White with this alpha", ("r", "float", 1d), ("g", "float", 1d), ("b", "float", 1d));
        g.Wire(shown, light, "a");
        var color = g.Add("Vector4ToColor", "As a color");
        g.Wire(light, color, "a", "value");
        update.Set("color", color, null);

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.G.Graph);
        var beam = root.AddChild("CpuParticle", "Beam", particle.Graph, ("capacity", "int", SplineBeamPoints), ("burst", "int", SplineBeamPoints), ("rate", "float", 0d));
        var material = root.AddProcedural("ProceduralMaterial", "Glowing line", GlowingLineMaterial.Create([.04f, .42f, 1]));
        var attributes = new Builder();
        var spline = attributes.Add(PointSetTable.EngineSplineKind, "Spline of the game", ("slot", "string", SplineBeamSlot));
        attributes.Wire(spline, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", SplineBeamSlot)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        root.Comment("CpuSplineBeam · a glowing line that follows a spline of the game (#192)\n" +
            "The Attribute Graph has an Engine Spline with the slot Path. 64 particles that never die stand along it: Update reads the spline at the place of each one, every step. The Topology Graph joins them in birth order, and a CPU Ribbon Renderer draws one ribbon that faces the camera, with the material Glowing Line. Put a spline on the object that plays the effect: the beam appears on it, and follows when the game moves the spline. Pick the color at the material's Line color. Without a spline nothing is drawn, also in the preview of this editor.\n" +
            "Attribute Graph に、スロット「Path」の Engine Spline があります。消えない 64 個の粒がそれに沿って並びます。Update が毎ステップ、粒ごとの場所でスプラインを読みます。Topology Graph が生まれた順につなぎ、CPU Ribbon Renderer が、カメラを向く 1 本のリボンをマテリアル「光る線」で描きます。エフェクトを再生するオブジェクトにスプラインを付けると、その上にビームが現れ、ゲームがスプラインを動かすと追いかけます。色はマテリアルの Line color で選びます。スプラインがないと何も描きません。このエディターのプレビューでも同じです。");
        var card = new Builder();
        card.Add(RibbonRendererSchema.CpuKindName, "Beam", (TopologyLayer.DrawParameter, "string", "Beam"));
        return WithTrailMaterial(WithChainRibbon(root.Graph, beam, "Beam", card.Graph.Nodes.Single()), beam, material) with { AutoDestroyWhenIdle = false };
    }
}
