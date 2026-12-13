using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #92: particle topologies are built in effect world. Two CPU producers with different Draw Matrices meet
// in one Merge; each lowered Ribbon renderer names its producer's Draw Matrix rows (sourceDrawMatrixRowNodeIds)
// and its own (drawMatrixRowNodeIds, applied on top). Natively, the rows read back place each producer's
// particles where its sprites are drawn and the Chain built from them lies there. GPU topology draws name
// the Ribbon renderer's own rows; the program applies them on top of the system's Draw Matrix.
internal static class TopologyDrawMatrixTests
{
    public static void Run()
    {
        var graph = Merged(ownMatrix: true);
        GraphValidator.ValidateDocument(RibbonTestGraphs.Direct(graph));
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        JsonElement[] ribbons;
        using (var scene = JsonDocument.Parse(package.RootRenderConfiguration))
            ribbons = scene.RootElement.GetProperty("cpuParticles").EnumerateArray()
                .Where(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon").Select(node => node.Clone()).ToArray();
        Require(ribbons.Length == 2, $"A Merge of two producers lowers to one Ribbon renderer per producer ({ribbons.Length}).");
        var systems = graph.Nodes.Where(node => node.Kind.Value == "CpuParticle").ToDictionary(node => node.Id, node => node.Name);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var rootValue = Export<RootValue>("libera_spawnable_host_root_value");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                Check(advance(host, 0, 0));
                Check(advance(host, .1, .1));
                double[] Matrix(JsonElement ids)
                {
                    var matrix = new double[16];
                    var row = 0;
                    foreach (var id in ids.EnumerateArray())
                    {
                        Check(rootValue(host, id.GetGuid().ToByteArray(true), out var value));
                        Require(value.ComponentCount == 4, "A Draw Matrix row is a FloatX4.");
                        (matrix[row * 4], matrix[row * 4 + 1], matrix[row * 4 + 2], matrix[row * 4 + 3]) = (value.X, value.Y, value.Z, value.W);
                        ++row;
                    }
                    Require(row == 4, "A Draw Matrix has four rows.");
                    return matrix;
                }
                var seen = new HashSet<string>();
                foreach (var ribbon in ribbons)
                {
                    var system = ribbon.GetProperty("ribbon").GetProperty("sourceNodeId").GetGuid();
                    var name = systems[system];
                    Require(ribbon.GetProperty("sourceDrawMatrixRowNodeIds").GetArrayLength() == 4 &&
                            ribbon.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4,
                        $"{name}: the Ribbon renderer names its producer's Draw Matrix rows and its own.");
                    var source = Matrix(ribbon.GetProperty("sourceDrawMatrixRowNodeIds"));
                    var own = Matrix(ribbon.GetProperty("drawMatrixRowNodeIds"));
                    var placement = Multiply(own, source);
                    var key = system.ToByteArray(true);
                    Check(count(host, key, out var alive));
                    Require(alive == 2, $"{name}: both particles are alive ({alive}).");
                    var snapshots = new Snapshot[alive];
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, key, index, out var read));
                        var (x, y, z) = (read.x, read.y, read.z);
                        read.x = (float)(placement[0] * x + placement[1] * y + placement[2] * z + placement[3]);
                        read.y = (float)(placement[4] * x + placement[5] * y + placement[6] * z + placement[7]);
                        read.z = (float)(placement[8] * x + placement[9] * y + placement[10] * z + placement[11]);
                        // Particle k spawns at (k, 0, 0); Sparks are drawn at x + 100, Embers rotated a quarter turn
                        // about Z at x - 100; the Ribbon renderer lifts both by 50 in y.
                        var k = (double)read.id;
                        var expected = name == "Sparks" ? (100 + k, 50d, 0d) : (-100d, 50 + k, 0d);
                        Require(Near(read.x, expected.Item1) && Near(read.y, expected.Item2) && Near(read.z, expected.Item3),
                            $"{name}: particle {read.id} is placed in effect world at {expected}, not ({read.x}, {read.y}, {read.z}).");
                        snapshots[index] = read;
                    }
                    var centres = Chain(library, snapshots);
                    Require(centres.Count == 2 && snapshots.All(point => centres.Any(c => Near(c.X, point.x) && Near(c.Y, point.y) && Near(c.Z, point.z))),
                        $"{name}: the Chain is built where the particles are drawn.");
                    seen.Add(name);
                }
                Require(seen.SetEquals(["Sparks", "Embers"]), "Both producers are drawn.");
            }
            finally { Check(release(host)); }
        }
        finally { NativeLibrary.Free(library); }

        // Unconnected Ribbon renderer Matrix: no own rows (identity); the producer rows remain.
        using (var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Merged(ownMatrix: false))).RootRenderConfiguration))
            Require(scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon")
                    .All(node => node.GetProperty("drawMatrixRowNodeIds").ValueKind == JsonValueKind.Null &&
                        node.GetProperty("sourceDrawMatrixRowNodeIds").GetArrayLength() == 4),
                "Without its own Draw Matrix a Ribbon renderer places particles by their producer's only.");

        // GPU: the topology draw names the Ribbon renderer's own rows when connected.
        var chain = Node(TopologyLayer.ChainKind);
        var gpu = TopologyLayerTests.GpuParticles(chain);
        Require(TopologyLayerTests.GpuTopologyDraws(gpu, out _).EnumerateArray().Single().TryGetProperty("drawMatrixRowNodeIds", out _) == false,
            "An unconnected GPU Ribbon renderer Matrix is identity (no rows).");
        // A Direct Ribbon Renderer of the GPU topology takes the Direct Draw's Draw Matrix as its own.
        var gpuSystem = gpu.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
        var draw = Node(RibbonRendererSchema.CpuKind, Text("assetPath", "/Game/T_Ribbon"), Text(TopologyLayer.DrawParameter, "Wake"),
            Text(RendererBounds.ModeParameterId, RendererBounds.Fixed));
        gpu = gpu with { Nodes = [.. gpu.Nodes.Select(node => node.Id != gpuSystem.Id ? node : node with
            { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Where(item => !RibbonRendererSchema.Is(item.Kind)).ToArray() } }), draw] };
        var lift = Node("Transform", Parameter("position", "vector3", new[] { 0d, 50, 0 }));
        gpu = gpu with { Nodes = [.. gpu.Nodes, lift], Connections = [.. gpu.Connections, new(lift.Id, draw.Id, "drawMatrix", "value")] };
        Require(TopologyLayerTests.GpuTopologyDraws(gpu, out _).EnumerateArray().Single().GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4,
            "A connected GPU Ribbon renderer Matrix reaches the program (applied on top of the system's).");
        // A Ribbon renderer wired straight to a Point List: a connected Draw Matrix places it through the default
        // Render Graph (world position = Draw Matrix x point); unconnected, no Render Graph and no rows.
        foreach (var connected in new[] { false, true })
        {
            var list = Node("RibbonPointList");
            var plain = Node(RibbonRendererSchema.CpuKind, Parameter("assetPath", "string", "/Game/FX/T_Ribbon.T_Ribbon"));
            var move = Node("Transform", Parameter("position", "vector3", new[] { 0d, 50, 0 }));
            var plainGraph = new GraphSnapshot([list, plain, move],
                [new(list.Id, plain.Id, "points", null), .. connected ? new GraphConnectionSnapshot[] { new(move.Id, plain.Id, "drawMatrix", "value") } : []]);
            using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(plainGraph)).RootRenderConfiguration);
            var ribbon = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon");
            Require(connected
                    ? ribbon.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4 && ribbon.GetProperty("renderGraph").GetString()!.Length > 0
                    : ribbon.GetProperty("drawMatrixRowNodeIds").ValueKind == JsonValueKind.Null && ribbon.GetProperty("renderGraph").ValueKind == JsonValueKind.Null,
                $"A Point List Ribbon renderer follows its Draw Matrix only when connected ({connected}).");
        }
        Console.WriteLine("Topology Draw Matrix: merged producers in effect world, own Draw Matrix on top, GPU rows passed.");
    }

    // Sparks (x + 100) and Embers (quarter turn about Z, then x - 100) chained and merged into one Ribbon renderer,
    // lifted by its own Draw Matrix (0, 50, 0) when ownMatrix.
    private static GraphSnapshot Merged(bool ownMatrix)
    {
        GraphNodeSnapshot Producer(string name) => WorldFieldTests.System(name, (spawn, output, nodes, edges) =>
        {
            var id = Node("CpuParticleId");
            var compose = Node("ScalarToVector3");
            var mask = Node("MultiplyVector3", Parameter("b", "vector3", new[] { 1d, 0, 0 }));
            nodes.AddRange([id, compose, mask]);
            edges.AddRange([new(id.Id, compose.Id, "a", "value"), new(compose.Id, mask.Id, "a"), new(mask.Id, output.Id, "position")]);
        }, (_, _, _, _) => { }, burst: 2) is var system
            ? system with { Parameters = [.. (system.Parameters ?? []).Where(p => p.Id != TopologyLayer.ProducerParameter), Text(TopologyLayer.ProducerParameter, name)] }
            : throw new InvalidOperationException();
        var sparks = Producer("Sparks");
        var embers = Producer("Embers");
        var sparksDraw = Node("Transform", Parameter("position", "vector3", new[] { 100d, 0, 0 }));
        var embersDraw = Node("Transform", Parameter("position", "vector3", new[] { -100d, 0, 0 }),
            Parameter("rotation", "vector3", new[] { 0d, 0, 90 }));
        var ribbon = Node(RibbonRendererCompiler.CpuTypeId, Text("assetPath", "/Game/T_Ribbon"), Text(TopologyLayer.DrawParameter, "Wake"));
        var a = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, "Sparks"));
        var b = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, "Embers"));
        var chainA = Node(TopologyLayer.ChainKind);
        var chainB = Node(TopologyLayer.ChainKind);
        var merge = Node(TopologyLayer.MergeKind);
        var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Wake"));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        var topology = new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
            ChildGraph: new GraphSnapshot([a, b, chainA, chainB, merge, output],
            [
                new(a.Id, chainA.Id, TopologyLayer.DrawPort), new(b.Id, chainB.Id, TopologyLayer.DrawPort),
                new(chainA.Id, merge.Id, "a"), new(chainB.Id, merge.Id, "b"), new(merge.Id, output.Id, TopologyLayer.DrawPort)
            ]));
        List<GraphNodeSnapshot> nodes = [sparks, embers, sparksDraw, embersDraw, ribbon, topology];
        List<GraphConnectionSnapshot> edges = [new(sparksDraw.Id, sparks.Id, "drawMatrix", "value"), new(embersDraw.Id, embers.Id, "drawMatrix", "value")];
        if (ownMatrix)
        {
            var lift = Node("Transform", Parameter("position", "vector3", new[] { 0d, 50, 0 }));
            nodes.Add(lift);
            edges.Add(new(lift.Id, ribbon.Id, "drawMatrix", "value"));
        }
        return new GraphSnapshot(nodes, edges);
    }

    private static double[] Multiply(double[] a, double[] b)
    {
        var result = new double[16];
        for (var row = 0; row < 4; ++row)
            for (var column = 0; column < 4; ++column)
                for (var k = 0; k < 4; ++k) result[row * 4 + column] += a[row * 4 + k] * b[k * 4 + column];
        return result;
    }

    // The centres of the Chain's strip points the native topology builds from these snapshots.
    private static List<(double X, double Y, double Z)> Chain(nint library, Snapshot[] snapshots)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var desc = new Desc { rule = 0, maxParticles = 64, tailWidth = 1, tailAlpha = 1, subdivisions = 1 };
        Require(Export<CreateTopology>("libera_ribbon_topology_create")(ref desc, out var topology) == 0, "A Chain topology is created.");
        var vertices = Marshal.AllocHGlobal(64 * 64);
        var indices = Marshal.AllocHGlobal(64 * 4);
        try
        {
            Require(Export<UpdateTopology>("libera_ribbon_topology_update")(topology, 0, snapshots, (uint)snapshots.Length) == 0, "The Chain runs.");
            var options = new Options { upZ = 1, repeatLength = 1 };
            Require(Export<Generate>("libera_ribbon_topology_generate")(topology, ref options, 0, .2f, [1, 1, 1, 1], vertices, 64, indices, 64, out var counts) == 0,
                "The Chain strips are generated.");
            var vertexCount = (int)(counts & 0xffffffff);
            var stride = Marshal.SizeOf<Vertex>();
            var output = new List<(double, double, double)>();
            for (var index = 0; index + 1 < vertexCount; index += 2)
            {
                var first = Marshal.PtrToStructure<Vertex>(vertices + index * stride);
                var second = Marshal.PtrToStructure<Vertex>(vertices + (index + 1) * stride);
                output.Add(((first.x + second.x) * .5, (first.y + second.y) * .5, (first.z + second.z) * .5));
            }
            return output;
        }
        finally
        {
            Marshal.FreeHGlobal(vertices);
            Marshal.FreeHGlobal(indices);
            Export<DestroyTopology>("libera_ribbon_topology_destroy")(topology);
        }
    }

    private static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-3;
    private static GraphNodeSnapshot Node(string typeName, params NodeParameterSnapshot[] parameters)
    {
        var definition = Guid.TryParse(typeName, out var typeId)
            ? GraphNodeDefinition.All.Single(item => item.TypeId == typeId)
            : GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        return Node(definition.Kind, parameters);
    }
    private static GraphNodeSnapshot Node(GraphNodeKind kind, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
        return RibbonRendererSchema.Is(kind) ? node with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(node) } : node;
    }
    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native topology Draw Matrix operation failed: " + result);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Value { public double X, Y, Z, W; public uint ComponentCount, Reserved; }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Snapshot { public ulong id; public float x, y, z, r, g, b, a, width, height, reserved; }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    private struct Vertex { public float x, y, z, u, v, r, g, b, a; }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Desc
    {
        public uint rule, trailPoints;
        public double maxAge;
        public float maxSegment;
        public uint maxParticles;
        public float tailWidth, tailAlpha, minDistance;
        public uint subdivisions;
        public float centerX, centerY, centerZ, radius;
        public uint maxNeighbors;
        public float maxDistance;
        public uint metric, falloff, aggregate, passes;
        public float blendWeight;
        public uint includeSelf;
        public float filterLength;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Options
    {
        public uint facing, uvMode;
        public float upX, upY, upZ, cameraX, cameraY, cameraZ, repeatLength;
        public float headLength, tailLength, headRatio, tailRatio, headU, tailU;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, out Snapshot output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootValue(ulong host, byte[] id, out Value value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateTopology(ref Desc desc, out IntPtr topology);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int UpdateTopology(IntPtr topology, double time, Snapshot[] particles, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Generate(IntPtr topology, ref Options options, uint mode,
        float width, float[] tint, IntPtr vertices, uint vertexCapacity, IntPtr indices, uint indexCapacity, out ulong counts);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void DestroyTopology(IntPtr topology);
}
