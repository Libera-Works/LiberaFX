using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #262 (docs/design/instance-matrix.md): every Spawnable Group's built-in Instance Matrix pin, the Instance Matrix
// node, the package header flag 256 and the runtime query (libera_spawnable_host_instance_matrix / _position).
// --instance-matrix
internal static partial class InstanceMatrixTests
{
    public static void Run()
    {
        VerifyLowering();
        VerifyPackage();
        VerifyNative();
        VerifySiblingMatrix();
        VerifyInnermostReader();
        Console.WriteLine("Instance Matrix tests passed.");
    }

    private static (GraphSnapshot Graph, GraphNodeSnapshot Group) Spawning(bool wired, bool live = false, bool reader = false)
    {
        var start = Node("OnStart");
        var place = Node("Transform", ("position", new[] { 3.0, 0.0, 4.0 }));
        var life = Node("LifeTime", ("seconds", 2.0));
        var inner = new List<GraphNodeSnapshot> { life };
        var innerEdges = new List<GraphConnectionSnapshot>();
        if (reader)
        {
            var read = Node(InstanceMatrixLowering.KindName);
            var axes = Node("MatrixAxes");
            var output = Node("SpawnOutputVector3");
            inner.AddRange([read, axes, output]);
            innerEdges.AddRange([new(read.Id, axes.Id, "matrix", "value"), new(axes.Id, output.Id, "a", "translation")]);
        }
        var group = Node("SpawnableGroup", live ? [(InstanceMatrixLowering.BindingParameterId, 1)] : []) with
        {
            ChildGraph = new(inner.ToArray(), innerEdges.ToArray())
        };
        var edges = new List<GraphConnectionSnapshot> { new(start.Id, group.Id, "spawn", "then") };
        if (wired) edges.Add(new(place.Id, group.Id, InstanceMatrixLowering.PortId, "value"));
        return (new GraphSnapshot([start, place, group], edges.ToArray()), group);
    }

    private static GraphNodeSnapshot[] Inputs(GraphSnapshot lowered, Guid group) =>
        lowered.Nodes.Single(node => node.Id == group).ChildGraph!.Nodes.Where(node => SpawnableGroupSchema.IsInput(node.Kind)).ToArray();

    private static void VerifyLowering()
    {
        var (plain, plainGroup) = Spawning(wired: false);
        GraphValidator.Validate(plain);
        Require(Inputs(OwnerMatrixLowering.Lower(plain), plainGroup.Id).Length == 0,
            "An unconnected, unread Instance Matrix adds no Spawn Input (the runtime takes the identity).");

        var (wired, wiredGroup) = Spawning(wired: true);
        GraphValidator.Validate(wired);
        var lowered = OwnerMatrixLowering.Lower(wired);
        var rows = Inputs(lowered, wiredGroup.Id);
        Require(rows.Length == 4 && rows.All(row => row.PortType == "FloatX4" && !SpawnableGroupSchema.IsLive(row)),
            "A wired Instance Matrix becomes four captured Vector4 rows.");
        Require(!lowered.Connections.Any(edge => edge.TargetNodeId == wiredGroup.Id && edge.TargetPortId == InstanceMatrixLowering.PortId),
            "The built-in pin's edge moves onto the hidden input.");

        var (live, liveGroup) = Spawning(wired: true, live: true);
        Require(Inputs(OwnerMatrixLowering.Lower(live), liveGroup.Id).All(SpawnableGroupSchema.IsLive),
            "Instance Matrix binding Live keeps the rows Live.");

        var (read, readGroup) = Spawning(wired: false, reader: true);
        GraphValidator.Validate(read);
        var loweredRead = OwnerMatrixLowering.Lower(read);
        Require(Inputs(loweredRead, readGroup.Id).Length == 4 &&
                !All(loweredRead).Any(node => InstanceMatrixLowering.IsNode(node.Kind)),
            "An Instance Matrix node reads the hidden input (identity rows when the pin is unconnected).");

        var stray = new GraphSnapshot([Node(InstanceMatrixLowering.KindName)], []);
        RequireInvalid(() => OwnerMatrixLowering.Lower(stray), "Instance Matrix outside a Spawnable Group is refused.");

        var definition = SpawnableGroupSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.SpawnableGroup),
            wiredGroup.ChildGraph);
        Require(definition.InputPorts!.Any(port => port.Id == InstanceMatrixLowering.PortId && port.PortType == "Matrix"),
            "Every Spawnable Group shows the Instance Matrix pin.");
    }

    private static void VerifyPackage()
    {
        var (wired, wiredGroup) = Spawning(wired: true);
        var package = SpawnableGroupPackage.Compile(wired);
        var template = package.Templates.Single(item => item.ContainerId == wiredGroup.Id);
        Require(template.InstanceMatrixInput is { } row && row + 4 <= template.Inputs.Count,
            "The template records its Instance Matrix rows.");
        var again = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package));
        Require(again.Templates.Single(item => item.ContainerId == wiredGroup.Id).InstanceMatrixInput == template.InstanceMatrixInput,
            "The Instance Matrix rows round-trip (header flag 256).");
        var (plain, plainGroup) = Spawning(wired: false);
        Require(SpawnableGroupPackage.Compile(plain).Templates.Single(item => item.ContainerId == plainGroup.Id).InstanceMatrixInput is null,
            "An unconnected Instance Matrix writes no rows.");
    }

    private static void VerifyNative()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var next = Export<NextEvent>("libera_spawnable_host_next_event");
        var matrix = Export<InstanceMatrix>("libera_spawnable_host_instance_matrix");
        var position = Export<InstancePosition>("libera_spawnable_host_instance_position");

        double[] Play(bool wired, out double[] host)
        {
            var (graph, group) = Spawning(wired);
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var handle), "create");
            try
            {
                var instances = new List<ulong>();
                for (var frame = 0; frame < 3; frame++)
                {
                    Check(advance(handle, frame / 60.0, frame == 0 ? 0 : 1 / 60.0), $"advance {frame}");
                    while (true)
                    {
                        Check(next(handle, out var item, out var has), "next event");
                        if (has == 0) break;
                        if (item.Kind == 1 && new Guid(item.Container, bigEndian: true) == group.Id) instances.Add(item.Instance);
                    }
                }
                Require(instances.Count == 1, $"One instance spawns ({instances.Count}).");
                var values = new double[16];
                host = new double[3];
                var container = group.Id.ToByteArray(true);
                Check(matrix(handle, container, instances[0], values), "instance matrix");
                Check(position(handle, container, instances[0], host), "instance position");
                Require(matrix(handle, container, instances[0] + 1000, values.ToArray()) != 0, "An unknown instance is refused.");
                return values;
            }
            finally { Check(release(handle), "release"); }
        }

        var placed = Play(wired: true, out var placedHost);
        Require(Math.Abs(placed[3] - 3) < 1e-6 && Math.Abs(placed[7]) < 1e-6 && Math.Abs(placed[11] - 4) < 1e-6 && placed[0] == 1 && placed[15] == 1,
            $"The instance reads the wired matrix ({string.Join(", ", placed)}).");
        // The default basis converts metres into host units and may swap axes: the length scales, it never vanishes.
        Require(placedHost.All(double.IsFinite) && Math.Sqrt(placedHost.Sum(value => value * value)) > 1,
            $"The host position is the translation in host coordinates ({string.Join(", ", placedHost)}).");
        var identity = Play(wired: false, out var originHost);
        Require(identity.SequenceEqual(new double[] { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }) && originHost.All(value => value == 0),
            "An unconnected Instance Matrix is the identity at the effect's world origin.");
    }

    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);

    // Only the innermost of two nested groups needs the owner's matrix or the world origin: the outer group gets the matrix too,
    // once, and keeps all its nodes.
    private static void VerifyInnermostReader()
    {
        foreach (var kind in new[] { "OwnerMatrix", "DirectDraw" })
            foreach (var outer in new[] { "SpawnableGroup", "GraphGroup" })
            {
                GraphNodeSnapshot Group(string type, string name, params GraphNodeSnapshot[] inside) =>
                    Node(type) with { Name = name, ChildGraph = new GraphSnapshot(inside, []) };
                var graph = new GraphSnapshot([Node("OwnerMatrix"), Group(outer, "A", Node("Transform") with { Name = "T0" },
                    Node("Transform") with { Name = "T1" }, Group("SpawnableGroup", "B", Node(kind) with { ChildGraph = null }))], []);
                var lowered = kind == "OwnerMatrix" ? OwnerMatrixLowering.Lower(graph) : WorldOriginLowering.Lower(graph);
                var inner = lowered.Nodes.Single(node => node.Name == "A").ChildGraph!;
                Require(new[] { "T0", "T1", "B" }.All(name => inner.Nodes.Count(node => node.Name == name) == 1) &&
                        inner.Connections.GroupBy(edge => (edge.TargetNodeId, edge.TargetPortId)).All(wires => wires.Count() == 1),
                    $"{kind} only in the innermost group: {outer} A keeps its nodes ({string.Join(", ", inner.Nodes.Select(node => node.Name))}).");
            }
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        var parameters = values.Select(item =>
        {
            var parameter = definition.Parameters.Single(candidate => candidate.Id == item.Id);
            return new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(item.Value));
        }).ToArray();
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters);
    }

    private static void Check(int result, string what)
    {
        if (result != 0) throw new InvalidOperationException($"{what} failed ({result}).");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void RequireInvalid(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(message);
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct HostEvent
    {
        public uint Kind, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
        public ulong Instance;
        public double Time;
        public ulong Seed;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
        public ulong Parent;
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, out HostEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int InstanceMatrix(ulong host, byte[] container, ulong instance, [Out] double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int InstancePosition(ulong host, byte[] container, ulong instance, [Out] double[] values);
}
