using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// The samples SimpleFlame and CandleFlame (docs/site/simple-flame.md): a flame that is only a Procedural Material (SmallFlamePicture) on one or two
// sprites, without a texture. The sprites stand still and turn to the camera around the vertical axis. They go where their owner goes.
public static partial class ParticleSamples
{
    public const string SimpleFlameName = "SimpleFlame", CandleFlameName = "CandleFlame";

    private static GraphSnapshot SmallFlame(bool candle)
    {
        var root = new Builder();
        var material = root.AddProcedural("ProceduralMaterial", "Flame material", candle ? SmallFlamePicture.CandleSteps() : SmallFlamePicture.SimpleSteps());

        var spawn = new FireStage(false);
        spawn.G.Block("Place", candle ? "The middle of the sprite: the wick is 1.5 cm above the owner.\nスプライトの中心です。芯は、持ち主の 1.5 cm 上にあります。"
            : "A few centimetres from each other, so that the flame has depth when one walks around it.\n少しずつ離して置くので、まわりを歩くと炎に奥行きが出ます。");
        double[] from = candle ? [0, .045, 0] : [-.1, .56, -.1], to = candle ? [0, .045, 0] : [.1, .6, .1];
        spawn.AtEmitter(spawn.G.Add("RandomVector3", "Its place", ("sampleIndex", "float", 3d), ("min", "vector3", from), ("max", "vector3", to)), null);
        spawn.G.Block("Size, and how long", "It burns as long as the effect plays.\nエフェクトを再生している間、燃え続けます。");
        spawn.Init((1e6, 1e6), candle ? [.07, .12] : [1.1, 1.3], candle ? 0 : .12, [1, 1, 1, 1]);
        spawn.G.Block("Its own noise", "A random number for each particle of each copy. The material adds it to the place where it reads its noises.\n粒ごと、置いたエフェクトごとに違う乱数です。マテリアルは、ノイズを読む場所にこの数を足します。");
        var own = spawn.G.Add("RandomFloat", "Any part of the noise", ("sampleIndex", "float", 5d), ("min", "float", 0d), ("max", "float", 1d));
        var tell = spawn.G.Add("CpuParticleSetMaterialScalar", "Tell the material", ("parameterName", "string", SmallFlamePicture.Place));
        spawn.G.Wire(spawn.Out, tell, "signal", "then");
        spawn.G.Wire(own, tell, "value", "value");

        var update = new FireStage(true);
        update.G.Block("Goes with its owner", "Delta Matrix is how the owner moved since the last step.\nDelta Matrix は、持ち主が前のステップから動いた分です。");
        var moved = update.G.Add("TransformPoint", "Moved like the owner");
        update.G.Wire(update.G.Add("CpuParticleEmitterInput", "Emitter Input"), moved, "matrix", "deltaMatrix");
        update.G.Wire(update.In, moved, "point", "position");
        update.Set("position", moved, "value");

        FireSystem(root, "Flame", 4, HitBurst(candle ? 1 : 2), spawn, update, material, drawn: UprightRender(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind));
        root.Comment(candle ? "CandleFlame (loops)\nThe flame of a candle, 7 cm high: one sprite and one Procedural Material, no texture. Put the effect where the wick comes out of the wax. " +
                "Every copy leans and flickers at its own time, and no repeat is seen. The wax, the wick and the light on the table belong to your scene.\n" +
                "ろうそくの炎です。高さは 7 cm。スプライト 1 枚と Procedural Material 1 つだけで、テクスチャは使いません。芯がろうから出る所に置いてください。" +
                "置いたものごとに、違う時に傾き、ゆらぎます。繰り返しは見えません。ろう・芯・机に当たる光は、シーンの側で用意します。"
            : "SimpleFlame (loops)\nA small, easy to read example of the recipe, from a round glow: two noises that rise pull it apart, it cools as it rises, and a Color Ramp gives the colours. Two sprites with the same material, no texture. " +
                "Open Flame material and look at its steps one by one. For a full fire with sparks and smoke, open the sample ReferenceFire.\n" +
                "炎の作り方を見せる、小さくて読みやすいサンプルです。丸い光から作ります。上へ流れる 2 つのノイズで引っぱり、上ほど冷まし、グラデーションで色を付けます。同じマテリアルのスプライト 2 枚だけで、テクスチャは使いません。" +
                "「Flame material」を開いて、手順を 1 つずつ見てください。火の粉や煙まである本格的な火は、サンプル ReferenceFire を開いてください。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }
}
