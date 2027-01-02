using System.Runtime.InteropServices;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Tests;

// #376 (docs/design/limits-and-costs.md): effects as an author makes them that start more than a Spawnable Group may run
// at once, or have more Signals waiting than a list held. Nothing stops the effect, and what is left out is counted.
internal static class InstanceLimitTests
{
    private const uint Limit = 50;

    public static void Run(string library)
    {
        Multiplying(library);
        Waiting(library);
        Baking(library);
        Names(library);
        Trails(library);
        Console.WriteLine("Instance limits passed.");
    }

    // 10 groups that each start 10 that each start 10: the last group would run 1000 instances.
    private static void Multiplying(string library)
    {
        var inner = Group("火花 inner", FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 1d)));
        var middle = Ten("middle", inner);
        var outer = Ten("outer", middle);
        var root = Starts(outer);
        using var host = new Host(SpawnableGroupPackage.Compile(new(root.Nodes, root.Edges) { AutoDestroyWhenIdle = true }), library, Limit);
        for (var step = 0; step <= 150; step++) host.Advance(step);
        Require(host.Spawned[outer.Id] == 10 && host.Spawned[middle.Id] == Limit && host.Spawned[inner.Id] == Limit,
            $"10 x 10 x 10 with a limit of {Limit}: {string.Join(", ", host.Spawned.Values)} instances.");
        Require(host.Counter(9) == 50 + 450 && host.Counter(10) == 0, $"Left out: {host.Counter(9)}, for memory {host.Counter(10)}.");
        Require(host.Report(memory: false) == (inner.Id, 450, Limit), $"The report names {host.Report(false)}.");
        Require(host.Name(inner.Id) == "outer / middle / 火花 inner" && host.Name(outer.Id) == "outer", $"The names are {host.Name(inner.Id)}, {host.Name(outer.Id)}.");
        Require(host.Report(memory: true) is null, "Nothing was left out for memory.");
        Require(host.Finished, "The effect must end by itself: nothing waits for what was left out.");
        using var all = new Host(SpawnableGroupPackage.Compile(new(root.Nodes, root.Edges) { AutoDestroyWhenIdle = true }), library, 0);
        for (var step = 0; step <= 150; step++) all.Advance(step);
        Require(all.Spawned[inner.Id] == 1000 && all.Counter(9) == 0 && all.Counter(10) == 0 && all.Finished,
            $"10 x 10 x 10 with the default limits: {all.Spawned[inner.Id]} instances, {all.Counter(9)} and {all.Counter(10)} left out.");
    }

    // #654: 4 groups a step, each there for 6 steps and its Trail for 60 more. 24 run at once; with their Trails the limit is full, and no spawn is lost.
    private static void Trails(string library)
    {
        var go = FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", "Go"));
        var hit = Group("hit", FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", .1)));
        var package = SpawnableGroupPackage.Compile(new([go, hit], [new(go.Id, hit.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false });
        using var host = new Host(package with { Templates = [.. package.Templates.Select(item => item with { TrailSeconds = 1 })] }, library, Limit);
        for (var step = 0; step < 100; step++)
        {
            host.Advance(step);
            for (var index = 0; index < 4; index++) host.Fire(go.Id);
        }
        host.Advance(100);
        Require(host.Spawned[hit.Id] == 400 && host.Counter(9) == 0, $"400 groups with a Trail and a limit of {Limit}: {host.Spawned[hit.Id]} instances, {host.Counter(9)} left out.");
    }

    // A Signal at every step whose Delay lasts 4 s: 240 wait at once, in the effect and in a group.
    private static void Waiting(string library)
    {
        foreach (var inGroup in new[] { false, true })
        {
            var go = FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", "Go"));
            var delay = FinishFixtures.Node("Delay", FinishFixtures.Parameter("seconds", "float", 4d));
            var hit = Group("hit", FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 0.1)));
            GraphSnapshot graph;
            if (inGroup)
            {
                var (start, pin) = (FinishFixtures.Node("OnStart"), FinishFixtures.Node("SpawnInputSignal") with { Name = "Hit" });
                var launcher = FinishFixtures.Node("SpawnableGroup") with { Name = "launcher", ChildGraph = new([pin, delay, hit],
                    [new(pin.Id, delay.Id, "signal", "then"), new(delay.Id, hit.Id, "spawn", "then")]) };
                graph = new([go, start, launcher], [new(start.Id, launcher.Id, "spawn", "then"), new(go.Id, launcher.Id, SpawnableGroupSchema.PortId(pin.Id), "then")]);
            }
            else graph = new([go, delay, hit], [new(go.Id, delay.Id, "signal", "then"), new(delay.Id, hit.Id, "spawn", "then")]);
            using var host = new Host(SpawnableGroupPackage.Compile(graph with { AutoDestroyWhenIdle = false }), library, Limit);
            for (var step = 0; step <= 600; step++)
            {
                host.Advance(step);
                if (step < 300) host.Fire(go.Id);
            }
            Require(host.Spawned[hit.Id] == 300 && host.Counter(9) == 0,
                $"300 Signals through a Delay {(inGroup ? "in a group" : "in the effect")}: {host.Spawned[hit.Id]} instances, {host.Counter(9)} left out.");
            // 600 in one step are due at the same time.
            for (var index = 0; index < 600; index++) host.Fire(go.Id);
            for (var step = 601; step <= 900; step++) host.Advance(step);
            Require(host.Spawned[hit.Id] + host.Counter(9) == 900,
                $"600 Signals at once through a Delay {(inGroup ? "in a group" : "in the effect")}: {host.Spawned[hit.Id] - 300} instances, {host.Counter(9)} left out.");
        }
    }

    // #376: what a package stores of a name, and what the readers refuse.
    private static void Names(string library)
    {
        var name = new string('\u706b', 100) + "\n"; // 300 bytes: cut after 85 whole characters
        var group = Group(name, FinishFixtures.Node("LifeTime"));
        var other = Group("other", FinishFixtures.Node("LifeTime"));
        var package = SpawnableGroupPackage.Compile(new([group, other], []));
        package = package with { Templates = [.. package.Templates.Select(template => template.ContainerId == other.Id ? template with { Name = "" } : template)] };
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var read = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(read.Templates.Single(template => template.ContainerId == group.Id).Name == name[..85], "A long name must be cut between two characters.");
        using (var host = new Host(package, library, Limit))
        {
            Require(host.Name(group.Id) == name[..85], "Core read another name.");
            Require(host.Name(other.Id) == other.Id.ToString(), $"A group without a name must give its id, not '{host.Name(other.Id)}'.");
            Require(host.Name(Guid.NewGuid()) is null, "An unknown group has no name.");
        }
        // The chain goes through an Effect node, whose own groups get ids of their own.
        var effect = EffectNodeAssets.CreateNode(new EffectNodeAssets.LoadedEffect("Rocket.lfxproj", new([Group("Burst", FinishFixtures.Node("LifeTime"))], []), "1", []), null, null, 0, 0) with { Name = "Rocket" };
        var placed = SpawnableGroupPackage.Compile(new([effect], []));
        using (var host = new Host(placed, library, Limit))
        {
            var names = placed.Templates.Select(template => host.Name(template.ContainerId)).Order(StringComparer.Ordinal).ToArray();
            Require(names is ["Rocket", "Rocket / Burst"], $"The names with an Effect node are {string.Join(", ", names)}.");
        }
        var none = SpawnableGroupPackageBinary.Serialize(package with { Templates = [.. package.Templates.Select(template => template with { Name = "" })] });
        Require(bytes.Length - none.Length == 1 + 255 + 1, $"The names take {bytes.Length - none.Length} bytes.");
        var at = bytes.AsSpan().IndexOf(System.Text.Encoding.UTF8.GetBytes(name[..85]));
        foreach (var broken in new byte[] { 0xff, 0x07 })
        {
            var copy = (byte[])bytes.Clone();
            copy[at] = broken;
            var refused = false;
            try { SpawnableGroupPackageBinary.Deserialize(copy); }
            catch (InvalidDataException) { refused = true; }
            Require(refused, $"The converter read a name with the byte {broken:x2}.");
            Require(Host.Loads(copy, library) is false, $"Core read a name with the byte {broken:x2}.");
        }
        Require(Host.Loads(bytes, library), "Core must read the whole package.");
    }

    // A bake reads no events; it goes on when more wait than the queue holds.
    private static void Baking(string library)
    {
        var root = Starts(Group("hit", FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 0.1))));
        using var native = new LiberaFx.Services.Bake.BakeHost(library);
        var host = native.Create(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new(root.Nodes, root.Edges))), eventCapacity: 4);
        try { native.RunTo(host, 1); }
        finally { native.Release(host); }
    }

    private static (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges) Starts(GraphNodeSnapshot group)
    {
        var (start, ten) = (FinishFixtures.Node("OnStart"), FinishFixtures.Node("Sequence", FinishFixtures.Parameter("outputs", "int", 10)));
        return ([start, ten, group], [new(start.Id, ten.Id, "signal", "then"),
            .. Enumerable.Range(0, 10).Select(index => new GraphConnectionSnapshot(ten.Id, group.Id, "spawn", $"then_{index}"))]);
    }

    private static GraphNodeSnapshot Ten(string name, GraphNodeSnapshot child)
    {
        var (nodes, edges) = Starts(child);
        return FinishFixtures.Node("SpawnableGroup") with { Name = name, ChildGraph = new([.. nodes, FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 1d))], edges) };
    }

    private static GraphNodeSnapshot Group(string name, params GraphNodeSnapshot[] nodes) =>
        FinishFixtures.Node("SpawnableGroup") with { Name = name, ChildGraph = new(nodes, []) };

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    // The C ABI as an engine uses it, with a limit of its own.
    private sealed class Host : IDisposable
    {
        private readonly nint _library;
        private readonly ulong _handle;
        public Dictionary<Guid, uint> Spawned { get; } = [];

        public Host(SpawnableGroupPackage package, string library, uint limit)
        {
            _library = NativeLibrary.Load(library);
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, limit, 0, 128, 10000, out _handle), "create");
            foreach (var template in package.Templates) Spawned[template.ContainerId] = 0;
        }

        public static bool Loads(byte[] bytes, string library)
        {
            var native = NativeLibrary.Load(library);
            try
            {
                var create = Marshal.GetDelegateForFunctionPointer<Create>(NativeLibrary.GetExport(native, "libera_spawnable_host_create"));
                if (create(bytes, (ulong)bytes.Length, 0, 0, 128, 10000, out var handle) != 0) return false;
                Marshal.GetDelegateForFunctionPointer<Release>(NativeLibrary.GetExport(native, "libera_spawnable_host_release"))(handle);
                return true;
            }
            finally { NativeLibrary.Free(native); }
        }

        public string? Name(Guid group)
        {
            var copy = Export<CopyName>("libera_spawnable_host_copy_group_name");
            var id = group.ToByteArray(bigEndian: true);
            var result = copy(_handle, id, null, 0, out var size);
            if (result != 0) return null;
            var text = new byte[size];
            Require(copy(_handle, id, text, size - 1, out _) != 0, "A buffer that is too small must be refused.");
            Check(copy(_handle, id, text, size, out _), "copy_group_name");
            return System.Text.Encoding.UTF8.GetString(text);
        }

        public bool Finished
        {
            get
            {
                Check(Export<ReadFinished>("libera_spawnable_host_root_finished")(_handle, out var finished), "root_finished");
                return finished != 0;
            }
        }

        public void Advance(int step)
        {
            var result = 6;
            for (var attempt = 0; attempt < 16 && result == 6; attempt++) // 6: read the events and go on
            {
                result = Export<AdvanceHost>("libera_spawnable_host_advance")(_handle, step / 60.0, step == 0 || attempt != 0 ? 0 : 1 / 60.0);
                Drain();
            }
            Check(result, $"advance {step}");
        }

        public void Fire(Guid node) => Check(Export<Dispatch>("libera_spawnable_host_dispatch_signal")(_handle, node.ToByteArray(bigEndian: true)), "dispatch_signal");

        public ulong Counter(int index)
        {
            var values = new ulong[16];
            Check(Export<Counters>("libera_spawnable_host_counters")(_handle, values, 16, out _), "counters");
            return values[index];
        }

        public (Guid Group, ulong Rejected, ulong Limit)? Report(bool memory)
        {
            var result = Export<ReadReport>("libera_spawnable_host_instance_limit_report")(_handle, memory ? 1u : 0u, out var report);
            if (report.Rejected == 0) return null;
            Check(result, "instance_limit_report");
            return (new Guid(report.Container, bigEndian: true), report.Rejected, report.Limit);
        }

        private void Drain()
        {
            while (true)
            {
                Check(Export<NextEvent>("libera_spawnable_host_next_event")(_handle, out var item, out var has), "next_event");
                if (has == 0) return;
                if (item.Kind == 1) Spawned[new Guid(item.Container, bigEndian: true)]++;
            }
        }

        public void Dispose()
        {
            Export<Release>("libera_spawnable_host_release")(_handle);
            NativeLibrary.Free(_library);
        }

        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));
        private static void Check(int result, string call) => Require(result == 0, $"{call}: result {result}.");

        [StructLayout(LayoutKind.Sequential)]
        private struct Limits { [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container; public ulong Rejected, Limit; }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct Event
        {
            public uint Kind, Reserved;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
            public ulong Instance;
            public double Time;
            public ulong Seed;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
            public ulong Parent;
        }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] bytes, ulong count, uint limit, ulong memory, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadFinished(ulong host, out uint finished);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceHost(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Dispatch(ulong host, byte[] node);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Counters(ulong host, [Out] ulong[] values, uint capacity, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadReport(ulong host, uint memory, out Limits report);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CopyName(ulong host, byte[] group, byte[]? text, ulong capacity, out ulong size);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, out Event item, out uint has);
    }
}
