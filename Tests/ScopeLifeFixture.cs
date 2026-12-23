using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>
/// scope-life.lfxp and scope-life.txt (#369), written by --effect-node-fixtures: how groups begin and end, in one effect with
/// "End automatically when idle" off. On Start spawns
///   Outer   Life Time 0.49 s. In it, from its own On Start:
///             Inner  Life Time 0.19 s; its On Destroy sends "innerGone" through Outer to the game
///             Held   Life Time 0.59 s, longer than Outer; its Owner Destroy sends "heldEnded" the same way, and Outer waits for it.
///                    Game I/O cards in it: the game's Signal "ring" fires its "rang", which carries a value, without a pin on the way
///           The game's Signal "ask" goes through Outer into Inner, which answers "answered" the same way back.
///   Played  an Effect node: a burst of 0.26 s with "End automatically when idle" on and On Destroy, "played"
/// Outer's own On Destroy sends "outerGone", and its Destroy (natural) spawns After (0.09 s), "afterGone". Then nothing is
/// left to do, and the effect waits. The game's Signal "again" after 1 s spawns Late (0.09 s), "lateGone".
/// scope-life.txt is what the game does and hears, at 60 steps per second: "fire STEP NAME" and "hear STEP NAME" by step, the order
/// within a step left open. No length is a whole number of steps: on such a border the rounding of the step length (a double here, a
/// float in Unreal) would decide the step. .NET, the native test and the engine tests read the same file.
/// </summary>
internal static class ScopeLifeFixture
{
    public const string File = "scope-life.lfxp", Script = "scope-life.txt";

    public const string Text = """
        fire 6 ask
        hear 6 answered
        hear 12 innerGone
        hear 16 played
        fire 20 ring
        hear 20 rang
        hear 30 heldEnded
        hear 36 outerGone
        hear 41 afterGone
        fire 60 again
        hear 65 lateGone
        """;

    /// <param name="asset">Makes the file of the played effect; without it the effect is only in memory.</param>
    public static GraphSnapshot Graph(Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect>? asset = null)
    {
        var start = FinishFixtures.Node("OnStart");
        var both = FinishFixtures.Node("Sequence");
        var (ask, again) = (Input("ask"), Input("again"));
        var outer = Outer();
        var played = Played(asset ?? ((file, graph) => new EffectNodeAssets.LoadedEffect(file, graph, "1", [])));
        var (after, late) = (Short("After", "afterGone"), Short("Late", "lateGone"));
        string[] heard = ["answered", "innerGone", "heldEnded", "outerGone"];
        var outputs = heard.Select(FinishFixtures.Signal).ToArray();
        var (afterGone, playedGone, lateGone) = (FinishFixtures.Signal("afterGone"), FinishFixtures.Signal("played"), FinishFixtures.Signal("lateGone"));
        return new GraphSnapshot([start, both, ask, again, outer, played, after, late, .. outputs, afterGone, playedGone, lateGone],
        [
            new(start.Id, both.Id, "signal", "then"), new(both.Id, outer.Id, "spawn", "then_0"), new(both.Id, played.Id, "spawn", "then_1"),
            new(ask.Id, outer.Id, InPin(outer, "ask"), "then"), new(again.Id, late.Id, "spawn", "then"),
            .. heard.Select((name, index) => new GraphConnectionSnapshot(outer.Id, outputs[index].Id, "signal", OutPin(outer, name))),
            new(outer.Id, after.Id, "spawn", "destroy"), new(after.Id, afterGone.Id, "signal", OutPin(after, "afterGone")), new(played.Id, playedGone.Id, "signal", OutPin(played, "finished")),
            new(late.Id, lateGone.Id, "signal", OutPin(late, "lateGone"))
        ]) { AutoDestroyWhenIdle = false }.Alike();
    }

    private static GraphNodeSnapshot Outer()
    {
        var start = FinishFixtures.Node("OnStart");
        var both = FinishFixtures.Node("Sequence");
        var ask = In("ask");
        var (question, answer) = (In("ask"), Out("answered"));
        var (ended, gone) = (FinishFixtures.Node("OnDestroy"), Out("innerGone"));
        var inner = Group("Inner", [Life(0.19), question, answer, ended, gone],
            [new(question.Id, answer.Id, "signal", "then"), new(ended.Id, gone.Id, "signal", "then")]);
        var (owner, heldGone) = (FinishFixtures.Node("OwnerDestroy"), Out("heldEnded"));
        var (ring, rang, strength) = (Input("ring"), InnerGameIoTests.Node("OutputSignal", ("name", "rang"), ("valueType", 1)),
            FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", 3.0)));
        var held = Group("Held", [Life(0.59), owner, heldGone, ring, rang, strength],
            [new(owner.Id, heldGone.Id, "signal", "then"), new(ring.Id, rang.Id, "signal", "then"), new(strength.Id, rang.Id, "value")]);
        var (over, outerGone) = (FinishFixtures.Node("OnDestroy"), Out("outerGone"));
        var (answered, innerGone, heldEnded) = (Out("answered"), Out("innerGone"), Out("heldEnded"));
        return Group("Outer", [Life(0.49), start, both, ask, inner, held, answered, innerGone, heldEnded, over, outerGone],
        [
            new(start.Id, both.Id, "signal", "then"), new(both.Id, inner.Id, "spawn", "then_0"), new(both.Id, held.Id, "spawn", "then_1"),
            new(ask.Id, inner.Id, InPin(inner, "ask"), "then"),
            new(inner.Id, answered.Id, "signal", OutPin(inner, "answered")), new(inner.Id, innerGone.Id, "signal", OutPin(inner, "innerGone")),
            new(held.Id, heldEnded.Id, "signal", OutPin(held, "heldEnded")), new(over.Id, outerGone.Id, "signal", "then")
        ]);
    }

    private static GraphNodeSnapshot Played(Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect> asset)
    {
        var (destroy, finished) = (FinishFixtures.Node("OnDestroy"), FinishFixtures.Signal("finished"));
        var effect = new GraphSnapshot([FinishFixtures.Cpu(0.26, 0), destroy, finished], [new(destroy.Id, finished.Id, "signal", "then")])
            { AutoDestroyWhenIdle = true }.Alike();
        return EffectNodeAssets.CreateNode(asset("burst.lfxproj", effect), null, null, 0, 0);
    }

    // A group of 0.09 s whose On Destroy sends a Signal.
    private static GraphNodeSnapshot Short(string name, string signal)
    {
        var (ended, gone) = (FinishFixtures.Node("OnDestroy"), Out(signal));
        return Group(name, [Life(0.09), ended, gone], [new(ended.Id, gone.Id, "signal", "then")]);
    }

    private static GraphNodeSnapshot Group(string name, GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] edges) =>
        FinishFixtures.Node("SpawnableGroup") with { Name = name, ChildGraph = new(nodes, edges) };
    private static GraphNodeSnapshot Life(double seconds) => FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", seconds));
    private static GraphNodeSnapshot Input(string name) => FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", name));
    private static GraphNodeSnapshot In(string name) => FinishFixtures.Node("SpawnInputSignal") with { Name = name };
    private static GraphNodeSnapshot Out(string name) => FinishFixtures.Node("SpawnOutputSignal") with { Name = name };
    private static string InPin(GraphNodeSnapshot group, string name) =>
        SpawnableGroupSchema.PortId(group.ChildGraph!.Nodes.Single(node => node.Kind.Value == "SpawnInputSignal" && node.Name == name).Id);
    private static string OutPin(GraphNodeSnapshot group, string name) =>
        SpawnableGroupSchema.OutputPortId(group.ChildGraph!.Nodes.Single(node => node.Kind.Value == "SpawnOutputSignal" && node.Name == name).Id);
}
