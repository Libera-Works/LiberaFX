using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// #138 CpuOneByOne (docs/site/one-by-one.md): a row of lights that rise one after the other, stand, and leave in the same order.
// Update works out the place from the time and the number alone, so the same second always shows the same picture.
public static partial class ParticleSamples
{
    public const string OneByOneName = "CpuOneByOne";
    private const int OneByOneLights = 24;
    private const double OneByOneTurnSeconds = 6, OneByOneLeaveSecond = 3.2;

    private static GraphSnapshot OneByOne()
    {
        var root = new Builder();
        double[] cyan = [.4, 3, 5, 1], violet = [4, .7, 5, 1], dark = [0, 0, 0, 0];

        var spawn = new FireStage(false);
        spawn.AtEmitter(null, null);
        spawn.Set("life", spawn.G.Add("Float", "Never dies", ("value", "float", 1e9)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Light", ("value", "vector2", new[] { .5, .5 })), null);
        spawn.Set("color", spawn.G.Add("Color", "Not seen yet", ("value", "color", dark)), null);

        var update = new FireStage(true);
        var g = update.G;
        g.Block("Which one, and when", "The number of the light, from 0, and the second of this turn.\n何番目の光か（0 から）と、今の回の何秒目かです。");
        var number = g.Add("Subtract", "Number", ("b", "float", 1d));
        g.Wire(g.Add("CpuParticleId", "Particle ID"), number, "a", "value");
        var clock = g.Add("Modulo", "Time in this turn", ("b", "float", OneByOneTurnSeconds));
        g.Wire(g.Add("Time", "Time"), clock, "a");

        g.Block("Comes, one by one", "One by One gives 0 before its turn and 1 after it. Ease gives the movement its character.\nOne by One は、自分の番の前が 0、終わると 1 です。Ease が動きの感じを決めます。");
        var comes = Turn("Comes", clock, "value", .07, .7, 23);
        g.Block("Leaves, one by one", "The same again, some seconds later.\n数秒あとに、もう一度同じことをします。");
        var later = g.Add("Subtract", "Seconds since they leave", ("b", "float", OneByOneLeaveSecond));
        g.Wire(clock, later, "a", "value");
        var leaves = Turn("Leaves", later, null, .07, .5, 7);

        g.Block("Place", "Across by its number, up by the two Amounts.\n横の位置は番号、高さは 2 つの Amount で決まります。");
        var across = g.Add("Mad", "Across", ("b", "float", .22), ("c", "float", -.22 * (OneByOneLights - 1) / 2));
        g.Wire(number, across, "a");
        var rises = g.Add("Mad", "Rises to 1.2 m", ("b", "float", 1.2), ("c", "float", 0d));
        g.Wire(comes, rises, "a", "value");
        var up = g.Add("Mad", "Goes on up", ("b", "float", 1.1));
        g.Wire(leaves, up, "a", "value"); g.Wire(rises, up, "c", "value");
        var place = g.Add("ComposeVector3", "Place in the row");
        g.Wire(across, place, "x", "value"); g.Wire(up, place, "y", "value");
        var world = g.Add("TransformPoint", "In the world");
        g.Wire(place, world, "point", "value"); g.Wire(g.Add("CpuParticleEmitterInput", "Emitter Input"), world, "matrix", "matrix");
        update.Set("position", world, "value");

        g.Block("Light", "Cyan to violet along the row; dark before it comes and after it has left.\n列に沿って水色から紫へ。来る前と、去ったあとは消えています。");
        var along = g.Add("Divide", "Part of the row", ("b", "float", OneByOneLights - 1d));
        g.Wire(number, along, "a");
        var tint = g.Add("LerpVector4", "Cyan → violet", ("a", "vector4", cyan), ("b", "vector4", violet));
        g.Wire(along, tint, "c");
        var lit = g.Add("LerpVector4", "From the dark", ("a", "vector4", dark));
        g.Wire(tint, lit, "b", "value"); g.Wire(comes, lit, "c", "value");
        var gone = g.Add("LerpVector4", "To the dark", ("b", "vector4", dark));
        g.Wire(lit, gone, "a", "value"); g.Wire(leaves, gone, "c", "value");
        var colour = g.Add("Vector4ToColor", "Light colour");
        g.Wire(gone, colour, "a", "value");
        update.Set("color", colour, null);

        FireSystem(root, "Lights", OneByOneLights, ParticleEmission.Create(Guid.NewGuid(), 0, OneByOneLights).ChildGraph!, spawn, update,
            FireMaterial(root, "Light material", GlintMaterial));
        root.Comment("CpuOneByOne · one after the other\n" +
            "24 particles are born once and never die. In Update the group One by One turns the time and the number of the light into an Amount from 0 to 1; each light starts 0.07 s after the one before it. Ease gives the Amount its character, and the place and the light follow it. A second One by One lets them leave.\n" +
            "For letters, wire the attribute Letter into Number; for the reverse order, wire 23 − Number.\n" +
            "24 個の粒が一度だけ生まれ、消えません。Update で、グループ One by One が、時間と光の番号から 0〜1 の Amount を作ります。光は、前の光より 0.07 秒遅れて始まります。Ease が動きの感じを決め、位置と明るさが Amount に従います。2 つ目の One by One で去っていきます。\n" +
            "文字に使うときは、アトリビュート Letter を Number につなぎます。逆の順番にするには、23 − Number をつなぎます。");
        return root.Graph with { AutoDestroyWhenIdle = false };

        Guid Turn(string name, Guid time, string? port, double delay, double duration, int ease)
        {
            var turn = g.Module(CpuParticleModuleLibrary.OneByOneId, null, ("Delay", delay), ("Duration", duration));
            g.Wire(time, turn.Node.Id, turn.In("Time"), port); g.Wire(number, turn.Node.Id, turn.In("Number"));
            var eased = g.Add("Ease", name + ", eased", ("type", "enum:74305ac1-91b2-4c33-8d44-00000000013a", ease));
            g.Wire(turn.Node.Id, eased, "t", turn.Out("Amount"));
            return eased;
        }
    }
}
