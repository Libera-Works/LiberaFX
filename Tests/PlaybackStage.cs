using System.Runtime.InteropServices;

namespace LiberaFx.Tests;

// #574: the least that an engine needs around liberafx/Player.h, playing Tests/playback-table.txt: two components, a frame, and the
// events of the frame. It decides nothing about a play by itself.
internal sealed partial class PlaybackStage : IDisposable
{
    private const string Library = "liberafx_native";
    private const int Ok = 0, InvalidArgument = 1, InvalidBinary = 2;
    private static readonly string[] States = ["idle", "loading", "playing", "ending", "finished", "failed"];
    private static readonly string[] Reasons = ["ended", "stopped", "failed"], Gone = ["", "ended", "stopped", "owner", "failed"];

    private sealed class Component
    {
        public string Prefix = "", Package = "";
        public ulong Player;
        public double Speed = 1;
        public bool Deleted;
    }

    private readonly PlaybackTableTests.Case _case;
    private readonly ulong _world, _signals, _stage;
    private readonly Component[] _components;
    private readonly Dictionary<ulong, Component> _effects = []; // of an object that is gone the event has only the ID
    private readonly List<string> _events = [];
    private int _frame;
    private bool _handled;

    private PlaybackStage(PlaybackTableTests.Case item)
    {
        _case = item;
        Check(libera_effect_world_create(16, 0, out _world));
        Check(libera_state_signals_create(out _signals));
        Check(libera_state_signals_set_heard(_signals, 1));
        Check(libera_stage_create(new StageOptions { Size = 24, Signals = _signals }, out _stage));
        _components = [new() { Package = item.Package }, new() { Prefix = "b.", Package = item.Package }];
        for (var index = 0; index < 2; ++index)
        {
            Check(libera_player_create(_stage, (ulong)index + 1, out _components[index].Player));
            Check(libera_player_set_heard(_components[index].Player, ~0u));
        }
    }

    public void Dispose()
    {
        foreach (var component in _components)
            if (component.Player != 0) Check(libera_player_release(component.Player));
        Check(libera_stage_release(_stage));
        Check(libera_effect_world_release(_world));
        Check(libera_state_signals_release(_signals));
    }

    internal static void Play(PlaybackTableTests.Case item, List<string> wrong)
    {
        using var stage = new PlaybackStage(item);
        for (var index = 0; index < item.Steps.Count; ++index)
        {
            var step = item.Steps[index];
            stage._events.Clear();
            var refused = !stage.Call(step.Call);
            var a = stage._components[0];
            var state = a.Deleted ? default : stage.State(a);
            var name = stage.Name(a);
            Compare("state", step.State + (step.Paused ? "+paused" : ""), name);
            if (step.Time >= 0) Compare("time", step.Time.ToString(), Math.Round(state.EffectTime / PlaybackTableTests.Frame).ToString());
            if (step.Cpu >= 0) Compare("cpu", step.Cpu.ToString(), Particles(state).ToString());
            Compare("call", step.Refused ? "refused" : "ok", refused ? "refused" : "ok");
            Compare("events", step.Events, string.Join(' ', stage._events));

            void Compare(string field, string wanted, string found)
            {
                if (item.Differs.TryGetValue(("core", index + 1, field), out var today)) wanted = today;
                if (wanted != found) wrong.Add($"playback-table.txt({step.Line}) {item.Name}, {step.Call}: {field} is '{found}', not '{wanted}'");
            }
        }
    }

    private bool Call(string text)
    {
        if (text.StartsWith("late:")) return Frame(text[5..]);
        var component = _components[text.StartsWith("b.") ? 1 : 0];
        var parts = (text.StartsWith("b.") ? text[2..] : text).Split(':');
        var player = component.Player;
        switch (parts[0])
        {
            case "start": return Start(component);
            case "restart": return libera_player_stop(player, null) == Ok && Start(component);
            case "stop": return libera_player_stop(player, parts.Length > 1 ? parts[1] : null) == Ok;
            case "finish": return libera_player_finish(player, -1) == Ok;
            case "pause": return libera_player_set_paused(player, 1) == Ok;
            case "resume": return libera_player_set_paused(player, 0) == Ok;
            case "signal":
                var state = State(component);
                return States[state.State] is "playing" or "ending" && libera_spawnable_host_fire_game_signal(state.Host, "Go") == Ok;
            case "prewarm": return true;
            case "assign": component.Package = parts[1]; return true;
            case "break": component.Speed = -1; return true;
            case "delete": // in the engines the object is there until the frame is over
                component.Deleted = true;
                return libera_player_drop_events(player) == Ok;
            case "frame":
                for (var count = int.Parse(parts[1]); count > 0; --count) Frame();
                return true;
            default: throw new InvalidDataException($"Core has no call '{text}'.");
        }
    }

    private bool Start(Component component)
    {
        Check(libera_player_play(component.Player, out var needsHost));
        if (needsHost == 0) return true;
        if (component.Package == "none")
        {
            if (libera_player_fail(component.Player, InvalidBinary, "nothing to play") != InvalidBinary) throw new InvalidOperationException("fail returns why");
            return false;
        }
        var bytes = PlaybackTableTests.Package(component.Package);
        Check(libera_spawnable_host_create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var result = libera_player_begin(component.Player, host);
        _effects[State(component).Effect] = component;
        return result == Ok;
    }

    // late: a call of the game after the effects have asked for the frame. Returns whether it was taken.
    private unsafe bool Frame(string? late = null)
    {
        ++_frame;
        foreach (var component in _components)
        {
            if (component.Player == 0) continue;
            var before = State(component); // what does not advance now, or fails, is told by the events
            _ = libera_stage_add(_stage, _world, new StageAdd { Player = component.Player, Delta = PlaybackTableTests.Frame, Speed = component.Speed });
            if (States[before.State] is "playing" or "ending" && before.Paused == 0) component.Speed = 1;
        }
        var taken = late == null || Call(late);
        Check(libera_stage_begin_frame(_stage, _world, PlaybackTableTests.Frame, out var items, out var count));
        Check(libera_stage_advance(_stage));
        for (var index = 0u; index < count; ++index) Check(items[index].Result);
        // Here an engine sets up what it draws.
        while (true)
        {
            var item = new PlayerEvent { Size = 568 };
            Check(libera_stage_next_event(_stage, ref item, out var has));
            if (has == 0) break;
            Tell(item);
        }
        Check(libera_stage_end_frame(_stage));
        foreach (var component in _components)
            if (component is { Deleted: true, Player: not 0 })
            {
                Check(libera_player_release(component.Player));
                component.Player = 0;
            }
        return taken;
    }

    private void Tell(in PlayerEvent item)
    {
        var component = item.User != 0 ? _components[item.User - 1] : _effects[item.Effect];
        var name = item.Kind switch
        {
            0 => item.State switch { 0 => "gone:" + Gone[item.Reason], 1 => "hidden", 2 => "shown", 3 => "paused", _ => "resumed" },
            2 => "signal:" + SignalName(component, item),
            5 => "error",
            6 => "finished:" + Reasons[item.Reason],
            _ => throw new InvalidOperationException($"an event of kind {item.Kind}")
        };
        _events.Add($"{component.Prefix}{name}#{item.Play}@{_frame}({Name(component)})");
        var words = _case.Handler.Split(' ');
        if (_handled || words.Length != 3 || words[1] != component.Prefix + name.Split(':')[0]) return;
        _handled = true;
        _events.Add(Call(words[2]) ? "call:ok" : "call:refused");
    }

    private string SignalName(Component component, in PlayerEvent item)
    {
        var name = new byte[64];
        Check(libera_spawnable_host_copy_game_io_port_name(item.Host, item.Port, name, (ulong)name.Length, out var length));
        return System.Text.Encoding.UTF8.GetString(name, 0, (int)length);
    }

    private string Name(Component component)
    {
        if (component.Deleted) return "deleted";
        var state = State(component);
        return States[state.State] + (state.Paused != 0 ? "+paused" : "");
    }

    private PlayerState State(Component component)
    {
        var state = new PlayerState { Size = 64 };
        if (component.Player != 0) Check(libera_player_state(component.Player, ref state));
        return state;
    }

    private static ulong Particles(in PlayerState state)
    {
        if (state.Host == 0) return 0;
        var buffer = new byte[320]; // LiberaEffectStatistics
        BitConverter.TryWriteBytes(buffer, (uint)buffer.Length);
        Check(libera_spawnable_host_statistics(state.Host, buffer));
        return BitConverter.ToUInt64(buffer, 16);
    }

    private static void Check(int result, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(result))] string? call = null)
    {
        if (result != Ok) throw new InvalidOperationException($"{call} returned {result}");
    }

    [StructLayout(LayoutKind.Sequential)] private struct StageOptions { public uint Size, WithoutScopes; public ulong Signals, Globals; }
    [StructLayout(LayoutKind.Sequential)] private struct StageAdd { public ulong Player; public double Delta, Speed; public ulong Scene; public uint Flags, Reserved; }
    [StructLayout(LayoutKind.Sequential)] private struct StageItem { public ulong Player, User, Host; public double Time, Delta; public int Result; public uint Play; }
    [StructLayout(LayoutKind.Sequential)]
    private struct PlayerState
    {
        public uint Size, State, Paused, Play;
        public ulong Effect, Host;
        public double EffectTime, RealTime;
        public int LastResult;
        public uint Reserved;
        public ulong Reserved2;
    }
    [StructLayout(LayoutKind.Explicit, Size = 568)]
    private struct PlayerEvent
    {
        [FieldOffset(0)] public uint Size;
        [FieldOffset(4)] public uint Kind;
        [FieldOffset(8)] public ulong Player;
        [FieldOffset(16)] public ulong User;
        [FieldOffset(24)] public ulong Effect;
        [FieldOffset(40)] public uint Play;
        [FieldOffset(44)] public uint State;
        [FieldOffset(48)] public uint Reason;
        [FieldOffset(52)] public uint PlaysAgain;
        [FieldOffset(56)] public int Result;
        [FieldOffset(64)] public ulong Host;
        [FieldOffset(72 + 24)] public uint Port; // LiberaGameIoEvent.portIndex
    }

    [DllImport(Library)] private static extern int libera_effect_world_create(uint maximumEffects, ulong workerThreads, out ulong world);
    [DllImport(Library)] private static extern int libera_effect_world_release(ulong world);
    [DllImport(Library)] private static extern int libera_state_signals_create(out ulong signals);
    [DllImport(Library)] private static extern int libera_state_signals_set_heard(ulong signals, uint heard);
    [DllImport(Library)] private static extern int libera_state_signals_release(ulong signals);
    [DllImport(Library)] private static extern int libera_stage_create(in StageOptions options, out ulong stage);
    [DllImport(Library)] private static extern int libera_stage_release(ulong stage);
    [DllImport(Library)] private static extern int libera_player_create(ulong stage, ulong user, out ulong player);
    [DllImport(Library)] private static extern int libera_player_release(ulong player);
    [DllImport(Library)] private static extern int libera_player_set_heard(ulong player, uint kinds);
    [DllImport(Library)] private static extern int libera_player_play(ulong player, out uint needsHost);
    [DllImport(Library)] private static extern int libera_player_begin(ulong player, ulong host);
    [DllImport(Library)] private static extern int libera_player_fail(ulong player, int why, [MarshalAs(UnmanagedType.LPUTF8Str)] string? message);
    [DllImport(Library)] private static extern int libera_player_stop(ulong player, [MarshalAs(UnmanagedType.LPUTF8Str)] string? signalName);
    [DllImport(Library)] private static extern int libera_player_finish(ulong player, double seconds);
    [DllImport(Library)] private static extern int libera_player_set_paused(ulong player, uint paused);
    [DllImport(Library)] private static extern int libera_player_drop_events(ulong player);
    [DllImport(Library)] private static extern int libera_player_state(ulong player, ref PlayerState state);
    [DllImport(Library)] private static extern int libera_stage_add(ulong stage, ulong world, in StageAdd add);
    [DllImport(Library)] private static extern unsafe int libera_stage_begin_frame(ulong stage, ulong world, double worldDelta, out StageItem* items, out uint count);
    [DllImport(Library)] private static extern int libera_stage_advance(ulong stage);
    [DllImport(Library)] private static extern int libera_stage_next_event(ulong stage, ref PlayerEvent item, out uint hasEvent);
    [DllImport(Library)] private static extern int libera_stage_end_frame(ulong stage);
    [DllImport(Library)] private static extern int libera_spawnable_host_create(byte[] bytes, ulong byteCount, uint maximumActive, ulong budget, uint events, uint instructions, out ulong host);
    [DllImport(Library)] private static extern int libera_spawnable_host_copy_game_io_port_name(ulong host, uint port, [Out] byte[]? text, ulong capacity, out ulong length);
    [DllImport(Library)] private static extern int libera_spawnable_host_fire_game_signal(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name);
    [DllImport(Library)] private static extern int libera_spawnable_host_statistics(ulong host, [In, Out] byte[] statistics);
}
