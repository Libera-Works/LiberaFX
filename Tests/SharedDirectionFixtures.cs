using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #367 (docs/design/shared-point-sets.md §5a): the point attributes LIBERA FX converts. A game puts six arrows under one shared
// name, with a velocity, a normal (its aim), a rotation and a radius each, in its engine's own axes and units. One effect on
// a turned and scaled owner puts a particle at place + velocity + 10 aim + 20 (the rotation's forward), radius wide, so
// one position tells whether every value arrived right. The engine checks (Unreal Libera.Runtime.SharedChandelier, Unity
// LiberaSharedChandelierVerification, Godot shared_chandelier_smoke) read shared-directions.lfxp and .txt, make the
// engine's values with the engine's own functions and expect the same positions; Run does it here with three bases.
internal static class SharedDirectionFixtures
{
    private const string Name = "Hero/Arrows";
    private static readonly Guid Id = new("20100000-0000-0000-0000-0000000d0367");
    private static readonly SharedPointName Entry = new(Id, Name,
        SharedPointNames.ParseAttributes("Velocity, Normal, Rotation, Radius"));
    private const double Radius = .25, Tolerance = 1e-3;
    // The rotation, as an engine's "look" function takes it: where forward and up go.
    private static readonly double[] Forward = [1 / 3.0, 2 / 3.0, 2 / 3.0], Up = [2 / 3.0, 1 / 3.0, -2 / 3.0];
    private static readonly double[] Owner = [4, 5, 6];
    private static readonly double[] OwnerScale = [2, 3, .5];
    private static readonly double[][] Axes = [[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]];

    private sealed record Arrow(double[] Place, double[] Speed, double[] Aim)
    {
        public double[] Expected => Add(Add(Place, Speed), Add(Scale(Aim, 10), Scale(Forward, 20)));
    }
    private static readonly Arrow[] Arrows = [.. Axes.Select((axis, index) =>
        new Arrow([1 + index, 2, -3 + index * .5], Scale(axis, 3), Axes[(index + 2) % 6]))];

    internal static void Write(string directory)
    {
        static string F(double[] values) => string.Join(' ', values.Select(value => value.ToString("R", CultureInfo.InvariantCulture)));
        var (graph, bytes) = Compile();
        File.WriteAllBytes(Path.Combine(directory, "shared-directions.lfxp"), bytes);
        // Libera metres and axes (X right, Y up, Z forward); the owner is turned like the arrows.
        File.WriteAllLines(Path.Combine(directory, "shared-directions.txt"),
            ["system " + SharedChandelierFixtures.System(graph).ToString("D"), "name " + Name, "radius " + F([Radius]), "tolerance " + F([Tolerance]),
             "owner " + F(Owner), "ownerscale " + F(OwnerScale), "forward " + F(Forward), "up " + F(Up),
             .. Arrows.Select(arrow => $"arrow {F(arrow.Place)} {F(arrow.Speed)} {F(arrow.Aim)} {F(arrow.Expected)}")]);
    }

    private static (GraphSnapshot Graph, byte[] Bytes) Compile()
    {
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = [Entry];
        try
        {
            var graph = SampleOwnerWiring.Wire(Map(ParticleSamples.Create(ParticleSamples.SharedChandelierName)), "shared-directions");
            GraphValidator.ValidateDocument(graph);
            return (graph, SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
        finally { SharedPointNames.Current = saved; }
    }

    // The chandelier's effect, reading the arrows' name, with another spawn position, size and no motion.
    private static GraphSnapshot Map(GraphSnapshot graph)
    {
        static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, object value) => node with
        {
            Parameters = node.Parameters!.Select(item => item.Id == id ? item with { Value = JsonSerializer.SerializeToElement(value) } : item).ToArray()
        };
        var nodes = graph.Nodes.Select(node => node.Name switch
        {
            "Every chandelier's candles" => With(With(node, "shared", Id.ToString("D")), "sharedName", Name),
            "Alive" => With(node, "attribute", "Radius"),
            "× flame size" => With(node, "b", 1.0),
            "Rise" => With(node, "value", new double[] { 0, 0, 0 }),
            _ => node.ChildGraph is { } child ? node with { ChildGraph = Map(child) } : node
        }).ToList();
        if (nodes.FirstOrDefault(node => node.Name == "Candle position") is not { } read) return graph with { Nodes = nodes };
        var edges = graph.Connections.ToList();
        var sample = nodes.Single(node => node.Name == "Its candle");
        var output = nodes.Single(node => node.Name == "Spawn output");
        edges.RemoveAll(edge => edge.SourceNodeId == read.Id); // it gives Position and Normal

        Guid Node(string kind, string name, params (string Id, string Type, object Value)[] parameters)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: [.. parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]);
            nodes.Add(node);
            return node.Id;
        }
        Guid Read(string attribute, string type)
        {
            var id = Node("PointSetReadAttribute", attribute, ("attribute", "string", attribute), ("type", "string", type));
            edges.Add(new(sample.Id, id, "location", "location"));
            return id;
        }
        (Guid, string?) Sum((Guid Id, string? Pin) a, (Guid Id, string? Pin) b)
        {
            var id = Node("AddVector3", "Sum");
            edges.Add(new(a.Id, id, "a", a.Pin));
            edges.Add(new(b.Id, id, "b", b.Pin));
            return (id, null); // the math nodes have only the one output
        }
        (Guid, string?) Times((Guid Id, string? Pin) a, double factor)
        {
            var id = Node("MultiplyVector3", "Times", ("b", "vector3", new[] { factor, factor, factor }));
            edges.Add(new(a.Id, id, "a", a.Pin));
            return (id, null);
        }
        var turned = Node("QuaternionRotateVector", "Forward", ("vector", "vector3", new double[] { 0, 0, 1 }));
        edges.Add(new(Read("Rotation", "Float4"), turned, "q", "value"));
        var (sum, pin) = Sum(Sum((read.Id, "Position"), (Read("Velocity", "Float3"), "value")), Sum(Times((read.Id, "Normal"), 10), Times((turned, "value"), 20)));
        edges.Add(new(sum, output.Id, "position", pin));
        return graph with { Nodes = nodes, Connections = edges };
    }

    // An engine's axes: which host axis each effect axis is, and its sign.
    private sealed record Engine(string Name, int[] Axes, double Units)
    {
        public double[] ToHost(double[] effect)
        {
            var host = new double[3];
            for (var i = 0; i < 3; ++i) host[Math.Abs(Axes[i]) - 1] = effect[i] * Math.Sign(Axes[i]);
            return host;
        }
        private double[] ToEffect(double[] host) => [.. Axes.Select(axis => host[Math.Abs(axis) - 1] * Math.Sign(axis))];
        /// <summary>The host's matrix (rows) of what <paramref name="effect"/> does to a direction in effect axes.</summary>
        public double[][] Matrix(Func<double[], double[]> effect)
        {
            var columns = new[] { new double[] { 1, 0, 0 }, [0, 1, 0], [0, 0, 1] }.Select(axis => ToHost(effect(ToEffect(axis)))).ToArray();
            return [.. Enumerable.Range(0, 3).Select(row => columns.Select(column => column[row]).ToArray())];
        }
    }

    internal static void Run(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var publish = Export<SetSharedPoints>("libera_effect_world_set_shared_points");
        var (graph, bytes) = Compile();
        var system = SharedChandelierFixtures.System(graph).ToByteArray(true);
        double[] right = [Up[1] * Forward[2] - Up[2] * Forward[1], Up[2] * Forward[0] - Up[0] * Forward[2], Up[0] * Forward[1] - Up[1] * Forward[0]];
        double[] Turn(double[] v) => Add(Add(Scale(right, v[0]), Scale(Up, v[1])), Scale(Forward, v[2]));
        foreach (var engine in new Engine[] { new("Unity", [1, 2, 3], 1), new("Unreal", [2, 3, 1], 100), new("Godot", [1, 2, -3], 1) })
        {
            Check(Export<WorldCreate>("libera_effect_world_create")(4, 0, out var world));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                var basis = new Basis { AxisX = engine.Axes[0], AxisY = engine.Axes[1], AxisZ = engine.Axes[2], UnitsPerMetre = engine.Units };
                Check(Export<SetBasis>("libera_spawnable_host_set_coordinate_basis")(host, ref basis));
                // The owner: turned and scaled, away from the world origin.
                var linear = engine.Matrix(v => Turn([v[0] * OwnerScale[0], v[1] * OwnerScale[1], v[2] * OwnerScale[2]]));
                var place = Scale(engine.ToHost(Owner), engine.Units);
                Check(Export<SetOwner>("libera_spawnable_host_set_owner_matrix")(host,
                    [.. Enumerable.Range(0, 3).SelectMany(row => linear[row].Append(place[row]))]));
                var turn = Quaternion(engine.Matrix(Turn));
                double[] Four(double[] value) => [.. value, 0];
                float[] values = [.. Arrows.SelectMany(arrow => new[]
                {
                    Four(Scale(engine.ToHost(arrow.Speed), engine.Units)),
                    Four(engine.ToHost(arrow.Aim)), turn, [Radius * engine.Units, 0, 0, 0]
                }).SelectMany(value => value).Select(value => (float)value)];
                Check(publish(world, 7, Name, [.. Arrows.SelectMany(arrow => Scale(engine.ToHost(arrow.Place), engine.Units))],
                    [.. Enumerable.Range(0, Arrows.Length).Select(index => (ulong)index)], (uint)Arrows.Length,
                    [.. Entry.Attributes.Select(item => item.Name)], (uint)Entry.Attributes.Count, values, ref basis));
                for (var frame = 0; frame < 20; ++frame)
                {
                    Frame[] frames = [new() { Host = host, Time = frame / 60.0, Delta = 1 / 60.0 }];
                    Check(Export<WorldAdvance>("libera_effect_world_advance")(world, frames, 1, frames[0].Delta));
                    Check(frames[0].Result);
                }
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, system, out var alive));
                var found = new bool[Arrows.Length];
                for (uint index = 0; index < alive; ++index)
                {
                    Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(host, system, index, memory));
                    // A particle's position is from the effect's origin, in world axes: the owner's turn and scale change nothing.
                    double[] at = Add([.. Enumerable.Range(0, 3).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane))], Owner);
                    var arrow = Array.FindIndex(Arrows, item => Add(item.Expected, Scale(at, -1)).All(value => Math.Abs(value) < Tolerance));
                    Require(arrow >= 0, $"{engine.Name}: the particle at ({string.Join(", ", at.Select(value => value.ToString("F4", CultureInfo.InvariantCulture)))}) is where no arrow points.");
                    Require(Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 7) - Radius) < 1e-6, engine.Name + ": the radius is a length in metres.");
                    found[arrow] = true;
                }
                Require(found.All(item => item), $"{engine.Name}: every arrow has a particle ({alive} alive).");
            }
            finally
            {
                Marshal.FreeHGlobal(memory);
                Export<Release>("libera_spawnable_host_release")(host);
                Export<Release>("libera_effect_world_release")(world);
            }
        }
        Console.WriteLine("PASS shared directions: place, velocity, aim, rotation and radius sent in Unity's, Unreal's and Godot's axes and units give the same particles, on a turned and scaled owner");
    }

    // A proper rotation's quaternion (x, y, z, w); w is not small for the one here.
    private static double[] Quaternion(double[][] m)
    {
        var w = Math.Sqrt(1 + m[0][0] + m[1][1] + m[2][2]) / 2;
        Require(w > .1, "The test's rotation has a usable w.");
        return [(m[2][1] - m[1][2]) / (4 * w), (m[0][2] - m[2][0]) / (4 * w), (m[1][0] - m[0][1]) / (4 * w), w];
    }

    private static double[] Add(double[] a, double[] b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
    private static double[] Scale(double[] a, double factor) => [a[0] * factor, a[1] * factor, a[2] * factor];
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native shared directions operation failed: " + result);

    [StructLayout(LayoutKind.Sequential)] private struct Basis { public int AxisX, AxisY, AxisZ; public double UnitsPerMetre; }
    [StructLayout(LayoutKind.Sequential)] private struct Frame { public ulong Host; public double Time, Delta; public int Result; public uint Reserved; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldCreate(uint effects, ulong workerThreads, out ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldAdvance(ulong world, [In, Out] Frame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBasis(ulong host, ref Basis basis);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSharedPoints(ulong world, ulong publisher,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] positions, ulong[] ids, uint count,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] attributes, uint attributeCount, float[] values,
        ref Basis basis);
}
