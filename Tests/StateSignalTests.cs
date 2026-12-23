using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Tests.InnerGameIoTests;

namespace LiberaFx.Tests;

// #352 (docs/design/sound.md §2), through the C interface: every Signal says which effect and which of its instances sent it, and
// the game is told when these are gone. What ends an effect, and the states: Core/tests/Host/StateSignalTests.cpp.
internal static class StateSignalTests
{
    public static void Run()
    {
        InGroups();
        OutOfAGroup();
        Ends();
        Globals();
        Calls();
        Console.WriteLine("PASS which effect and instance sent a Signal, and that they are gone");
    }

    private static void InGroups()
    {
        // The number counts over all groups, whatever the card: the effect's own, the instance's, with a value or a Matrix.
        foreach (var type in new[] { 0, 1, 4, 6 })
            foreach (var kind in new[] { "OutputSignal", "InstanceOutputSignal" })
            {
                var (start, own, all) = (Node("OnStart"), Node("OutputSignal", ("name", "Own")), Node("Sequence", ("outputs", 3)));
                var (left, right) = (Sends(kind, type), Sends(kind, type));
                using var host = Plays(new([start, all, own, left, right],
                [
                    Then(start, all), new(all.Id, left.Id, "spawn", SequenceSchema.OutputId(0)), new(all.Id, right.Id, "spawn", SequenceSchema.OutputId(1)),
                    new(all.Id, own.Id, "signal", SequenceSchema.OutputId(2))
                ]));
                var signals = Signals(host.Started);
                Require(signals.Length == 3 && signals.All(item => item.Effect == host.Effect && item.Effect != 0), $"{kind} {type}: every Signal has the effect's ID");
                Require(Text(signals) == "0,1,2", $"{kind} {type}: two instances and the effect sent, got {Text(signals)}");
                Require(signals.Single(item => item.InstanceNumber == 0).Values.Length == 0, "the effect's own Signal is the one with 0");
            }
        // A group in a group: the inner instance sent it, and the outer one its own.
        var inner = Sends("OutputSignal");
        var (begin, both, card) = (Node("OnStart"), Node("Sequence"), Node("OutputSignal", ("name", "S")));
        var outer = Group([begin, both, card, inner],
            Then(begin, both), new(both.Id, inner.Id, "spawn", SequenceSchema.OutputId(0)), new(both.Id, card.Id, "signal", SequenceSchema.OutputId(1)));
        using var nested = Plays(Started(outer));
        Require(Text(Signals(nested.Started)) == "1,2", "a group in a group: got " + Text(Signals(nested.Started)));
        // Only the inner one sends.
        using var deep = Plays(Started(Group([begin, inner], new GraphConnectionSnapshot(begin.Id, inner.Id, "spawn", "then"))));
        Require(Text(Signals(deep.Started)) == "2", "through the outer group: got " + Text(Signals(deep.Started)));
    }

    // The number stays with a Signal that leaves its group by a wire, as its position and the group's values do. What waits
    // outside is the effect's own.
    private static void OutOfAGroup()
    {
        foreach (var waits in new[] { false, true })
        {
            var (start, fires, card, delay) = (Node("OnStart"), Node("SpawnOutputSignal"), Node("OutputSignal", ("name", "S")), Node("Delay", ("seconds", 1 / 120.0)));
            var group = Group([start, fires], Then(start, fires));
            var graph = Started(group);
            var pin = SpawnableGroupSchema.OutputPortId(fires.Id);
            using var host = Plays(new([.. graph.Nodes, card, .. waits ? new[] { delay } : []],
                [.. graph.Connections, .. waits ? new[] { new GraphConnectionSnapshot(group.Id, delay.Id, "signal", pin), Then(delay, card) } : [new(group.Id, card.Id, "signal", pin)]]));
            host.Advance(1);
            var signals = Signals(host.Started.Concat(host.Events()));
            Require(Text(signals) == (waits ? "0" : "1"), $"out of a group, waits {waits}: got {Text(signals)}");
        }
    }

    private static void Ends()
    {
        var (life, start) = (Node("LifeTime"), Node("OnStart"));
        var (sends, silent, all) = (Sends("OutputSignal"), Sends("OutputSignal"), Node("Sequence"));
        GraphNodeSnapshot Short(GraphNodeSnapshot group, bool heard)
        {
            var (end, seconds) = (life with { Id = Guid.NewGuid() }, Node("Float", ("value", 0.05)));
            var nodes = heard ? group.ChildGraph!.Nodes : [.. group.ChildGraph!.Nodes.Where(node => node.Kind != GraphNodeKind.OutputSignal)];
            return group with { ChildGraph = new GraphSnapshot([.. nodes, end, seconds], [.. heard ? group.ChildGraph.Connections : [], new(seconds.Id, end.Id, GraphNodeDefinition.Find(end.Kind)!.InputPorts!.Single().Id)]) };
        }
        (sends, silent) = (Short(sends, true), Short(silent, false));
        using var host = Plays(new([start, all, sends, silent],
            [Then(start, all), new(all.Id, silent.Id, "spawn", SequenceSchema.OutputId(0)), new(all.Id, sends.Id, "spawn", SequenceSchema.OutputId(1))]));
        var number = Signals(host.Started).Single().InstanceNumber;
        var told = new List<Told>();
        for (var frame = 1; frame <= 6; frame++)
        {
            host.Advance(frame);
            told.AddRange(host.Told());
        }
        Require(told is [{ Type: 0, Reason: 1 } gone] && gone.Effect == host.Effect && gone.Instance == number, "the instance that sent is gone, once: " + string.Join(", ", told));
        host.Stop();
        Require(host.Told() is [{ Type: 0, Reason: 2, Instance: 0 }], "then the effect");
    }

    private static void Globals()
    {
        GlobalGameIo.Current = [new(Guid.NewGuid(), "PlaySound", GlobalGameIo.OutputSignal)];
        try
        {
            GraphNodeSnapshot Sender()
            {
                var (start, card) = (Node("OnStart"), GlobalGameIoTests.Global("OutputSignal", GlobalGameIo.Current[0]));
                return Group([start, card], Then(start, card));
            }
            var (begin, all, first, second) = (Node("OnStart"), Node("Sequence"), Sender(), Sender());
            using var host = Plays(new([begin, all, first, second],
                [Then(begin, all), new(all.Id, first.Id, "spawn", SequenceSchema.OutputId(0)), new(all.Id, second.Id, "spawn", SequenceSchema.OutputId(1))]));
            var heard = host.Global();
            Require(heard.Count == 2 && heard.All(item => item.Effect == host.Effect) && heard.Select(item => item.Instance).Order().SequenceEqual([1ul, 2ul]),
                "global Signals name them too: " + string.Join(", ", heard));
            host.Stop();
            Require(host.Told() is [{ Type: 0, Reason: 2, Instance: 0 }], "one Gone for the whole effect");
        }
        finally { GlobalGameIo.ResetCurrent(); }
    }

    private static void Calls()
    {
        var host = Plays(Started(Sends("OutputSignal")));
        Require(host.Find(host.Effect) == host.Handle && host.Find(host.Effect + 1000) == 0, "the effect of an ID");
        host.OwnerState(true, true);
        Require(host.Told().Select(item => item.Type).SequenceEqual([1u, 3u]), "hidden and paused");
        host.OwnerState(false, false);
        Require(host.Told().Select(item => item.Type).SequenceEqual([2u, 4u]), "shown and resumed");
        Require(host.EndPlay(5) != 0 && host.EndPlay(0) != 0, "a reason that an effect cannot have");
        host.OwnerState(true, false);
        Require(host.EndPlay(3) == 0 && host.Find(host.Effect) == 0, "the Play is over for the game at once");
        host.Release();
        Require(host.Told() is [{ Type: 0, Reason: 3, Instance: 0 }] && host.Told().Count == 0, "the Gone comes after the host is released");
        host.Dispose();
    }

    // ---- Playing ----

    internal sealed record Told(uint Type, uint Reason, ulong Effect, ulong Instance);

    private static Player Plays(GraphSnapshot graph) => new(SpawnableGroupPackage.Compile(graph));

    private sealed class Player : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        private readonly ulong _signals, _globals;
        private readonly Host _host;
        private bool _released;

        public ulong Handle => _host.Handle;
        public ulong Effect { get; }
        public IReadOnlyList<Heard> Started => _host.Started;

        public Player(SpawnableGroupPackage package)
        {
            Check(Export<Make>("libera_state_signals_create")(out _signals), "create");
            Check(Export<Flag>("libera_state_signals_set_heard")(_signals, 1), "listen");
            Check(Export<Make>("libera_global_io_create")(out _globals), "globals");
            _host = new Host(package, before: host =>
            {
                Check(Export<Pair>("libera_spawnable_host_set_state_signals")(host, _signals), "use");
                Check(Export<Pair>("libera_spawnable_host_set_global_io")(host, _globals), "use the globals");
            });
            Check(Export<Ask>("libera_spawnable_host_effect_id")(Handle, out var effect), "the ID");
            Effect = effect;
        }

        public void Advance(int frame) => _host.Advance(frame);
        public IReadOnlyList<Heard> Events() => _host.Events();
        public void Stop() => _host.Stop();
        public void OwnerState(bool hidden, bool paused) => Check(Export<Flags>("libera_spawnable_host_set_owner_state")(Handle, hidden ? 1u : 0u, paused ? 1u : 0u), "the owner's state");
        public int EndPlay(uint reason) => Export<Flag>("libera_spawnable_host_end_play")(Handle, reason);
        public ulong Find(ulong effect)
        {
            Check(Export<Search>("libera_state_signals_find")(_signals, effect, out var host), "find");
            return host;
        }

        // One frame: the states, then what is gone.
        public List<Told> Told()
        {
            Check(Export<One>("libera_state_signals_collect")(_signals), "collect");
            var told = new List<Told>();
            foreach (var step in new[] { "libera_state_signals_next_state", "libera_state_signals_next_gone" })
                while (true)
                {
                    var signal = new Signal { Size = 32 };
                    Check(Export<Next>(step)(_signals, ref signal, out var has), step);
                    if (has == 0) break;
                    Require(signal.Type == 0 == step.EndsWith("gone", StringComparison.Ordinal), "a Gone comes last");
                    told.Add(new(signal.Type, signal.Reason, signal.Effect, signal.Instance));
                }
            return told;
        }

        public unsafe List<(ulong Effect, ulong Instance)> Global()
        {
            var heard = new List<(ulong, ulong)>();
            var signal = stackalloc byte[216]; // LiberaGlobalSignal
            while (true)
            {
                *(uint*)signal = 216;
                Check(Export<NextGlobal>("libera_global_io_next_signal")(_globals, signal, out var has), "the next global Signal");
                if (has == 0) return heard;
                heard.Add((*(ulong*)(signal + 200), *(ulong*)(signal + 208)));
            }
        }

        public void Release()
        {
            if (!_released) _host.Dispose();
            _released = true;
        }

        public void Dispose()
        {
            Release();
            Check(Export<One>("libera_global_io_release")(_globals), "release the globals");
            Check(Export<One>("libera_state_signals_release")(_signals), "release");
            NativeLibrary.Free(_library);
        }

        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));
        private static void Check(int result, string what) => Require(result == 0, $"{what} failed ({result})");

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct Signal { public uint Size, Type, Reason, Reserved; public ulong Effect, Instance; }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Make(out ulong handle);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int One(ulong handle);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Pair(ulong handle, ulong other);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Ask(ulong handle, out ulong value);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Flag(ulong handle, uint value);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Flags(ulong handle, uint first, uint second);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Search(ulong handle, ulong effect, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Next(ulong handle, ref Signal signal, out uint has);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private unsafe delegate int NextGlobal(ulong handle, byte* signal, out uint has);
    }

    // ---- Graphs ----

    // On Start of an instance fires the card.
    private static GraphNodeSnapshot Sends(string kind, int type = 0)
    {
        var (start, card) = (Node("OnStart"), Node(kind, ("name", "S"), ("valueType", type)));
        return Group([start, card], Then(start, card));
    }

    private static GraphSnapshot Started(GraphNodeSnapshot group)
    {
        var start = Node("OnStart");
        return new([start, group], [new(start.Id, group.Id, "spawn", "then")]);
    }

    private static GraphConnectionSnapshot Then(GraphNodeSnapshot from, GraphNodeSnapshot to) => new(from.Id, to.Id, "signal", "then");
    private static Heard[] Signals(IEnumerable<Heard> events) => [.. events.Where(item => item.IsSignal)];
    private static string Text(IEnumerable<Heard> signals) => string.Join(",", signals.Select(item => item.InstanceNumber).Order());
}
