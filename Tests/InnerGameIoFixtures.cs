using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #369 R4 (docs/design/root-as-spawnable.md §8.5): small effects with a script each, for what Core does with Game I/O inside
// Spawnable Groups. InnerGameIoPlayed plays them through the C ABI; --inner-game-io-fixtures <folder> writes <name>.lfxp and
// <name>.txt for native tests. A script has one step per line:
//   needs A B N (some)      the parts of §8.5 it needs. A: refresh before delivery. B: values upwards, header flag 8192.
//                           N: a Signal that enters an instance goes on into the groups inside it
//   set <name> <values>     set_game_property (a spawn reads it from the next step on)
//   fire <name> [<values>]  fire_game_signal / fire_game_signal_value (numeric)
//   step <n>                n advances of 1/60 s; the host was advanced once at time 0 with delta 0 before the script
//   value <name> <values>   the last event the effect's Output Property has sent has these values
//   quiet <name>            the output has sent no event since the last check of it
//   events <name> <values>; <values>; ...   exactly these events since the last check of it, in any order between instances
//   own <name> <values>; ...                the same for the instances' outputs (instance id not 0) of that name
//   inside <instance> <n>   n running instances have this parent instance id (the Spawn event's; 0 is the effect itself)
// Names of the instances' own outputs begin with "own". They carry what the instance sends by the effect's card as well (for a Matrix its first row), so a
// Core without part B can play the scripts too, and the value the game should get is worked out from them ("reference").
internal static class InnerGameIoFixtures
{
    internal sealed record Case(string Name, string Needs, SpawnableGroupPackage Package, string Script)
    {
        public string Text => $"needs {Needs}\n" + string.Join('\n', Script.Split('\n', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries)) + "\n";
    }

    internal static void Write(string folder)
    {
        Directory.CreateDirectory(folder);
        foreach (var item in All())
        {
            File.WriteAllBytes(Path.Combine(folder, item.Name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(item.Package));
            File.WriteAllText(Path.Combine(folder, item.Name + ".txt"), item.Text);
        }
        Console.WriteLine($"Game I/O inside groups: {All().Count} packages with scripts written to {folder}.");
    }

    internal static IReadOnlyList<Case> All()
    {
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 } root ? root : Path.GetTempPath(), "inner-played-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try { return [.. SignalsIn(folder), .. Properties(folder), .. SignalsOut(folder)]; }
        finally { Directory.Delete(folder, true); }
    }

    // ---- A: the value of a Signal goes into the running instances in the same call ----

    private static IEnumerable<Case> SignalsIn(string folder)
    {
        yield return Make("signal-in", "A", Root(Voice(Echo("Hit", 1))), """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            step 2
            fire Hit 7
            own ownHit 7; 7
            fire Hit 8
            fire Hit 9
            own ownHit 8; 8; 9; 9
            step 1
            own ownHit
            """);
        yield return Make("signal-in-types", "A", Root(Voice(Echo("Hit", 3), Turned())), """
            set Life 10
            step 1
            fire Go 1
            step 2
            fire Hit 1 2 3
            fire Turn 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16
            fire Hit 4 5 6
            own ownHit 1 2 3; 4 5 6
            own ownTurn 4 8 12
            """);
        // No value goes up or down here: only the Signal has to reach the inner instances.
        yield return Make("signal-nested", "N", Root(Voice(Inner(OwnSound("Ping")))), """
            set Life 10
            step 1
            fire Go 1
            step 2
            fire Go 2
            step 2
            fire Ping
            own ownSound 1; 2
            step 1
            own ownSound
            """);
        // The Signal spawns the inner instances: each belongs to the outer instance the Signal went through, and has its value.
        yield return Make("signal-nested-spawn", "N", Root(Voice(Inner(OwnSound("OnStart"), from: "Ping"))), """
            set Life 10
            step 1
            fire Go 1
            step 2
            fire Go 2
            step 2
            own ownSound
            fire Ping
            step 2
            own ownSound 1; 2
            inside 0 2
            inside 1 1
            inside 2 1
            """);
        // Hit goes through the outer group, which has two running instances, into the inner one.
        yield return Make("signal-in-nested", "A N", Root(Voice(Inner(Echo("Hit", 1)))), """
            set Life 10
            step 1
            fire Go 1
            step 2
            fire Go 2
            step 2
            fire Hit 7
            fire Hit 8
            own ownHit 7; 7; 8; 8
            """);
        var child = Child(folder, "echo", Echo("Hit", 1));
        var (first, second) = (Placed(child), Placed(child));
        yield return Make("signal-in-effect-twice", "A N", Playing([first, second], [.. Into(first, "Hit", "HitA"), .. Into(second, "Hit", "HitB")]), """
            step 2
            fire HitA 7
            own ownHit 7
            fire HitB 8
            fire HitA 9
            own ownHit 8; 9
            """);
    }

    // ---- B without a Signal: the value of the youngest running instance ----

    private static IEnumerable<Case> Properties(string folder)
    {
        const string youngest = """
            set Life 10
            step 1
            fire Go 1
            step 2
            value Heat 1
            set Life 0.5
            step 1
            fire Go 2
            step 2
            value Heat 2
            step 10
            quiet Heat
            step 40
            value Heat 1
            step 10
            quiet Heat
            set Life 0.5
            step 1
            fire Go 3
            step 2
            value Heat 3
            step 600
            value Heat 1
            step 10
            quiet Heat
            fire Go 4
            step 2
            value Heat 4
            """;
        yield return Make("property", "B", Root(Voice(Heat())), youngest);
        // The groups' CPU particles are a step of their own, which more than one thread may run.
        yield return Make("property-particles", "B", Root(Voice(Heat(), Particles())), youngest);
        // Both groups write one entry: the youngest instance of the two. Other: an older instance of the second group.
        var other = Voice(Heat()) with { Go = "Other" };
        yield return Make("property-two-groups", "B", Root(Voice(Heat()), other), """
            set Life 10
            step 1
            fire Other 5
            step 2
            value Heat 5
            set Life 0.5
            step 1
            fire Go 6
            step 2
            value Heat 6
            step 40
            value Heat 5
            step 1
            fire Go 7
            step 1
            fire Other 8
            step 2
            value Heat 8
            """);
        // The inner group's instance gives the outer instance its value, which stays when the inner one ends after 0.25 s; the
        // youngest outer one gives the effect's.
        yield return Make("property-nested", "B", Root(Voice(Inner(Heat(), 0.25))), """
            set Life 10
            step 1
            fire Go 1
            step 3
            value Heat 1
            set Life 0.5
            step 1
            fire Go 2
            step 3
            value Heat 2
            step 40
            value Heat 1
            step 10
            quiet Heat
            """);
        yield return Make("property-matrix", "B", Root(Voice(Matrix("OutputProperty")) with { Wide = true }), """
            set Life 10
            step 1
            fire Go 1 2 3 4
            step 2
            value Heat 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 0
            set Life 0.5
            step 1
            fire Go 5 6 7 8
            step 2
            value Heat 5 6 7 8 0 0 0 0 0 0 0 0 0 0 0 0
            step 40
            value Heat 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 0
            """);
        var child = Child(folder, "heat", Heat());
        var (first, second) = (Placed(child), Placed(child));
        yield return Make("property-effect-twice", "B", Playing([first, second], [.. Sets(first, "Power", "PowerA"), .. Sets(second, "Power", "PowerB"),
            .. Gets(first, "Heat", "HeatA"), .. Gets(second, "Heat", "HeatB")]), """
            set PowerA 3
            set PowerB 4
            step 3
            value HeatA 3
            value HeatB 4
            step 10
            quiet HeatA
            quiet HeatB
            set PowerB 5
            step 3
            value HeatB 5
            quiet HeatA
            """);
    }

    // ---- B with a Signal: one event for each firing, with the value of the instance that fired ----

    private static IEnumerable<Case> SignalsOut(string folder)
    {
        const string each = """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            step 2
            set Life 0.5
            step 1
            fire Go 3
            step 2
            fire Ping
            events Sound 1; 2; 3
            fire Ping
            fire Ping
            events Sound 1; 1; 2; 2; 3; 3
            step 40
            fire Ping
            events Sound 1; 2
            step 600
            fire Ping
            events Sound
            """;
        yield return Make("signal-out", "B", Root(Voice(Sound("Ping"))), each);
        yield return Make("signal-out-particles", "B", Root(Voice(Sound("Ping"), Particles())), each);
        // During a step: On Start of three instances spawned in one frame.
        yield return Make("signal-out-start", "B", Root(Voice(Sound("OnStart"))), """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            fire Go 3
            step 2
            events Sound 1; 2; 3
            step 10
            quiet Sound
            fire Go 4
            step 2
            events Sound 4
            """);
        // The way up alone: the inner instances fire by themselves in the step they start in.
        yield return Make("signal-out-nested-start", "B", Root(Voice(Inner(Sound("OnStart")))), """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            step 3
            events Sound 1; 2
            """);
        // Two outer instances with an inner one each fire in one call: the value goes up with its Signal.
        yield return Make("signal-out-nested", "B N", Root(Voice(Inner(Sound("Ping")))), """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            step 3
            fire Ping
            events Sound 1; 2
            fire Ping
            fire Ping
            events Sound 1; 1; 2; 2
            """);
        yield return Make("signal-out-matrix", "B", Root(Voice(Matrix("OutputSignal")) with { Wide = true }), """
            set Life 10
            step 1
            fire Go 1 2 3 4
            fire Go 5 6 7 8
            step 2
            fire Ping
            events Sound 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 0; 5 6 7 8 0 0 0 0 0 0 0 0 0 0 0 0
            """);
        var child = Child(folder, "sound", Sound("Ping"));
        var (first, second) = (Placed(child), Placed(child));
        yield return Make("signal-out-effect-twice", "B N", Playing([first, second], [.. Sets(first, "Power", "PowerA"), .. Sets(second, "Power", "PowerB"),
            .. Into(first, "Ping", "PingA", 0), .. Into(second, "Ping", "PingB", 0), .. From(first, "Sound", "SoundA"), .. From(second, "Sound", "SoundB")]), """
            set PowerA 3
            set PowerB 4
            step 3
            fire PingA
            events SoundA 3
            quiet SoundB
            fire PingB
            fire PingA
            events SoundA 3
            events SoundB 4
            """);
        // In and out again in one call.
        yield return Make("signal-through", "A B", Root(Voice(_ =>
        {
            var (hit, both, sound) = (Card("InputSignal", "Hit", 1), Node("Sequence"), Out("OutputSignal", "Sound", 1));
            return (new[] { hit, both, sound.Own, sound.Card }, [new(hit.Id, both.Id, "signal", "then"), new(both.Id, sound.Own.Id, "signal", SequenceSchema.OutputId(0)),
                new(both.Id, sound.Card.Id, "signal", SequenceSchema.OutputId(1)), new(hit.Id, sound.Own.Id, "value", "value"), new(hit.Id, sound.Card.Id, "value", "value")]);
        })), """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            step 2
            fire Hit 7
            fire Hit 8
            events Sound 7; 7; 8; 8
            """);
    }

    // ---- The graphs ----

    // What a Voice holds besides its Life Time; "heat" is the value its instance was spawned with.
    private delegate (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges) Part(GraphNodeSnapshot heat);

    // A Spawnable Group whose instances keep the value of the Signal that spawned them ("Go") and live as long as "Life" said then.
    private sealed record VoiceOf(Part[] Parts)
    {
        public string Go { get; init; } = "Go";
        public bool Wide { get; init; } // a Vector4 instead of a Float
        public bool Live { get; init; }
    }

    private static VoiceOf Voice(params Part[] parts) => new(parts);

    private static (GraphNodeSnapshot Group, string Heat, string Life) Build(VoiceOf voice, double seconds = 1000)
    {
        var heat = Node(voice.Wide ? "SpawnInputVector4" : "SpawnInputFloat", ("bindingMode", voice.Live ? 1 : 0));
        var (lives, life) = (Node("SpawnInputFloat", ("value", seconds)), Node("LifeTime"));
        var parts = voice.Parts.Select(part => part(heat)).ToArray();
        return (InnerGameIoTests.Group([heat, lives, life, .. parts.SelectMany(part => part.Nodes)], [new(lives.Id, life.Id, "seconds"), .. parts.SelectMany(part => part.Edges)]),
            SpawnableGroupSchema.PortId(heat.Id), SpawnableGroupSchema.PortId(lives.Id));
    }

    private static GraphSnapshot Root(params VoiceOf[] voices)
    {
        var life = Card("InputProperty", "Life", 0);
        var (nodes, edges) = (new List<GraphNodeSnapshot> { life }, new List<GraphConnectionSnapshot>());
        foreach (var voice in voices)
        {
            var (group, heat, seconds) = Build(voice);
            var go = Card("InputSignal", voice.Go, voice.Wide ? 4 : 1);
            nodes.AddRange([group, go]);
            edges.AddRange([new(go.Id, group.Id, "spawn", "then"), new(go.Id, group.Id, heat, "value"), new(life.Id, group.Id, seconds, "value")]);
        }
        return new(nodes, edges);
    }

    // The same contents one Spawnable Group further in, with the outer instance's value: one instance from its start, or one for each Signal.
    private static Part Inner(Part part, double life = 1000, string from = "OnStart") => heat =>
    {
        var (group, port, _) = Build(Voice(part), life);
        var start = from == "OnStart" ? Node("OnStart") : Card("InputSignal", from, 0);
        return ([start, group], [new(start.Id, group.Id, "spawn", "then"), new(heat.Id, group.Id, port)]);
    };

    private static Part Echo(string name, int type) => _ =>
    {
        var (hit, own) = (Card("InputSignal", name, type), Card("InstanceOutputSignal", "own" + name, type));
        return ([hit, own], [new(hit.Id, own.Id, "signal", "then"), new(hit.Id, own.Id, "value", "value")]);
    };

    // An instance has no output for a Matrix: it sends the Translation (the fourth lane of rows 0 to 2).
    private static Part Turned() => _ =>
    {
        var (turn, axes, own) = (Card("InputSignal", "Turn", 6), Node("MatrixAxes"), Card("InstanceOutputSignal", "ownTurn", 3));
        return ([turn, axes, own], [new(turn.Id, own.Id, "signal", "then"), new(turn.Id, axes.Id, "matrix", "value"), new(axes.Id, own.Id, "value", "translation")]);
    };

    private static Part Heat() => heat =>
    {
        var (own, card) = Out("OutputProperty", "Heat", 0);
        return ([own, card], [new(heat.Id, own.Id, "value"), new(heat.Id, card.Id, "value")]);
    };

    // From: the Input Signal's name, or "OnStart".
    private static Part Sound(string from) => heat =>
    {
        var signal = from == "OnStart" ? Node("OnStart") : Card("InputSignal", from, 0);
        var (own, card) = Out("OutputSignal", "Sound", 1);
        var both = Node("Sequence");
        return ([signal, both, own, card], [new(signal.Id, both.Id, "signal", "then"), new(both.Id, own.Id, "signal", SequenceSchema.OutputId(0)),
            new(both.Id, card.Id, "signal", SequenceSchema.OutputId(1)), new(heat.Id, own.Id, "value"), new(heat.Id, card.Id, "value")]);
    };

    private static Part OwnSound(string from) => heat =>
    {
        var (signal, own) = (from == "OnStart" ? Node("OnStart") : Card("InputSignal", from, 0), Card("InstanceOutputSignal", "ownSound", 1));
        return ([signal, own], [new(signal.Id, own.Id, "signal", "then"), new(heat.Id, own.Id, "value")]);
    };

    // A Matrix with the instance's Vector4 as its first row, as "Heat" or as the value of "Sound".
    private static Part Matrix(string kind) => heat =>
    {
        var signal = kind == "OutputSignal";
        var matrix = Node("MatrixCompose");
        var rows = Enumerable.Range(1, 3).Select(row => (Node: Node("FloatX4", ("value", new[] { 0.0, 0, 0, 0 })), Pin: "row" + row)).ToArray();
        // The instance's own output sends the row alone.
        var (own, card) = (Card("Instance" + kind, signal ? "ownSound" : "ownHeat", signal ? 4 : 3), Card(kind, signal ? "Sound" : "Heat", signal ? 6 : 5));
        var nodes = new List<GraphNodeSnapshot> { matrix, own, card };
        var edges = new List<GraphConnectionSnapshot> { new(heat.Id, matrix.Id, "row0"), new(heat.Id, own.Id, "value"), new(matrix.Id, card.Id, "value", "value") };
        foreach (var (node, pin) in rows)
        {
            nodes.Add(node);
            edges.Add(new(node.Id, matrix.Id, pin));
        }
        if (signal)
        {
            var (ping, both) = (Card("InputSignal", "Ping", 0), Node("Sequence"));
            nodes.AddRange([ping, both]);
            edges.AddRange([new(ping.Id, both.Id, "signal", "then"), new(both.Id, own.Id, "signal", SequenceSchema.OutputId(0)), new(both.Id, card.Id, "signal", SequenceSchema.OutputId(1))]);
        }
        return ([.. nodes], [.. edges]);
    };

    private static Part Particles() => _ => ([FinishFixtures.Cpu(0.1, 200)], []);

    // An effect file: one instance from its start, with the live value of the Input Property "Power".
    private static EffectNodeAssets.LoadedEffect Child(string folder, string name, params Part[] parts)
    {
        var (group, heat, _) = Build(Voice(parts) with { Live = true });
        var (start, power) = (Node("OnStart"), Card("InputProperty", "Power", 0));
        var path = Path.Combine(folder, name + ".lfxproj");
        GlobalGameIoTests.WriteProject(path, new([start, power, group], [new(start.Id, group.Id, "spawn", "then"), new(power.Id, group.Id, heat, "value")]));
        return EffectNodeAssets.Load(path);
    }

    private static GraphNodeSnapshot Placed(EffectNodeAssets.LoadedEffect effect) => EffectNodeAssets.CreateNode(effect, null, null, 0, 0);

    private static GraphSnapshot Playing(GraphNodeSnapshot[] effects, (GraphNodeSnapshot Card, GraphConnectionSnapshot[] Edges)[] cards)
    {
        var (start, both) = (Node("OnStart"), Node("Sequence"));
        return new([start, both, .. effects, .. cards.Select(card => card.Card)], [new(start.Id, both.Id, "signal", "then"),
            .. effects.Select((effect, index) => new GraphConnectionSnapshot(both.Id, effect.Id, "spawn", SequenceSchema.OutputId(index))), .. cards.SelectMany(card => card.Edges)]);
    }

    private static string Pin(GraphNodeSnapshot effect, string name, bool output = false)
    {
        var pins = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(effect.Kind)!, effect.ChildGraph);
        return output ? pins.OutputPorts!.Single(port => port.Name == name).Id : pins.InputPorts!.Single(port => port.Name == name).Id;
    }

    private static (GraphNodeSnapshot, GraphConnectionSnapshot[])[] Into(GraphNodeSnapshot effect, string pin, string name, int type = 1)
    {
        var card = Card("InputSignal", name, type);
        return [(card, [new(card.Id, effect.Id, Pin(effect, pin), "then"), .. type == 0 ? Array.Empty<GraphConnectionSnapshot>() : [new(card.Id, effect.Id, Pin(effect, pin + ": value"), "value")]])];
    }

    private static (GraphNodeSnapshot, GraphConnectionSnapshot[])[] From(GraphNodeSnapshot effect, string pin, string name)
    {
        var card = Card("OutputSignal", name, 1);
        return [(card, [new(effect.Id, card.Id, "signal", Pin(effect, pin, true)), new(effect.Id, card.Id, "value", Pin(effect, pin + ": value", true))])];
    }

    private static (GraphNodeSnapshot, GraphConnectionSnapshot[])[] Sets(GraphNodeSnapshot effect, string pin, string name)
    {
        var card = Card("InputProperty", name, 0);
        return [(card, [new(card.Id, effect.Id, Pin(effect, pin), "value")])];
    }

    private static (GraphNodeSnapshot, GraphConnectionSnapshot[])[] Gets(GraphNodeSnapshot effect, string pin, string name)
    {
        var card = Card("OutputProperty", name, 0);
        return [(card, [new(effect.Id, card.Id, "value", Pin(effect, pin, true))])];
    }

    private static Case Make(string name, string needs, GraphSnapshot graph, string script)
    {
        GraphValidator.ValidateDocument(graph);
        return new(name, needs, SpawnableGroupPackage.Compile(graph) with { AutoDestroyWhenIdle = false }, script);
    }

    // The instance's own output and the effect's card, with the same value.
    private static (GraphNodeSnapshot Own, GraphNodeSnapshot Card) Out(string kind, string name, int type) => (Card("Instance" + kind, "own" + name, type), Card(kind, name, type));
    private static GraphNodeSnapshot Card(string kind, string name, int type) => Node(kind, ("name", name), ("valueType", type));
    private static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values) => InnerGameIoTests.Node(kind, values);
}
