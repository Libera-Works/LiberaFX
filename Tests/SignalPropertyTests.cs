using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// docs/design/game-api.md §8: an Output Signal brings the Output Properties as they were at the end of the step in which it was
// sent, and those of the instance that sent it.
internal static class SignalPropertyTests
{
    // The C results.
    private const int Ok = 0, QueueRejected = 6, NotReady = 7, NodeNotFound = 8;

    public static void Run()
    {
        StepsInOneAdvance();
        BetweenAdvances();
        InstancesInOneAdvance();
        EndsInTheStep();
        InstanceSignals();
        InstancesInInstances();
        StopInTheHandler();
        Matrices();
        OverTheLimit();
        Nothing();
        Console.WriteLine("PASS Output Signals bring the Output Properties of their step and instance");
    }

    private static void StepsInOneAdvance()
    {
        var (start, all, age, shown) = (Node("OnStart"), Node("Sequence", ("outputs", 3)), Node("EffectAge"), Node("OutputProperty", ("name", "Age"), ("valueType", 0)));
        var cards = new[] { "One", "Two", "Three" }.Select(name => Node("OutputSignal", ("name", name))).ToArray();
        var waits = new[] { 1, 2, 2 }.Select(steps => Node("Delay", ("seconds", steps / 120.0))).ToArray();
        var graph = new GraphSnapshot([start, all, age, shown, .. cards, .. waits],
        [
            Then(start, all), new(age.Id, shown.Id, "value", "value"),
            .. waits.Select((wait, index) => new GraphConnectionSnapshot(all.Id, wait.Id, "signal", SequenceSchema.OutputId(index))),
            .. waits.Select((wait, index) => Then(wait, cards[index]))
        ]) { FixedStepRate = 120, AutoDestroyWhenIdle = false };
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(graph));
        host.Advance(1); // two steps
        var signals = Signals(host.Events());
        Require(signals.Length == 3, "three Signals in one advance: " + signals.Length);
        Has(host, signals[0], "Age", 1 / 120.0, "the first step's value");
        Has(host, signals[1], "Age", 2 / 120.0, "the second step's value");
        Require(signals[1].Properties == signals[2].Properties && signals[0].Properties != signals[1].Properties, "the Signals of one step share a copy");
    }

    private static void BetweenAdvances()
    {
        var (level, shown, ping, card) = (Card("InputProperty", "Level"), Card("OutputProperty", "Shown"), Node("InputSignal", ("name", "Ping")), Node("OutputSignal", ("name", "Pong")));
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(new GraphSnapshot([level, shown, ping, card], [new(level.Id, shown.Id, "value", "value"), Then(ping, card)])));
        host.Set("Level", 3);
        host.Advance(1);
        host.Fire("Ping");
        host.Set("Level", 4);
        host.Advance(2);
        host.Fire("Ping");
        host.Advance(3);
        // Both waited in the queue over advances.
        var signals = Signals(host.Events());
        Require(signals.Length == 2, "two Signals");
        Has(host, signals[0], "Shown", 3, "it waited over two advances");
        Has(host, signals[1], "Shown", 4, "it waited over one");
        Has(host, signals[0], "Shown", 3, "a second reading");
        Require(host.Property(signals[0], "Other").Result == NodeNotFound, "a name that is not there");
        host.Advance(4);
        Require(host.Property(signals[1], "Shown") is { Result: NotReady, Values.Length: 0 }, "after the next advance its values are gone: " + host.Property(signals[1], "Shown").Result);
    }

    private static void InstancesInOneAdvance()
    {
        using var host = new InnerGameIoTests.Host(Compile(Voice("Heat", "Ping", "S")));
        host.Set("Life", 1000);
        host.Advance(1);
        host.Fire("Go", 7);
        host.Fire("Go", 8);
        host.Advance(2);
        host.Events();
        host.Fire("Ping");
        host.Advance(3);
        Heats(host, "S", "7; 8", "each Signal has its own instance's value, not the youngest one's");
        host.Set("Life", 0.5 / 60); // the next instances end in their first frame
        host.Advance(4);
        host.Fire("Go", 9);
        host.Fire("Go", 10);
        host.Advance(5);
        host.Events();
        host.Fire("Ping");
        Heats(host, "S", "7; 8", "the ended ones send no more");
    }

    private static void EndsInTheStep()
    {
        using var host = new InnerGameIoTests.Host(Compile(Voice("Heat", "OnDestroy", "Over")));
        host.Set("Life", 1.5 / 60);
        host.Advance(1);
        host.Fire("Go", 7);
        host.Set("Life", 1000);
        host.Advance(2);
        host.Fire("Go", 8);
        host.Events();
        host.Advance(3);
        Heats(host, "Over", "7", "an instance that ended in the step has its last value while a younger one runs");
        host.Set("Life", 0.5 / 60);
        host.Advance(4);
        host.Fire("Go", 9);
        host.Events();
        host.Advance(5);
        Heats(host, "Over", "9", "born and ended in one advance");
    }

    private static void InstanceSignals()
    {
        var (heat, ping, shown, card) = (Node("SpawnInputFloat"), Node("InputSignal", ("name", "Ping")), Node("InstanceOutputProperty", ("name", "Own"), ("valueType", 0)), Node("InstanceOutputSignal", ("name", "Mine")));
        var group = InnerGameIoTests.Group([heat, ping, shown, card], new(heat.Id, shown.Id, "value"), Then(ping, card));
        var go = Node("InputSignal", ("name", "Go"), ("valueType", 1));
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(new([go, group], [new(go.Id, group.Id, "spawn", "then"), new(go.Id, group.Id, SpawnableGroupSchema.PortId(heat.Id), "value")])));
        host.Advance(1);
        host.Fire("Go", 7);
        host.Fire("Go", 8);
        host.Fire("Ping");
        var signals = host.Events().Where(item => item.InGroup).ToArray();
        Require(signals.Length == 2, "an Instance Output Signal of each: " + signals.Length);
        Has(host, signals[0], "Own", 7, "the first instance's own property");
        Has(host, signals[1], "Own", 8, "the second one's");
    }

    // Outer instances 7 and 8 with an inner one each. The Signal goes up two levels, and the effect has both values.
    private static void InstancesInInstances()
    {
        var (heat, start, twice) = (Node("SpawnInputFloat"), Node("OnStart"), Node("Multiply", ("b", 3.0)));
        var (taken, ping, told, card) = (Node("SpawnInputFloat"), Node("InputSignal", ("name", "Ping")), Card("OutputProperty", "Inner"), Node("OutputSignal", ("name", "S")));
        var inner = InnerGameIoTests.Group([taken, ping, told, card], new(taken.Id, told.Id, "value"), Then(ping, card));
        var outerShown = Card("OutputProperty", "Heat");
        var outer = InnerGameIoTests.Group([heat, start, twice, inner, outerShown], new(start.Id, inner.Id, "spawn", "then"), new(heat.Id, twice.Id, "a"),
            new(twice.Id, inner.Id, SpawnableGroupSchema.PortId(taken.Id)), new(heat.Id, outerShown.Id, "value"));
        var go = Node("InputSignal", ("name", "Go"), ("valueType", 1));
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(new([go, outer], [new(go.Id, outer.Id, "spawn", "then"), new(go.Id, outer.Id, SpawnableGroupSchema.PortId(heat.Id), "value")])));
        host.Advance(1);
        host.Fire("Go", 7);
        host.Fire("Go", 8);
        host.Advance(2);
        host.Events();
        host.Fire("Ping");
        host.Advance(3);
        var events = host.Events();
        var heard = Signals(events).Select(signal => $"{Value(host, signal, "Heat")}/{Value(host, signal, "Inner")}").Order(StringComparer.Ordinal);
        Require(string.Join("; ", heard) == "7/21; 8/24", "the values of both instances a Signal came through: " + string.Join("; ", heard));
        Require(events.All(item => item.Properties != 0), "reading the instances' values tells the game nothing new");
    }

    private static void StopInTheHandler()
    {
        using var host = new InnerGameIoTests.Host(Compile(Voice("Heat", "Ping", "S")));
        host.Set("Life", 1000);
        host.Advance(1);
        host.Fire("Go", 7);
        host.Fire("Go", 8);
        host.Fire("Ping");
        var signals = Signals(host.Events());
        Require(signals.Length == 2, "two Signals");
        Has(host, signals[0], "Heat", 7, "before the stop");
        host.Stop();
        Has(host, signals[0], "Heat", 7, "after the stop");
        Has(host, signals[1], "Heat", 8, "the other Signal, after the stop");
        Require(host.Events().Count == 0, "nothing more after the stop");
    }

    private static void Matrices()
    {
        var (value, shown, card, ping) = (Node("InputProperty", ("name", "In"), ("valueType", 5)), Node("OutputProperty", ("name", "Out"), ("valueType", 5)), Node("OutputSignal", ("name", "S"), ("valueType", 6)), Node("InputSignal", ("name", "Ping")));
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(new GraphSnapshot([value, shown, card, ping], [new(value.Id, shown.Id, "value", "value"), new(value.Id, card.Id, "value", "value"), Then(ping, card)])));
        var matrix = Enumerable.Range(1, 12).Select(number => (double)number).Concat([0, 0, 0, 1]).ToArray();
        host.Set("In", matrix);
        host.Advance(1);
        host.Events();
        host.Fire("Ping");
        var signal = Signals(host.Events()).Single();
        Require(signal.Values.SequenceEqual(matrix) && host.Property(signal, "Out") is { Result: Ok } read && read.Values.SequenceEqual(matrix), "a Matrix as value and as property");
    }

    private static void OverTheLimit()
    {
        const int matrices = 8, fits = 65536 / (matrices * 16), counter = 11;
        var (card, ping) = (Node("OutputSignal", ("name", "S")), Node("InputSignal", ("name", "Ping")));
        var shown = Enumerable.Range(0, matrices).Select(index => Node("OutputProperty", ("name", "M" + index), ("valueType", 5))).ToArray();
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(new GraphSnapshot([card, ping, .. shown], [Then(ping, card)])));
        for (var index = 0; index < fits + 3; ++index) host.Fire("Ping");
        var signals = Signals(host.Events());
        Require(signals.Length == fits + 3, "every Signal arrives: " + signals.Length);
        Require(signals.Take(fits).All(signal => host.Property(signal, "M7").Result == Ok), "up to the limit with properties");
        var over = signals.Skip(fits).Select(signal => host.Property(signal, "M7").Result).Distinct().ToArray();
        Require(over is [QueueRejected], "beyond it without: " + string.Join(",", over));
        Require(host.Counter(counter) == 3, "and counted: " + host.Counter(counter));
        host.Advance(1);
        host.Fire("Ping");
        Require(host.Property(Signals(host.Events()).Single(), "M7").Result == Ok, "after the game took them there is room again");
    }

    private static void Nothing()
    {
        var (card, ping) = (Node("OutputSignal", ("name", "S")), Node("InputSignal", ("name", "Ping")));
        using var host = new InnerGameIoTests.Host(SpawnableGroupPackage.Compile(new GraphSnapshot([card, ping], [Then(ping, card)])));
        host.Fire("Ping");
        var signal = Signals(host.Events()).Single();
        Require(signal.Properties == 0 && host.Property(signal, "Any").Result == NodeNotFound, "an effect without Output Properties copies nothing");
    }

    // ---- Playing ----

    private static void Heats(InnerGameIoTests.Host host, string signal, string expected, string label)
    {
        var heard = string.Join("; ", Signals(host.Events()).Select(item => Value(host, item, "Heat")));
        Require(heard == expected, $"{label} ({signal}): heard '{heard}', expected '{expected}'");
    }

    private static string Value(InnerGameIoTests.Host host, InnerGameIoTests.Heard signal, string name)
    {
        var (result, values) = host.Property(signal, name);
        return result == Ok ? string.Join(' ', values.Select(value => value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture))) : "result " + result;
    }

    private static void Has(InnerGameIoTests.Host host, InnerGameIoTests.Heard signal, string name, double expected, string label)
    {
        var (result, values) = host.Property(signal, name);
        Require(result == Ok && values.Length == 1 && Math.Abs(values[0] - expected) < 1e-6, $"{label}: result {result}, {string.Join(' ', values)}, expected {expected}");
    }

    // The effect's own Output Signals.
    private static InnerGameIoTests.Heard[] Signals(IReadOnlyList<InnerGameIoTests.Heard> events) => [.. events.Where(item => !item.InGroup && item.IsSignal)];

    // ---- Graphs ----

    // "Go" spawns an instance with a value and the length "Life"; it has the value in an Output Property, and `on` sends a Signal.
    private static GraphNodeSnapshot[] Voice(string property, string on, string signal)
    {
        var (heat, lives, life) = (Node("SpawnInputFloat"), Node("SpawnInputFloat", ("value", 1000.0)), Node("LifeTime"));
        var (shown, sends, card) = (Card("OutputProperty", property), on == "OnDestroy" ? Node(on) : Node("InputSignal", ("name", on)), Node("OutputSignal", ("name", signal)));
        return [InnerGameIoTests.Group([heat, lives, life, shown, sends, card], new(lives.Id, life.Id, "seconds"), new(heat.Id, shown.Id, "value"), Then(sends, card)), heat, lives];
    }

    private static SpawnableGroupPackage Compile(GraphNodeSnapshot[] voice)
    {
        var (group, go, life) = (voice[0], Node("InputSignal", ("name", "Go"), ("valueType", 1)), Node("InputProperty", ("name", "Life"), ("valueType", 0)));
        return SpawnableGroupPackage.Compile(new([group, go, life], [new(go.Id, group.Id, "spawn", "then"), new(go.Id, group.Id, SpawnableGroupSchema.PortId(voice[1].Id), "value"), new(life.Id, group.Id, SpawnableGroupSchema.PortId(voice[2].Id), "value")]));
    }

    private static GraphNodeSnapshot Card(string kind, string name) => Node(kind, ("name", name), ("valueType", 0));
    private static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values) => InnerGameIoTests.Node(kind, values);
    private static GraphConnectionSnapshot Then(GraphNodeSnapshot from, GraphNodeSnapshot to) => new(from.Id, to.Id, "signal", "then");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Signal properties: " + message);
    }
}
