using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #369 R4 (docs/design/root-as-spawnable.md §8.5): small effects with a script each, for what Core does with Game I/O inside
// Spawnable Groups. InnerGameIoPlayed plays them through the C ABI; --inner-game-io-fixtures <folder> writes <name>.lfxp and
// <name>.txt for native tests. A script has one step per line:
//   needs A B N (some)      the parts of §8.5 it needs. A: refresh before delivery. B: values upwards, header flag 8192.
//                           N: a Signal that enters an instance goes on into the groups inside it. R: an output also has a
//                           value of the root's own, which the instances' outputs do not show (no "reference")
//   set <name> <values>     set_game_property (a spawn reads it from the next step on)
//   fire <name> [<values>]  fire_game_signal / fire_game_signal_value (numeric)
//   step <n>                n advances of 1/60 s; the host was advanced once at time 0 with delta 0 before the script
//   value <name> <values>   the last event the effect's Output Property has sent has these values
//   quiet <name>            the output has sent no event since the last check of it
//   events <name> <values>; <values>; ...   exactly these events since the last check of it, in any order between instances
//   own <name> <values>; ...                the same for the instances' outputs (instance id not 0) of that name
//   inside <instance> <n>   n running instances have this parent instance id (the Spawn event's; 0 is the effect itself)
// Names of the instances' own outputs begin with "own". They carry what the instance sends by the effect's card as well, so a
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
        try { return [.. SignalsIn(folder), .. Properties(folder), .. SignalsOut(folder), .. SignalsBoth(folder)]; }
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
        yield return Make("signal-in-types", "A", Root(Voice(Echo("Hit", 3), Echo("Turn", 6))), """
            set Life 10
            step 1
            fire Go 1
            step 2
            fire Hit 1 2 3
            fire Turn 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16
            fire Hit 4 5 6
            own ownHit 1 2 3; 4 5 6
            own ownTurn 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16
            """);
        // The root works something out from the value, and a live Spawn Input takes the result in.
        var (computed, hit, twice) = (Root(Voice()), Card("InputSignal", "Hit", 1), Node("Multiply", ("b", 2.0)));
        var (taken, told, group) = (Node("SpawnInputFloat", ("bindingMode", 1)), Card("InstanceOutputSignal", "ownHit", 1), computed.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup));
        var (heard, inside) = (Node("SpawnInputSignal"), group.ChildGraph!);
        inside = inside with { Nodes = [.. inside.Nodes, taken, told, heard], Connections = [.. inside.Connections, new(heard.Id, told.Id, "signal", "then"), new(taken.Id, told.Id, "value")] };
        yield return Make("signal-in-computed", "A", computed with
        {
            Nodes = [.. computed.Nodes.Where(node => node != group), group with { ChildGraph = inside }, hit, twice],
            Connections = [.. computed.Connections, new(hit.Id, group.Id, SpawnableGroupSchema.PortId(heard.Id), "then"), new(hit.Id, twice.Id, "a", "value"), new(twice.Id, group.Id, SpawnableGroupSchema.PortId(taken.Id))]
        }, """
            set Life 10
            step 1
            fire Go 1
            step 2
            fire Hit 7
            fire Hit 8
            own ownHit 14; 16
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
        // Godot's game_api_smoke plays it too: forcing an outer instance takes the inner one's report back.
        yield return Make("signal-nested-both", "N", NestedReports(), """
            set Life 10
            step 1
            fire Go 1
            fire Go 2
            step 2
            fire Ping
            own ownSound 1; 1; 2; 2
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
        // #424: an effect starts its property with its Initial value where nothing is wired to the pin; a wire counts before it.
        var starts = ChildOf(folder, "initial", graph => graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Kind.Value != "InputProperty" ? node : node with { Parameters = [.. node.Parameters!, FinishFixtures.Parameter("initialValue", "float", 7)] })]
        }, Heat());
        var (free, wired) = (Placed(starts), Placed(starts));
        yield return Make("property-effect-initial", "B", Playing([free, wired], [.. Sets(wired, "Power", "Power"), .. Gets(free, "Heat", "HeatFree"), .. Gets(wired, "Heat", "HeatWired")]), """
            step 3
            value HeatFree 7
            value HeatWired 0
            set Power 3
            step 3
            quiet HeatFree
            value HeatWired 3
            """);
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
        // The second instance's Life Time ends after 0.5 s and its particles 1 s later: it runs until it is destroyed.
        yield return Make("property-over", "B", Root(Voice(Heat(), Particles(1))), """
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
            step 70
            quiet Heat
            step 40
            value Heat 1
            """);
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
            value Heat 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 1
            set Life 0.5
            step 1
            fire Go 5 6 7 8
            step 2
            value Heat 5 6 7 8 0 0 0 0 0 0 0 0 0 0 0 1
            step 40
            value Heat 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 1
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
            events Sound 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 1; 5 6 7 8 0 0 0 0 0 0 0 0 0 0 0 1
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

    // ---- B with a value of the root's own: each Signal has the value of the place it was fired in ----

    private static IEnumerable<Case> SignalsBoth(string folder)
    {
        yield return Make("signal-both", "B R", WithOwnSound(Root(Voice(Sound("Ping")))), """
            set Life 10
            set Level 100
            step 1
            fire Go 1
            fire Go 2
            step 2
            fire Solo
            events Sound 100
            fire Ping
            events Sound 1; 2; 100
            fire Solo
            fire Ping
            fire Solo
            events Sound 1; 2; 100; 100; 100
            set Level 200
            step 1
            fire Ping
            events Sound 1; 2; 200
            """);
        // During one step: On Start of the root and of the instances it spawns.
        var graph = WithOwnSound(Root(Voice(Sound("OnStart"))), null);
        var (group, sound) = (graph.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup), graph.Nodes.Single(node => node.Kind.Value == "OutputSignal"));
        var (start, both, late, second) = (Node("OnStart"), Node("Sequence"), Voice(Sound("OnStart")), Node("Float", ("value", 5.0)));
        var (other, heat, _) = Build(late);
        yield return Make("signal-both-start", "B R", graph with
        {
            Nodes = [.. graph.Nodes, start, both, other, second],
            Connections = [.. graph.Connections, new(start.Id, both.Id, "signal", "then"), new(both.Id, other.Id, "spawn", SequenceSchema.OutputId(0)),
                new(both.Id, sound.Id, "signal", SequenceSchema.OutputId(1)), new(second.Id, other.Id, heat)]
        }, """
            events Sound 0; 5
            set Level 100
            step 1
            fire Solo
            events Sound 100
            """);
        yield return Make("signal-both-matrix", "B R", WithOwnSound(Root(Voice(Matrix("OutputSignal")) with { Wide = true }), wide: true), """
            set Life 10
            set Level 9 8 7 6
            step 1
            fire Go 1 2 3 4
            step 2
            fire Ping
            events Sound 1 2 3 4 0 0 0 0 0 0 0 0 0 0 0 1; 9 8 7 6 0 1 0 0 0 0 1 0 0 0 0 1
            fire Solo
            events Sound 9 8 7 6 0 1 0 0 0 0 1 0 0 0 0 1
            """);
        // The same effect as an Effect node, and as one of an effect that is an Effect node itself; "Mine" is the player's own.
        var child = ChildOf(folder, "both", graph => WithOwnSound(graph), Sound("Ping"));
        const string played = """
            set Power 3
            set Level 100
            set MyLevel 1000
            step 4
            fire Solo
            events Sound 100
            fire Mine
            events Sound 1000
            fire Ping
            events Sound 3; 100
            fire Ping
            fire Mine
            fire Solo
            events Sound 3; 100; 100; 1000
            """;
        yield return Make("signal-both-effect", "B N R", PlaysBoth(child), played);
        var path = Path.Combine(folder, "outer.lfxproj");
        GlobalGameIoTests.WriteProject(path, PlaysBoth(child) with { AutoDestroyWhenIdle = false });
        yield return Make("signal-both-effect-nested", "B N R", PlaysBoth(EffectNodeAssets.Load(path), "Outer"), """
            set Power 3
            set Level 100
            set MyLevel 1000
            set OuterLevel 10000
            step 6
            fire Ping
            fire Solo
            fire Mine
            fire Outer
            events Sound 3; 100; 100; 1000; 10000
            """);
        // The value stays where it was written: a Delay in the root sends the one that came with the Signal.
        var plain = Placed(Child(folder, "plain", Sound("Ping")));
        var (delay, heard) = (Node("Delay", ("seconds", 0.1)), Card("OutputSignal", "Heard", 1));
        yield return Make("signal-out-delay", "B N R", Playing([plain], [.. Sets(plain, "Power", "Power"), .. Into(plain, "Ping", "Ping", 0),
            (delay, [new(plain.Id, delay.Id, "signal", Pin(plain, "Sound", true))]),
            (heard, [new(delay.Id, heard.Id, "signal", "then"), new(plain.Id, heard.Id, "value", Pin(plain, "Sound: value", true))])]), """
            set Power 3
            step 3
            fire Ping
            quiet Heard
            set Power 5
            step 20
            events Heard 3
            """);
    }

    // Plays an effect of SignalsBoth, passes its inputs on by their names, and gives its Sound a value of its own as well.
    private static GraphSnapshot PlaysBoth(EffectNodeAssets.LoadedEffect effect, string mine = "")
    {
        var node = Placed(effect);
        var (sound, signal, level) = (Card("OutputSignal", "Sound", 1), Card("InputSignal", mine.Length == 0 ? "Mine" : mine, 0), Card("InputProperty", mine.Length == 0 ? "MyLevel" : mine + "Level", 0));
        var cards = From(node, "Sound", sound).Concat([(signal, [new(signal.Id, sound.Id, "signal", "then")]), (level, [new(level.Id, sound.Id, "value", "value")])])
            .Concat(new[] { "Power", "Level" }.SelectMany(name => Sets(node, name, name))).Concat(new[] { "Ping", "Solo" }.SelectMany(name => Into(node, name, name, 0)));
        if (mine.Length > 0) cards = cards.Concat(Sets(node, "MyLevel", "MyLevel")).Concat(Into(node, "Mine", "Mine", 0));
        return Playing([node], [.. cards]);
    }

    // Sound in the root as well: with the value of the Input Property "Level", for the Signals "Solo" and, if any, from.
    private static GraphSnapshot WithOwnSound(GraphSnapshot graph, string? from = "Ping", bool wide = false)
    {
        var (level, solo, card) = (Card("InputProperty", "Level", wide ? 3 : 0), Card("InputSignal", "Solo", 0), Card("OutputSignal", "Sound", wide ? 6 : 1));
        var (nodes, edges) = (new List<GraphNodeSnapshot>(graph.Nodes) { level, solo, card }, new List<GraphConnectionSnapshot>(graph.Connections) { new(solo.Id, card.Id, "signal", "then") });
        if (from is not null)
        {
            var signal = Card("InputSignal", from, 0);
            nodes.Add(signal);
            edges.Add(new(signal.Id, card.Id, "signal", "then"));
        }
        if (!wide) edges.Add(new(level.Id, card.Id, "value", "value"));
        else
        {
            var matrix = Node("MatrixCompose");
            nodes.Add(matrix);
            edges.AddRange([new(level.Id, matrix.Id, "row0", "value"), new(matrix.Id, card.Id, "value", "value")]);
        }
        return graph with { Nodes = nodes, Connections = edges };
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

    // Ping: every outer instance and the one inside it report the outer instance's number.
    private static GraphSnapshot NestedReports() => Root(Voice(OwnSound("Ping"), Inner(OwnSound("Ping"))));

    /// <summary>signal-nested-both for an engine's test: the package and the id of the outer group.</summary>
    internal static (byte[] Package, byte[] Outer) NestedReportsForEngines()
    {
        var graph = NestedReports();
        return (SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph) with { AutoDestroyWhenIdle = false }),
            graph.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup).Id.ToByteArray(bigEndian: true));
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

    // An affine Matrix (last row 0 0 0 1) with the instance's Vector4 as its first row, as "Heat" or as the value of "Sound".
    private static Part Matrix(string kind) => heat =>
    {
        var signal = kind == "OutputSignal";
        var matrix = Node("MatrixCompose");
        var rows = Enumerable.Range(1, 3).Select(row => (Node: Node("FloatX4", ("value", new[] { 0.0, 0, 0, 0 })), Pin: "row" + row)).ToArray();
        var (own, card) = Out(kind, signal ? "Sound" : "Heat", signal ? 6 : 5);
        var nodes = new List<GraphNodeSnapshot> { matrix, own, card };
        var edges = new List<GraphConnectionSnapshot> { new(heat.Id, matrix.Id, "row0"), new(matrix.Id, own.Id, "value", "value"), new(matrix.Id, card.Id, "value", "value") };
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

    private static Part Particles(double life = 0.1) => _ => ([FinishFixtures.Cpu(life, 200)], []);

    // An effect file: one instance from its start, with the live value of the Input Property "Power".
    private static EffectNodeAssets.LoadedEffect Child(string folder, string name, params Part[] parts) => ChildOf(folder, name, graph => graph, parts);

    private static EffectNodeAssets.LoadedEffect ChildOf(string folder, string name, Func<GraphSnapshot, GraphSnapshot> more, params Part[] parts)
    {
        var (group, heat, _) = Build(Voice(parts) with { Live = true });
        var (start, power) = (Node("OnStart"), Card("InputProperty", "Power", 0));
        var path = Path.Combine(folder, name + ".lfxproj");
        var graph = new GraphSnapshot([start, power, group], [new(start.Id, group.Id, "spawn", "then"), new(power.Id, group.Id, heat, "value")]) { AutoDestroyWhenIdle = false }; // it waits for the game
        GlobalGameIoTests.WriteProject(path, more(graph));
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
        return From(effect, pin, Card("OutputSignal", name, 1));
    }

    private static (GraphNodeSnapshot, GraphConnectionSnapshot[])[] From(GraphNodeSnapshot effect, string pin, GraphNodeSnapshot card)
    {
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
