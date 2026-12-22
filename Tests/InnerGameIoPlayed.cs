using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #369 R4: plays InnerGameIoFixtures through the C ABI, eight copies of an effect at once in an effect world with 1, 2 and 8
// lanes. Every copy sends the same events in the same order, whatever the lanes, and they are what the script says.
//   --inner-game-io-played              every case (needs all three parts of root-as-spawnable.md §8.5)
//   --inner-game-io-played A | B | N    the cases that need only this part
//   --inner-game-io-played <case>       one case
//   --inner-game-io-played reference    the scripts of part B on a Core without it: the value routes are left out of the package,
//                                       and what the game should get is worked out from the instances' own outputs (§8.1)
internal static class InnerGameIoPlayed
{
    private const int Copies = 8;

    public static void Run(string filter)
    {
        var reference = filter == "reference";
        var cases = InnerGameIoFixtures.All().Where(item => reference ? item.Needs == "B" : filter.Length == 0 || filter == item.Needs || filter == item.Name).ToArray();
        InnerGameIoTests.Require(cases.Length > 0, $"no case '{filter}'");
        var failed = 0;
        foreach (var item in cases)
        {
            string? first = null;
            try
            {
                foreach (var lanes in new[] { 1, 2, 8 })
                {
                    using var player = new Player(item.Package, lanes, reference);
                    player.Play(item.Text);
                    first ??= player.Log;
                    InnerGameIoTests.Require(player.RanParallel == lanes > 1, $"{lanes} lanes: the effects must {(lanes > 1 ? "" : "not ")}run through the parallel-for");
                    InnerGameIoTests.Require(first == player.Log, $"{lanes} lanes send other events than one:\n{first}\nand\n{player.Log}");
                }
                Console.WriteLine($"ok    {item.Name}");
            }
            catch (InvalidOperationException ex)
            {
                failed++;
                Console.WriteLine($"FAIL  {item.Name} (needs {item.Needs}): {ex.Message}");
            }
        }
        InnerGameIoTests.Require(failed == 0, $"{failed} of {cases.Length} played cases fail");
        Console.WriteLine($"PASS {cases.Length} played cases of Game I/O inside groups{(reference ? ", worked out from the instances (no value routes in Core)" : "")}, 1, 2 and 8 lanes");
    }

    private sealed record Sent(string Name, bool Own, string Values);

    private sealed class Player : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private readonly List<ulong> _hosts = [];
        private readonly ulong _world;
        private readonly ParallelFor _parallel;
        private readonly SpawnableGroupPackage _package;
        private readonly Reference?[] _references;
        private readonly List<Sent> _unread = [];
        private readonly Dictionary<string, string> _last = new(StringComparer.Ordinal);
        private readonly Dictionary<(string Container, ulong Instance), ulong> _running = []; // and its parent instance
        private readonly StringBuilder _log = new();
        private int _frame, _calls;

        public string Log => _log.ToString();
        public bool RanParallel => _calls > 0;

        public Player(SpawnableGroupPackage package, int lanes, bool reference)
        {
            _package = package;
            _references = Enumerable.Range(0, Copies).Select(_ => reference ? new Reference(package) : null).ToArray();
            var bytes = SpawnableGroupPackageBinary.Serialize(reference ? package with { ValueRoutes = [] } : package);
            _parallel = (_, count, task, context) =>
            {
                Interlocked.Increment(ref _calls);
                System.Threading.Tasks.Parallel.For(0, (int)count, new ParallelOptions { MaxDegreeOfParallelism = lanes }, index => task(context, (uint)index));
            };
            try
            {
                var options = new WorldOptions
                {
                    Size = (uint)Marshal.SizeOf<WorldOptions>(), Lanes = (uint)lanes, WorkSet = 1,
                    Parallel = lanes == 1 ? IntPtr.Zero : Marshal.GetFunctionPointerForDelegate(_parallel)
                };
                Check(Export<CreateWorld>("libera_effect_world_create_ex")(ref options, out _world), "create the effect world");
                for (var copy = 0; copy < Copies; copy++)
                {
                    Check(Host<Create>("create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create the host");
                    _hosts.Add(host);
                }
                Advance(0);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        public void Play(string script)
        {
            foreach (var line in script.Split('\n', StringSplitOptions.RemoveEmptyEntries))
            {
                var words = line.Split(' ', 3, StringSplitOptions.RemoveEmptyEntries);
                var rest = words.Length > 2 ? words[2] : "";
                switch (words[0])
                {
                    case "needs": break;
                    case "set":
                        var values = Numbers(rest);
                        Each(host => Check(Host<SetProperty>("set_game_property")(host, words[1], values, (uint)values.Length), line));
                        break;
                    case "fire" when rest.Length == 0: Each(host => Check(Host<FireSignal>("fire_game_signal")(host, words[1]), line)); break;
                    case "fire":
                        var sent = Numbers(rest);
                        Each(host => Check(Host<FireValue>("fire_game_signal_value")(host, words[1], uint.MaxValue, sent, (uint)sent.Length), line));
                        break;
                    case "step":
                        for (var count = int.Parse(words[1], CultureInfo.InvariantCulture); count > 0; count--) Advance(1 / 60.0);
                        break;
                    case "value":
                        Take(words[1], false);
                        Same(line, Text(Numbers(rest)), _last.GetValueOrDefault(words[1], "no event"));
                        break;
                    case "quiet": Same(line, "", string.Join("; ", Take(words[1], false))); break;
                    case "events" or "own":
                        var expected = rest.Split(';', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries).Select(item => Text(Numbers(item))).Order(StringComparer.Ordinal);
                        Same(line, string.Join("; ", expected), string.Join("; ", Take(words[1], words[0] == "own").Order(StringComparer.Ordinal)));
                        break;
                    case "inside": Same(line, rest, _running.Values.Count(parent => parent == ulong.Parse(words[1], CultureInfo.InvariantCulture)).ToString(CultureInfo.InvariantCulture)); break;
                    default: throw new InvalidOperationException("unknown step: " + line);
                }
            }
        }

        private void Same(string line, string expected, string got) => InnerGameIoTests.Require(expected == got, $"'{line}' at frame {_frame}: got '{got}'");

        private IReadOnlyList<string> Take(string name, bool own)
        {
            var taken = _unread.Where(item => item.Name == name && item.Own == own).Select(item => item.Values).ToArray();
            _unread.RemoveAll(item => item.Name == name && item.Own == own);
            return taken;
        }

        private void Each(Action<ulong> call)
        {
            foreach (var host in _hosts) call(host);
            Drain();
        }

        private void Advance(double delta)
        {
            if (delta > 0) _frame++;
            var frames = _hosts.Select(host => new Frame { Host = host, Time = _frame / 60.0, Delta = delta }).ToArray();
            Check(Export<AdvanceWorld>("libera_effect_world_advance")(_world, frames, (uint)frames.Length), "advance");
            foreach (var frame in frames) Check(frame.Result, "advance an effect");
            Drain();
        }

        // Every copy sends the same: the first is kept, the others are compared with it.
        private void Drain()
        {
            var all = Enumerable.Range(0, Copies).Select(Events).ToArray();
            for (var copy = 1; copy < Copies; copy++)
                InnerGameIoTests.Require(all[copy].SequenceEqual(all[0]), $"copy {copy} sends other events at frame {_frame}: {string.Join(", ", all[copy])} and {string.Join(", ", all[0])}");
            foreach (var item in all[0])
            {
                _unread.Add(item);
                if (!item.Own) _last[item.Name] = item.Values;
                _log.AppendLine(CultureInfo.InvariantCulture, $"{_frame} {(item.Own ? "own " : "")}{item.Name} {item.Values}");
            }
        }

        private IReadOnlyList<Sent> Events(int copy)
        {
            var (host, reference, result) = (_hosts[copy], _references[copy], new List<Sent>());
            while (true)
            {
                Check(Host<NextLife>("next_event")(host, out var life, out var has), "next event");
                if (has == 0) break;
                reference?.Lived(life);
                if (copy != 0) continue;
                var instance = (Convert.ToHexString(life.Container), life.Instance);
                if (life.Kind == 1) _running[instance] = life.ParentInstance;
                else if (life.Kind is 2 or 3 or 5) _running.Remove(instance);
            }
            while (true)
            {
                Check(Host<NextIo>("next_game_io_event")(host, out var item, out var has), "next Game I/O event");
                if (has == 0) break;
                var values = Text(item.Values.Take(item.Width));
                var own = item.Instance != 0;
                if (!own && reference is not null) continue; // without the routes the effect's outputs carry nothing
                var name = own ? InstanceName(host, item) : _package.GameIoPorts[(int)item.Port].Name;
                result.Add(new(name, own, values));
                if (own) reference?.Sent(item, name, values, result);
            }
            // An Instance Output Property is no event: the game reads it.
            foreach (var (container, instance) in reference?.Instances ?? [])
            {
                Check(Host<Target>("instance_target")(host, container, instance, out var generation), "an instance's target");
                var values = new double[16];
                if (Host<GetProperty>("get_instance_property")(host, generation, container, instance, "ownHeat", values, out var width) == 0)
                    reference!.Has(container, instance, Text(values.Take((int)width)));
            }
            reference?.Settle(result);
            return result;
        }

        private readonly Dictionary<(string Container, uint Port), string> _names = [];
        private string InstanceName(ulong host, IoEvent item)
        {
            var key = (Convert.ToHexString(item.Container), item.Port);
            if (_names.TryGetValue(key, out var name)) return name;
            var bytes = new byte[256];
            Check(Host<PortName>("copy_instance_game_io_port_name")(host, item.Container, item.Port, bytes, (ulong)bytes.Length, out var count), "an instance port's name");
            return _names[key] = Encoding.UTF8.GetString(bytes, 0, (int)count);
        }

        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));
        private T Host<T>(string name) where T : Delegate => Export<T>("libera_spawnable_host_" + name);

        public void Dispose()
        {
            foreach (var host in _hosts) Host<Release>("release")(host);
            if (_world != 0) Export<Release>("libera_effect_world_release")(_world);
            GC.KeepAlive(_parallel);
            NativeLibrary.Free(_library);
        }

        private static void Check(int result, string what) => InnerGameIoTests.Require(result == 0, $"{what} failed ({result})");
    }

    // §8.1 and §8.2 in a few lines, from what the instances send themselves.
    private sealed class Reference(SpawnableGroupPackage package)
    {
        private readonly record struct Key(Guid Container, ulong Instance);
        private const string ZeroRows = " 0 0 0 0 0 0 0 0 0 0 0 0"; // of a Matrix whose first row the instance sends itself
        private sealed class Running
        {
            public required Key Parent;
            public required double Time;
            public string? Value;
        }
        private readonly Dictionary<Key, Running> _running = [];
        private readonly Dictionary<string, string> _sent = package.ValueRoutes.Where(route => route.SignalNodeId is null).Select(route => Port(package, route.SourceContainerId)).Distinct().ToDictionary(name => name, _ => "");

        public void Lived(LifeEvent item)
        {
            var key = new Key(new Guid(item.Container, bigEndian: true), item.Instance);
            if (item.Kind == 1) _running[key] = new() { Parent = new(Parent(key.Container), item.ParentInstance), Time = item.Time };
            else if (item.Kind is 2 or 3 or 5) _running.Remove(key);
        }

        public void Sent(IoEvent item, string name, string values, List<Sent> result)
        {
            var key = new Key(new Guid(item.Container, bigEndian: true), item.Instance);
            if (item.Width == 4) values += ZeroRows;
            if (name == "ownSound") result.Add(new(Port(package, key.Container), false, values));
        }

        public IReadOnlyList<(byte[] Container, ulong Instance)> Instances => _running.Keys.Select(key => (key.Container.ToByteArray(bigEndian: true), key.Instance)).ToArray();
        public void Has(byte[] container, ulong instance, string values) =>
            _running[new(new Guid(container, bigEndian: true), instance)].Value = values.Split(' ').Length == 4 ? values + ZeroRows : values;

        public void Settle(List<Sent> result)
        {
            // Inner scopes first: an outer instance keeps the value its youngest inner one had last.
            foreach (var (key, instance) in _running.OrderByDescending(item => Depth(item.Key.Container)))
                if (Youngest(key) is { } value) instance.Value = value;
            foreach (var name in _sent.Keys.ToArray())
            {
                var youngest = _running.Where(item => item.Value.Parent.Container == Guid.Empty && Port(package, item.Key.Container) == name)
                    .OrderByDescending(item => item.Value.Time).ThenByDescending(item => item.Key.Instance).FirstOrDefault().Value?.Value;
                if (youngest is null || youngest == _sent[name]) continue;
                result.Add(new(name, false, _sent[name] = youngest));
            }
        }

        private string? Youngest(Key parent) => _running.Where(item => item.Value.Parent == parent).OrderByDescending(item => item.Value.Time).ThenByDescending(item => item.Key.Instance).FirstOrDefault().Value?.Value;
        private Guid Parent(Guid container) => package.Templates.Single(template => template.ContainerId == container).ParentContainerId ?? Guid.Empty;
        private int Depth(Guid container) => container == Guid.Empty ? 0 : 1 + Depth(Parent(container));

        // The effect's output that the values of a group reach, through the routes.
        private static string Port(SpawnableGroupPackage package, Guid container)
        {
            var route = package.ValueRoutes.First(item => item.SourceContainerId == container);
            while (true)
            {
                var up = package.Templates.Single(template => template.ContainerId == route.SourceContainerId).ParentContainerId ?? Guid.Empty;
                if (up == Guid.Empty) return package.GameIoPorts.First(port => port.NodeId == route.TargetNodeId || port.RuntimeNodeIds?.Contains(route.TargetNodeId) == true).Name;
                route = package.ValueRoutes.Single(item => item.SourceContainerId == up && item.SourceNodeId == route.TargetNodeId);
            }
        }
    }

    private static double[] Numbers(string text) => text.Split(' ', StringSplitOptions.RemoveEmptyEntries).Select(word => double.Parse(word, CultureInfo.InvariantCulture)).ToArray();
    private static string Text(IEnumerable<double> values) => string.Join(' ', values.Select(value => value.ToString("0.####", CultureInfo.InvariantCulture)));

    // ---- The C ABI (Playback.h, GameIo.h) ----

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct WorldOptions
    {
        public uint Size, MaximumEffects, Lanes, WorkSet;
        public ulong Work;
        public IntPtr Parallel, User;
        public ulong Workers;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Frame
    {
        public ulong Host;
        public double Time, Delta;
        public int Result;
        public uint Reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct IoEvent
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
        public ulong Instance;
        public uint Port;
        public byte Kind, Width, IsColor, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public double[] Values;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct LifeEvent
    {
        public uint Kind, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
        public ulong Instance;
        public double Time;
        public ulong Seed;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
        public ulong ParentInstance;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void ParallelTask(IntPtr context, uint index);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void ParallelFor(IntPtr user, uint count, ParallelTask task, IntPtr context);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateWorld(ref WorldOptions options, out ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceWorld(ulong world, [In, Out] Frame[] frames, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FireSignal(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FireValue(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint kind, double[] values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextLife(ulong host, out LifeEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextIo(ulong host, out IoEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Target(ulong host, byte[] container, ulong instance, out ulong generation);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetProperty(ulong host, ulong generation, byte[] container, ulong instance, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [In, Out] double[] values, out uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int PortName(ulong host, byte[] container, uint port, byte[] name, ulong capacity, out ulong count);
}
