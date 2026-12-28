using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// What the table cannot say of liberafx/Player.h: Output Properties, who owns a host, global Signals, and calls that are wrong. The
// rest is in Core's StageTests.cpp.
internal sealed partial class PlaybackStage
{
    private const int Busy = 5, NotReady = 7, NodeNotFound = 8, InvalidHandle = 13;

    internal static void Interface()
    {
        PropertiesOfAnEvent();
        PropertiesWithAFullQueue();
        OnHold();
        Ownership();
        HostOfAnEvent();
        ForcedInTheOldPlay();
        GlobalSignals();
        GlobalsOnHold();
        LastSignals();
        LastSignalsOfTwo();
        WrongCalls();
        Console.WriteLine("PASS The C interface of a play: properties, ownership, global Signals and wrong calls");
    }

    // A stage with one world and one player that hears everything.
    private sealed class Game : IDisposable
    {
        public readonly ulong World, Signals, Stage, Player;
        public Game(ulong globals = 0)
        {
            Check(libera_effect_world_create(16, 0, out World));
            Check(libera_state_signals_create(out Signals));
            Check(libera_state_signals_set_heard(Signals, 1));
            if (globals != 0) Check(libera_effect_world_set_global_io(World, globals));
            Check(libera_stage_create(new StageOptions { Size = 24, Signals = Signals }, out Stage));
            if (globals != 0) Check(libera_stage_set_globals(Stage, globals)); // the same as in the options
            Check(libera_player_create(Stage, 77, out Player));
            Check(libera_player_set_heard(Player, ~0u));
        }
        public void Dispose()
        {
            _ = libera_player_release(Player);
            _ = libera_stage_release(Stage);
            _ = libera_effect_world_release(World);
            Check(libera_state_signals_release(Signals));
        }

        public ulong Start(byte[] package, uint events = 4096) => Start(Player, package, events);
        public static ulong Start(ulong player, byte[] package, uint events = 4096)
        {
            Check(libera_player_play(player, out var needsHost));
            Require(needsHost == 1, "a new play needs a host");
            Check(libera_spawnable_host_create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, events, 10000, out var host));
            Check(libera_player_begin(player, host));
            return host;
        }
        public unsafe void Advance(double delta = PlaybackTableTests.Frame)
        {
            _ = libera_stage_add(Stage, World, new StageAdd { Player = Player, Delta = delta, Speed = 1 });
            Check(libera_stage_begin_frame(Stage, World, delta, out _, out _));
            Check(libera_stage_advance(Stage));
        }
        public PlayerEvent? Next()
        {
            var item = new PlayerEvent { Size = 568 };
            Check(libera_stage_next_event(Stage, ref item, out var has));
            if (has == 0) return null;
            if (item.Kind is 2 or 3) Check(libera_spawnable_host_copy_game_io_port_name(item.Host, item.Port, null, 0, out _));
            else Require(item.Host == 0, "only an event of a port names its host");
            return item;
        }
        public PlayerEvent Signal()
        {
            while (Next() is { } item)
                if (item.Kind == 2) return item;
            throw new InvalidOperationException("No Signal came.");
        }
        public List<uint> Rest()
        {
            var kinds = new List<uint>();
            while (Next() is { } item) kinds.Add(item.Kind);
            Check(libera_stage_end_frame(Stage));
            return kinds;
        }
        public double Property(string name)
        {
            var (first, second) = (new double[16], new double[16]);
            Check(libera_stage_event_property(Stage, name, first, out var width));
            var bytes = Encoding.UTF8.GetBytes(name);
            Check(libera_stage_event_property_by_id(Stage, libera_name_id(bytes, (ulong)bytes.Length), second, out _));
            Require(width == 1 && first[0] == second[0], "a property by its name and by its number");
            return first[0];
        }
    }

    private static byte[] Compile(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
    private static GraphNodeSnapshot Node(string kind, params (string, object)[] values) => InnerGameIoTests.Node(kind, values);
    private static GraphConnectionSnapshot Then(GraphNodeSnapshot from, GraphNodeSnapshot to) => new(from.Id, to.Id, "signal", "then");

    // "Go" -> Signals "One" and "Two"; the Output Property "Shown" is the Input Property "Level".
    private static byte[] Pair()
    {
        var (level, shown) = (Node("InputProperty", ("name", "Level"), ("valueType", 0)), Node("OutputProperty", ("name", "Shown"), ("valueType", 0)));
        var (go, both) = (Node("InputSignal", ("name", "Go")), Node("Sequence", ("outputs", 2)));
        var (one, two) = (Node("OutputSignal", ("name", "One")), Node("OutputSignal", ("name", "Two")));
        return Compile(new([level, shown, go, both, one, two], [new(level.Id, shown.Id, "value", "value"), Then(go, both),
            new(both.Id, one.Id, "signal", "then_0"), new(both.Id, two.Id, "signal", "then_1")]) { AutoDestroyWhenIdle = false });
    }

    private static unsafe void PropertiesOfAnEvent()
    {
        using var game = new Game();
        var host = game.Start(Pair());
        void Level(double value) => Check(libera_spawnable_host_set_game_property(host, "Level", [value], 1));
        Level(3);
        game.Advance();
        game.Rest(); // a Signal has the values of the last step
        Check(libera_spawnable_host_fire_game_signal(host, "Go"));
        game.Advance();
        Require(game.Signal() is { User: 77, Play: 1 } && game.Property("Shown") == 3, "the value of the first Signal");
        Require(libera_stage_event_property(game.Stage, "Other", new double[16], out _) == NodeNotFound, "a name that is not there");
        // A handler lets the effect go on by hand: this Signal and the next one still have the values of their moment.
        Level(4);
        ReadOnlySpan<ulong> players = [game.Player];
        fixed (ulong* first = players)
            Check(libera_stage_begin_step(game.Stage, game.World, first, 1, PlaybackTableTests.Frame, 0, out _, out var count));
        Check(libera_stage_advance(game.Stage));
        Check(libera_stage_end_frame(game.Stage));
        Require(game.Property("Shown") == 3, "the Signal that the handler has keeps its value over a step by hand");
        // The handler breaks the frame; the second Signal comes with the next one.
        Level(5);
        game.Advance();
        game.Signal();
        Require(game.Property("Shown") == 3, "the Signal that waited over a frame");
        Require(game.Rest() is [3, 3], "only the Output Property, which changed twice");
        Check(libera_spawnable_host_fire_game_signal(host, "Go"));
        game.Advance();
        game.Signal();
        Require(game.Property("Shown") == 5, "the next Signal has the new value");
        game.Rest();
    }

    // Three Signals in three steps of one frame, with room for one: the host stops in between, and each has the Age of its step.
    private static void PropertiesWithAFullQueue()
    {
        var (start, all, age, shown) = (Node("OnStart"), Node("Sequence", ("outputs", 3)), Node("EffectAge"), Node("OutputProperty", ("name", "Age"), ("valueType", 0)));
        var cards = new[] { "One", "Two", "Three" }.Select(name => Node("OutputSignal", ("name", name))).ToArray();
        var waits = new[] { 1, 2, 3 }.Select(steps => Node("Delay", ("seconds", steps / 120.0))).ToArray();
        var package = Compile(new GraphSnapshot([start, all, age, shown, .. cards, .. waits],
        [
            Then(start, all), new(age.Id, shown.Id, "value", "value"),
            .. waits.Select((wait, index) => new GraphConnectionSnapshot(all.Id, wait.Id, "signal", SequenceSchema.OutputId(index))),
            .. waits.Select((wait, index) => Then(wait, cards[index]))
        ]) { FixedStepRate = 120, AutoDestroyWhenIdle = false });
        foreach (var room in new uint[] { 1, 4096 })
        {
            using var game = new Game();
            game.Start(package, room);
            game.Advance(3 / 120.0);
            for (var step = 1; step <= 3; ++step)
            {
                game.Signal();
                Require(Math.Abs(game.Property("Age") - step / 120.0) < 1e-9, $"the Age of step {step} with room for {room}: {game.Property("Age")}");
            }
            game.Rest();
        }
    }

    // A debugger steps the host by itself: each Signal has the Output Property of its step, also after the next one.
    private static void OnHold()
    {
        using var game = new Game();
        var host = game.Start(Pair());
        game.Advance();
        game.Rest();
        Check(libera_player_hold(game.Player, 1));
        for (var step = 1; step <= 3; ++step)
        {
            Check(libera_spawnable_host_set_game_property(host, "Level", [step], 1));
            Check(libera_spawnable_host_advance(host, (2 * step) * PlaybackTableTests.Frame, PlaybackTableTests.Frame));
            Check(libera_spawnable_host_fire_game_signal(host, "Go"));
            Check(libera_spawnable_host_advance(host, (2 * step + 1) * PlaybackTableTests.Frame, PlaybackTableTests.Frame));
            Check(libera_stage_gather(game.Stage, game.Player));
        }
        game.Advance();
        for (var step = 1; step <= 3; ++step)
            for (var card = 0; card < 2; ++card)
            {
                game.Signal();
                Require(game.Property("Shown") == step, $"the value of step {step} on hold: {game.Property("Shown")}");
            }
        game.Rest();
        var steps = 7;
        if (OperatingSystem.IsWindows()) // a job of the debugger is over when it is polled; it needs no server
        {
            Check(libera_spawnable_debug_generation(host, out var generation));
            Check(libera_spawnable_debug_attach(host, generation, null, 0, "f93a36aa89c24cfab43ade125cbfd2e8"));
            Check(libera_spawnable_debug_submit(host, 0, ++steps * PlaybackTableTests.Frame, PlaybackTableTests.Frame, null, 0, null, null));
            Require(libera_stage_gather(game.Stage, game.Player) == Busy && libera_player_hold(game.Player, 0) == Busy, "the job still has the host");
            var result = NotReady;
            Require(SpinWait.SpinUntil(() => libera_spawnable_debug_poll(host, out result) == Ok, 4000) && result == Ok, "the job ends");
            Check(libera_stage_gather(game.Stage, game.Player));
            Check(libera_spawnable_debug_detach(host));
        }
        Check(libera_player_hold(game.Player, 0));
        Require(libera_stage_gather(game.Stage, game.Player) == NotReady, "nothing holds it any more");
        game.Advance();
        game.Rest();
        Check(libera_player_state(game.Player, ref _state));
        Require(_state is { State: 2, Host: not 0 } && Math.Abs(_state.RealTime - (steps + 1) * PlaybackTableTests.Frame) < 1e-9, $"it goes on from the time of its host: {_state.RealTime}");
    }

    private static void Ownership()
    {
        var package = Pair();
        using var game = new Game();
        var host = game.Start(package);
        Require(libera_spawnable_host_release(host) == Busy, "the player has the host");
        Require(libera_player_begin(game.Player, host) == InvalidHandle, "a host is given once");
        game.Advance();
        game.Rest();
        Check(libera_player_stop(game.Player, null));
        Require(libera_spawnable_host_release(host) == Busy, "what the last frame draws may still ask the host");
        game.Advance();
        game.Rest();
        Require(libera_spawnable_host_release(host) == InvalidHandle, "the next frame of its world has freed it");

        // A host of a pool goes back to it.
        Check(libera_spawnable_host_pool_create(package, (ulong)package.Length, new PoolOptions { Capacity = 1, Workers = 1, Events = 128, Budget = 10000, Maximum = 1 }, out var pool));
        for (var play = 0; play < 3; ++play)
        {
            Check(libera_player_play(game.Player, out _));
            Check(libera_spawnable_host_pool_acquire(pool, out host));
            Check(libera_player_begin(game.Player, host));
            game.Advance();
            game.Rest();
            Check(libera_player_stop(game.Player, null));
            game.Advance();
            game.Rest();
        }
        Check(libera_spawnable_host_pool_release(pool));
    }

    // The sender of a Signal can be asked for its port names until the next frame begins, whatever has happened to its play since.
    private static void HostOfAnEvent()
    {
        static bool Named(PlayerEvent item)
        {
            var name = new byte[8];
            return libera_spawnable_host_copy_game_io_port_name(item.Host, item.Port, name, 8, out _) == Ok && Encoding.UTF8.GetString(name).StartsWith("One\0");
        }
        foreach (var how in new[] { "stop", "release", "restart", "fail" })
        {
            using var game = new Game();
            Check(libera_spawnable_host_fire_game_signal(game.Start(Pair()), "Go"));
            game.Advance();
            var item = game.Signal();
            Require(Named(item), "the name in the handler");
            if (how == "stop") Check(libera_player_stop(game.Player, null));
            else if (how == "release") Check(libera_player_release(game.Player));
            else if (how == "restart")
            {
                Check(libera_player_stop(game.Player, null));
                game.Start(Pair());
            }
            else Require(libera_player_fail(game.Player, InvalidBinary, "broken") == InvalidBinary, "fail returns why");
            Require(Named(item), $"the name after a {how} in the handler");
            if (how == "fail")
            {
                Require(game.Next() is { Kind: 2, Host: not 0 } second && second.Host == item.Host, "a Signal from before the error has its sender");
                Require(game.Next() is { Kind: 5, Host: 0, Result: InvalidBinary }, "an error has none: ask the event for its text");
            }
            game.Rest();
            Require(Named(item), $"the name after the frame of a {how}");
            game.Advance();
            Require(!Named(item), $"a {how}: the next frame has freed the sender");
            game.Rest();
        }
    }

    // Instance numbers start again with a new play: that a handler has forced number 1 of the old one takes no Signal from the new one.
    private static unsafe void ForcedInTheOldPlay()
    {
        var (package, outer) = InnerGameIoFixtures.NestedReportsForEngines();
        using var game = new Game();
        // An outer instance with one inside it; both answer the Ping of the last step.
        void Play(Action step)
        {
            var host = game.Start(package);
            Check(libera_spawnable_host_set_game_property(host, "Life", [10], 1));
            step();
            Check(libera_spawnable_host_fire_game_signal_value(host, "Go", uint.MaxValue, [1], 1));
            step();
            step();
            Check(libera_spawnable_host_fire_game_signal(host, "Ping"));
            step();
        }
        var frames = 0;
        Play(() =>
        {
            game.Advance();
            if (++frames < 4) game.Rest();
        });
        game.Signal();
        Check(libera_player_state(game.Player, ref _state));
        Check(libera_spawnable_host_force_terminate(_state.Host, 1, outer, 1));
        Check(libera_stage_scopes(game.Stage, game.Player, out _, out _)); // what is drawn of it goes at once
        Check(libera_player_stop(game.Player, null));
        Play(() => // by hand, inside the handler: all of this is one frame
        {
            var player = game.Player;
            Check(libera_stage_begin_step(game.Stage, game.World, &player, 1, PlaybackTableTests.Frame, 0, out _, out _));
            Check(libera_stage_advance(game.Stage));
            Check(libera_stage_end_frame(game.Stage));
        });
        Require(game.Rest().Count(kind => kind == 2) == 2, "both instances of the new play report");
    }

    // Two Signals of the project: "Boom" on "Go".
    private static void GlobalSignals()
    {
        var before = GlobalGameIo.Current;
        try
        {
            var boom = new GlobalGameIoEntry(Guid.Parse("31b2c3d4-e5f6-4789-8abc-def012345678"), "Boom", GlobalGameIo.OutputSignal);
            GlobalGameIo.Current = [boom];
            var (go, both) = (Node("InputSignal", ("name", "Go")), Node("Sequence", ("outputs", 2)));
            var (own, all) = (Node("OutputSignal", ("name", "Own")), GlobalGameIoTests.Global("OutputSignal", boom));
            var package = Compile(new([go, both, own, all], [Then(go, both), new(both.Id, all.Id, "signal", "then_0"), new(both.Id, own.Id, "signal", "then_1")]) { AutoDestroyWhenIdle = false });
            Check(libera_global_io_create(out var globals));
            using (var game = new Game(globals))
            {
                Check(libera_spawnable_host_fire_game_signal(game.Start(package), "Go"));
                game.Advance();
                Require(game.Next() is { Kind: 2 }, "the effect's own Signal first");
                var item = game.Next() ?? throw new InvalidOperationException("No Signal of the project came.");
                Require(item is { Kind: 4, User: 77, Play: 1 } && item.Player == game.Player, "then the project's, with the player that sent it");
                Check(libera_stage_find_player(game.Stage, item.Effect, out var found));
                Check(libera_stage_find_player(game.Stage, item.Effect + 1000, out var nobody));
                Require(found == game.Player && nobody == 0, "the player of a play");
                Require(game.Rest().Count == 0, "no other event");
                Check(libera_player_state(game.Player, ref _state));
                Check(libera_spawnable_host_fire_game_signal(_state.Host, "Go"));
                game.Advance();
                Require(game.Next() is { Kind: 2 }, "the effect's own Signal again");
                Check(libera_player_stop(game.Player, null));
                Require(game.Rest().SequenceEqual([0u, 6u]), "a stop in a handler drops its Signal of the project too");
            }
            // What a handler makes it send before it ends the effect: the effect's own Signal, then the project's, then the end.
            using (var game = new Game(globals))
            {
                var host = game.Start(package);
                Check(libera_spawnable_host_fire_game_signal(host, "Go"));
                game.Advance();
                Require(game.Next() is { Kind: 2 }, "the effect's own Signal before the last one");
                Check(libera_spawnable_host_fire_game_signal(host, "Go"));
                Check(libera_player_finish(game.Player, 0));
                Told(game, "the last Signals of an effect and of the project", 4, 2, 4, 0, 6);
            }
            // Between two frames: the loop of the last one broke before the Signal of the project.
            foreach (var release in new[] { false, true })
                using (var game = new Game(globals))
                {
                    Check(libera_spawnable_host_fire_game_signal(game.Start(package), "Go"));
                    game.Advance();
                    Require(game.Next() is { Kind: 2 }, "the effect's own Signal");
                    Check(libera_stage_end_frame(game.Stage));
                    Check(release ? libera_player_release(game.Player) : libera_player_stop(game.Player, null));
                    game.Advance();
                    Require(game.Rest().SequenceEqual(release ? [0u] : [0u, 6u]), "a Signal of the project that waited is dropped");
                }
            Check(libera_global_io_release(globals));
        }
        finally { GlobalGameIo.Current = before; }
    }
    private const uint Plain = ~0u; // LIBERA_SIGNAL_VALUE_NUMERIC
    // The debugger of the tool steps an effect that has played with the game: it hears the project with its own steps.
    private static void GlobalsOnHold()
    {
        var before = GlobalGameIo.Current;
        try
        {
            var strike = new GlobalGameIoEntry(Guid.Parse("41b2c3d4-e5f6-4789-8abc-def012345678"), "Strike", GlobalGameIo.InputSignal);
            var wind = new GlobalGameIoEntry(Guid.Parse("51b2c3d4-e5f6-4789-8abc-def012345678"), "Wind", GlobalGameIo.InputProperty, "Float", GlobalGameIo.Value(0, [1]));
            GlobalGameIo.Current = [strike, wind];
            var (hit, own) = (GlobalGameIoTests.Global("InputSignal", strike), Node("OutputSignal", ("name", "Own")));
            var (level, shown) = (GlobalGameIoTests.Global("InputProperty", wind), Node("OutputProperty", ("name", "Shown"), ("valueType", 0)));
            var package = Compile(new([hit, own, level, shown], [Then(hit, own), new(level.Id, shown.Id, "value", "value")]) { AutoDestroyWhenIdle = false });
            Check(libera_global_io_create(out var globals));
            void Strike(int times = 1) { while (times-- > 0) Check(libera_global_io_fire_signal(globals, strike.Id.ToByteArray(true), Plain, null, 0)); }
            void Blow(double value) => Check(libera_global_io_set_property(globals, wind.Id.ToByteArray(true), Plain, [value], 1));
            // The Signals that the game is told, by the value of Wind that each shows.
            static string Heard(Game game)
            {
                var values = new List<string>();
                while (game.Next() is { } item)
                    if (item.Kind == 2) values.Add($"{game.Property("Shown")}");
                Check(libera_stage_end_frame(game.Stage));
                return string.Join(" ", values);
            }
            static string Frame(Game game) { game.Advance(); return Heard(game); }
            foreach (var played in new[] { true, false }) // a frame before the debugger comes, or none
                using (var game = new Game(globals))
                {
                    var host = game.Start(package);
                    Blow(1); // the store knows it from its first effect
                    var time = 0.0;
                    if (played)
                    {
                        Strike();
                        Require(Frame(game) == "1", "with the game");
                        time = PlaybackTableTests.Frame;
                        Strike();
                    }
                    void Step()
                    {
                        time += PlaybackTableTests.Frame;
                        Check(libera_spawnable_host_advance(host, time, PlaybackTableTests.Frame));
                        Check(libera_stage_gather(game.Stage, game.Player));
                    }
                    void Is(string expected, string what)
                    {
                        var heard = Frame(game);
                        Require(heard == expected, $"{what}, {(played ? "after a frame" : "before the first frame")}: '{heard}'");
                    }
                    Check(libera_player_hold(game.Player, 1));
                    Check(libera_player_hold(game.Player, 1)); // twice is once
                    Step();
                    Is(played ? "1" : "", "what it had not heard yet comes with the first step");
                    Blow(2);
                    Strike(2);
                    Step();
                    Strike();
                    Step();
                    Is("2 2 2", "the project with its own steps");
                    Step();
                    Is("", "each Signal once");
                    // Heard by a step, and the world has it still: not again. After the last step: with the world.
                    Blow(3);
                    Strike();
                    Step();
                    Strike();
                    Check(libera_player_hold(game.Player, 0));
                    Blow(4);
                    Strike();
                    Is("3 4 4", "with the game again");
                    Strike();
                    Is("4", "a frame later");
                    // Held and never stepped: nothing is lost, and a value that is taken back is the project's.
                    Strike();
                    Check(libera_player_hold(game.Player, 1));
                    Strike();
                    Check(libera_player_hold(game.Player, 0));
                    Check(libera_global_io_clear_property(globals, wind.Id.ToByteArray(true)));
                    Is("1 1", "held for a moment");
                    Check(libera_player_hold(game.Player, 1)); // and it can go while it is held
                }
            Check(libera_global_io_release(globals));
        }
        finally { GlobalGameIo.Current = before; }
    }
    private static PlayerState _state = new() { Size = 64 };

    private static void Told(Game game, string what, params uint[] wanted)
    {
        var kinds = game.Rest();
        Require(kinds.SequenceEqual(wanted), $"{what}: [{string.Join(' ', kinds)}], not [{string.Join(' ', wanted)}]");
    }

    // A handler sends "Go" and ends the effect in the same call: what the effect answers comes in this frame, before its end.
    private static void LastSignals()
    {
        var package = Pair();
        void Case(string what, Action<Game, ulong> handler, params uint[] wanted)
        {
            using var game = new Game();
            var host = game.Start(package);
            Check(libera_spawnable_host_fire_game_signal(host, "Go"));
            game.Advance();
            game.Signal(); // "One"; "Two" waits
            handler(game, host);
            Told(game, what, wanted);
            game.Advance();
            Told(game, what + ", a frame later");
        }
        static void End(Game game) => Check(libera_player_finish(game.Player, 0));
        static void Go(ulong host) => Check(libera_spawnable_host_fire_game_signal(host, "Go"));

        Case("finish(0) without a Signal", (game, _) => End(game), 2, 0, 6);
        Case("a Signal, then finish(0)", (game, host) => { Go(host); End(game); }, 2, 2, 2, 0, 6);
        Case("a Signal that nobody hears", (game, host) => { Check(libera_player_set_heard(game.Player, ~4u)); Go(host); End(game); }, 2, 0, 6);
        Case("a stop drops the last Signals too", (game, host) => { Go(host); End(game); Check(libera_player_stop(game.Player, null)); }, 0, 6);
        Case("a deleted effect's too", (game, host) => { Go(host); End(game); Check(libera_player_drop_events(game.Player)); }, 0);
        Case("a stop in the handler of a last Signal", (game, host) =>
        {
            Go(host);
            End(game);
            Require(game.Next() is { Kind: 2 } && game.Next() is { Kind: 2 }, "\"Two\", then the first of the last Signals");
            Check(libera_player_stop(game.Player, null));
        }, 0, 6);
        Case("one round only", (game, host) =>
        {
            Go(host);
            End(game);
            Require(game.Next() is { Kind: 2 } && game.Next() is { Kind: 2 }, "\"Two\", then the first of the last Signals");
            Require(libera_spawnable_host_fire_game_signal(host, "Go") == NotReady, "an effect that is over takes no Signal");
        }, 2, 0, 6);
        Case("on hold", (game, host) =>
        {
            Check(libera_player_hold(game.Player, 1));
            Go(host);
            End(game);
            Check(libera_stage_gather(game.Stage, game.Player));
        }, 2, 2, 2, 0, 6);
    }

    // The handler of one effect ends another one: before the ends of the frame it is told in this frame, else in the next one.
    private static void LastSignalsOfTwo()
    {
        var package = Pair();
        foreach (var inTheEnd in new[] { false, true })
        {
            using var game = new Game();
            var first = game.Start(package);
            Check(libera_player_create(game.Stage, 78, out var other));
            Check(libera_player_set_heard(other, ~0u));
            var second = Game.Start(other, package);
            Check(libera_spawnable_host_fire_game_signal(first, "Go"));
            Check(libera_player_finish(game.Player, 0));
            game.Advance(); // the other one is not in this frame, as after its object was hidden
            while (game.Next() is { } item)
                if (item.Kind == (inTheEnd ? 6u : 2u)) break;
            Check(libera_spawnable_host_fire_game_signal(second, "Go"));
            Check(libera_player_finish(other, 0));
            Told(game, "the first effect", inTheEnd ? [] : [2, 0, 6]);
            _ = libera_stage_add(game.Stage, game.World, new StageAdd { Player = other, Delta = PlaybackTableTests.Frame, Speed = 1 });
            game.Advance();
            Told(game, "the second effect", 3, 2, 2, 0, 6); // 3: the first value of its Output Property
            Check(libera_player_release(other));
        }
        // In this frame too, and ended in the handler of an end.
        {
            using var game = new Game();
            var first = game.Start(package);
            Check(libera_player_create(game.Stage, 78, out var other));
            Check(libera_player_set_heard(other, ~0u));
            var second = Game.Start(other, package);
            Check(libera_player_finish(game.Player, 0));
            _ = libera_stage_add(game.Stage, game.World, new StageAdd { Player = other, Delta = PlaybackTableTests.Frame, Speed = 1 });
            game.Advance();
            while (game.Next() is { Kind: not 6 }) { }
            Check(libera_spawnable_host_fire_game_signal(second, "Go"));
            Check(libera_player_finish(other, 0));
            Told(game, "after the end of the first");
            game.Advance(); // it is not added again
            Told(game, "the end that waited for its Signals", 2, 2, 0, 6);
            Check(libera_player_release(other));
        }
    }

    private static unsafe void WrongCalls()
    {
        using var game = new Game();
        Require(libera_stage_release(game.Stage) == Busy, "a stage with players");
        Require(libera_stage_create(new StageOptions { Size = 20 }, out _) == InvalidArgument, "a struct of another size");
        Require(libera_stage_create(new StageOptions { Size = 24, Signals = 1 }, out _) == InvalidHandle, "State Signals that are not there");
        Require(libera_player_begin(game.Player, 1) == InvalidHandle, "a host that is not there");
        Require(libera_stage_advance(game.Stage) == NotReady && libera_stage_end_frame(game.Stage) == NotReady, "no frame is open");
        Require(libera_player_fail(game.Player, InvalidBinary, null) == InvalidArgument, "nothing plays");
        var item = new PlayerEvent { Size = 1 };
        Require(libera_stage_next_event(game.Stage, ref item, out _) == InvalidArgument, "an event of another size");
        var other = 0;
        var thread = new Thread(() => other = libera_player_stop(game.Player, null));
        thread.Start();
        thread.Join();
        Require(other == Busy, "a call from another thread");

        // The text of an error, whole and cut.
        Check(libera_player_play(game.Player, out _));
        Require(libera_player_fail(game.Player, InvalidBinary, "no package") == InvalidBinary, "fail returns why");
        game.Advance();
        Require(game.Next() is { Kind: 5, Result: InvalidBinary }, "the error");
        var text = new byte[4];
        Check(libera_stage_event_message(game.Stage, text, 4, out var length));
        Require(length == 10 && Encoding.UTF8.GetString(text) == "no \0", "a text that is cut");
        Check(libera_player_last_error(game.Player, text, 0, out length));
        Require(length == 10, "the length alone");

        // The world goes in a handler, and then the whole stage.
        Check(libera_effect_world_release(game.World));
        Require(game.Next() is null && libera_stage_end_frame(game.Stage) == NotReady, "without its world the frame is over");
        Require(libera_stage_begin_frame(game.Stage, game.World, 0, out _, out _) == InvalidHandle, "a world that is gone");
        Check(libera_player_release(game.Player));
        Check(libera_stage_release(game.Stage));
        Require(libera_stage_next_event(game.Stage, ref item, out _) != Ok && libera_stage_end_frame(game.Stage) == InvalidHandle, "a stage that is gone");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("The C interface of a play: " + message);
    }

    // LiberaSpawnableHostPoolOptions
    [StructLayout(LayoutKind.Sequential)]
    private struct PoolOptions
    {
        public uint Capacity, Workers, Events, Budget, Active, Reserved;
        public ulong TemplateBytes;
        public uint Maximum, Growth;
        public ulong Bytes;
    }

    [DllImport(Library)] private static extern int libera_effect_world_set_global_io(ulong world, ulong globals);
    [DllImport(Library)] private static extern int libera_global_io_create(out ulong globals);
    [DllImport(Library)] private static extern int libera_global_io_release(ulong globals);
    [DllImport(Library)] private static extern int libera_global_io_fire_signal(ulong globals, byte[] id, uint spatial, double[]? values, uint width);
    [DllImport(Library)] private static extern int libera_global_io_set_property(ulong globals, byte[] id, uint spatial, double[] values, uint width);
    [DllImport(Library)] private static extern int libera_global_io_clear_property(ulong globals, byte[] id);
    [DllImport(Library)] private static extern int libera_stage_set_globals(ulong stage, ulong globals);
    [DllImport(Library)] private static extern int libera_stage_find_player(ulong stage, ulong effect, out ulong player);
    [DllImport(Library)] private static extern int libera_player_last_error(ulong player, [Out] byte[] text, ulong capacity, out ulong length);
    [DllImport(Library)] private static extern int libera_stage_event_message(ulong stage, [Out] byte[] text, ulong capacity, out ulong length);
    [DllImport(Library)] private static extern int libera_stage_event_property(ulong stage, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [Out] double[] values, out uint width);
    [DllImport(Library)] private static extern int libera_stage_event_property_by_id(ulong stage, ulong name, [Out] double[] values, out uint width);
    [DllImport(Library)] private static extern unsafe int libera_stage_begin_step(ulong stage, ulong world, ulong* players, uint playerCount, double delta, uint flags, out StageItem* items, out uint count);
    [DllImport(Library)] private static extern int libera_spawnable_debug_generation(ulong host, out ulong generation);
    [DllImport(Library)] private static extern int libera_spawnable_debug_attach(ulong host, ulong generation, byte[]? container, ulong instance, [MarshalAs(UnmanagedType.LPUTF8Str)] string invitation);
    [DllImport(Library)] private static extern int libera_spawnable_debug_submit(ulong host, byte operation, double time, double delta, byte[]? container, ulong instance, byte[]? node, [MarshalAs(UnmanagedType.LPUTF8Str)] string? name);
    [DllImport(Library)] private static extern int libera_spawnable_debug_poll(ulong host, out int result);
    [DllImport(Library)] private static extern int libera_spawnable_debug_detach(ulong host);
    [DllImport(Library)] private static extern int libera_player_hold(ulong player, uint on);
    [DllImport(Library)] private static extern int libera_stage_gather(ulong stage, ulong player);
    [DllImport(Library)] private static extern int libera_spawnable_host_advance(ulong host, double time, double delta);
    [DllImport(Library)] private static extern int libera_stage_scopes(ulong stage, ulong player, out nint scopes, out uint count);
    [DllImport(Library)] private static extern int libera_spawnable_host_force_terminate(ulong host, uint kind, byte[] container, ulong instance);
    [DllImport(Library)] private static extern int libera_spawnable_host_fire_game_signal_value(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint kind, double[] values, uint width);
    [DllImport(Library)] private static extern ulong libera_name_id(byte[] name, ulong length);
    [DllImport(Library)] private static extern int libera_spawnable_host_release(ulong host);
    [DllImport(Library)] private static extern int libera_spawnable_host_set_game_property(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
    [DllImport(Library)] private static extern int libera_spawnable_host_pool_create(byte[] bytes, ulong byteCount, in PoolOptions options, out ulong pool);
    [DllImport(Library)] private static extern int libera_spawnable_host_pool_acquire(ulong pool, out ulong host);
    [DllImport(Library)] private static extern int libera_spawnable_host_pool_release(ulong pool);
}
