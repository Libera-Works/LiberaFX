using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #352 (docs/design/sound.md): the Signals that a game plays sounds for. A flame that burns until the effect is gone, and sparks that
// tell where and how hard each of them hits the ground.
public static partial class ParticleSamples
{
    public const string SoundSignalsName = "SoundSignals";

    private static GraphSnapshot SoundSignals()
    {
        var root = new Builder();
        root.Comment("SoundSignals · the effect sends Signals, your game plays the sounds\n" +
            "On Start → Output Signal \"Burn\": start the sound of the flame, and keep it under the effect ID of the event. The State Signal \"Gone\" with this ID ends it, however the effect ends.\n" +
            "Sparks → Update: a spark that hits the ground faster than 1 m/s sends \"Hit\" with its place and its speed. Outside, its three pins go to the Signal, Position and Value of the Output Signal: one event for each spark. " +
            "To see the Signals here, switch on \"Show sent Signals\" in Window > Debug.\n" +
            "On Start →「Output Signal」の Burn: 炎の音を鳴らし始め、イベントのエフェクト ID で覚えておきます。同じ ID の State Signal「Gone」が、エフェクトがどう終わっても音の終わりを知らせます。\n" +
            "Sparks の Update: 1 m/s より速く地面に当たった火花が、場所と速さを付けて Hit を送ります。外では 3 つのピンを Output Signal の Signal、Position、Value につなぎます。火花 1 つにイベントが 1 つ届きます。" +
            "送られた Signal は、ウィンドウ > デバッグの「送った Signal を表示」で見られます。");
        root.Wire(root.Add("OnStart", "On Start"), root.Add("OutputSignal", "Burn", ("name", "string", "Burn")), "signal", "then");
        AddLayer(root, new Layer("Flame")
        {
            Capacity = 256, Rate = 70, Shape = EmitShape.GroundCircle, ShapeSize = [.1], ShapeCenter = [-.8, .05, 0], Velocity = [0, 1.3, 0],
            VelocitySpread = [.12, .3, .12], Life = (.45, .8), Size = [.34, .42], SizeRandom = .3, SizeOverLife = (1, .25),
            ColorStart = [3, 1.3, .3, 1], ColorEnd = [1.2, .18, .03, 1], Alpha = [(0, 0), (.15, .8), (1, 0)]
        });

        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.Add("FloatX3", "Where they fly off", ("value", "vector3", new[] { .5, 1.2, 0 })), null);
        var spread = spawn.G.Add("MultiplyVector3", "Spread", ("b", "vector3", new[] { 1.4, 1.2, 1.4 }));
        spawn.G.Wire(spawn.G.RandomInBall("Random direction"), spread, "a", "value");
        var thrown = spawn.G.Add("AddVector3", "Up and to the right", ("b", "vector3", new[] { .8, 1.6, 0 }));
        spawn.G.Wire(spread, thrown, "a");
        spawn.Set("velocity", thrown, null);
        Looks(spawn, life: 1.5, size: [.045, .05], color: [1, 1, 1, 1]);
        var (update, motion) = Falling(-9.81);
        var speed = update.G.Add("LengthVector3", "Speed before the hit");
        update.G.Wire(motion.Node, speed, "a", motion.Velocity);
        var ground = CollideHit(update, ref motion, "CollidePlane", "Ground", .01, .45, .2, ("normal", "vector3", Ground));
        Moved(update, motion);
        CoolsWithAge(update);
        // 0 while the spark flies, its speed in the step in which it hits.
        var strength = update.G.Add("Multiply", "Speed of the hit");
        update.G.Wire(ground, strength, "a", "hit");
        update.G.Wire(speed, strength, "b", "value");
        var hard = update.G.Add("Compare", "Faster than 1 m/s?", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5),
            ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
        update.G.Wire(strength, hard, "a");
        update.G.Wire(update.G.Add("Float", "1 m/s", ("value", "float", 1d)), hard, "b");
        var signal = update.G.Add("CpuParticleOutputSignal", "Hit");
        update.G.Wire(hard, signal, null, "event");
        var place = update.G.Add("CpuParticleOutputVector3", "Hit place");
        update.G.Wire(motion.Node, place, null, motion.Position);
        var value = update.G.Add("CpuParticleOutputFloat", "Hit speed");
        update.G.Wire(strength, value, null);
        var sparks = FireSystem(root, "Sparks", 256, ParticleEmission.Create(Guid.NewGuid(), 24, 0).ChildGraph!, spawn, update,
            FireMaterial(root, "Spark material", GlowingLineMaterial.Create([1, .5f, .13f], sprite: true, cooling: true)), stretch: .8);
        var hit = root.Add("OutputSignal", "Hit", ("name", "string", "Hit"), ("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000002", 1));
        root.Wire(sparks, hit, "signal", CpuParticleSchema.PortId(signal));
        root.Wire(sparks, hit, "position", CpuParticleSchema.PortId(place));
        root.Wire(sparks, hit, "value", CpuParticleSchema.PortId(value));
        GroundPlate(root, x: 0);
        return root.Graph;
    }
}
