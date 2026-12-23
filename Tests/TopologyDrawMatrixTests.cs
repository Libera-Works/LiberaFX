using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #92: particle topologies are built in effect world. Two CPU producers with different Draw Matrices meet in one Merge,
// drawn by a Direct Draw's Ribbon card. #286: one Draw Matrix per point, the drawer's: the card names only its own Draw
// Matrix rows (drawMatrixRowNodeIds), never the producers' (sourceDrawMatrixRowNodeIds), so the producers' simulation
// positions are placed by the Direct Draw's matrix once and the Chain built from them lies there. GPU topology draws of
// a Direct Draw's card are marked direct: the program builds them with the card's matrix alone.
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
                    Require(ribbon.GetProperty("sourceDrawMatrixRowNodeIds").ValueKind == JsonValueKind.Null &&
                            ribbon.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4,
                        $"{name}: the Direct Draw's card names its own Draw Matrix rows and not its producer's.");
                    var placement = Matrix(ribbon.GetProperty("drawMatrixRowNodeIds"));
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
                        // Particle k spawns at (k, 0, 0) in its producer's simulation space; the producers' own Draw
                        // Matrices (x + 100, a quarter turn at x - 100) place their sprites only. The Direct Draw lifts
                        // both by 50 in y, once.
                        var k = (double)read.id;
                        var expected = (k, 50d, 0d);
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

        // Unconnected Direct Draw Matrix: no rows at all (identity); the producers' Draw Matrices still do not apply.
        using (var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Merged(ownMatrix: false))).RootRenderConfiguration))
            Require(scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon")
                    .All(node => node.GetProperty("drawMatrixRowNodeIds").ValueKind == JsonValueKind.Null &&
                        node.GetProperty("sourceDrawMatrixRowNodeIds").ValueKind == JsonValueKind.Null),
                "Without a Draw Matrix a Direct Draw's card draws its producers' simulation positions (one Draw Matrix per point).");

        // GPU: the topology draw names the Ribbon renderer's own rows when connected.
        var chain = Node(TopologyLayer.ChainKind);
        var gpu = TopologyLayerTests.GpuParticles(chain);
        Require(TopologyLayerTests.GpuTopologyDraws(gpu, out _).EnumerateArray().Single().TryGetProperty("drawMatrixRowNodeIds", out _) == false,
            "An unconnected GPU Ribbon renderer Matrix is identity (no rows).");
        // A Direct Ribbon Renderer of the GPU topology takes the Direct Draw's Draw Matrix as its own.
        var gpuSystem = gpu.Nodes.First(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
        var draw = Node(RibbonRendererSchema.CpuKind, Text(TopologyLayer.DrawParameter, "Wake"),
            Text(RendererBounds.ModeParameterId, RendererBounds.Fixed));
        gpu = gpu with { Nodes = [.. gpu.Nodes.Select(node => node.Id != gpuSystem.Id ? node : node with
            { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Where(item => !RibbonRendererSchema.Is(item.Kind)).ToArray() } }), draw] };
        var lift = Node("Transform", Parameter("position", "vector3", new[] { 0d, 50, 0 }));
        gpu = gpu with { Nodes = [.. gpu.Nodes, lift], Connections = [.. gpu.Connections, new(lift.Id, draw.Id, "drawMatrix", "value")] };
        var gpuDraw = TopologyLayerTests.GpuTopologyDraws(gpu, out _).EnumerateArray().Single();
        Require(gpuDraw.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4 && gpuDraw.GetProperty("direct").GetBoolean(),
            "A Direct Draw's GPU card reaches the program with its own rows, built with them alone (direct).");
        // A Ribbon renderer wired straight to a Point List: a connected Draw Matrix places it through the default
        // Render Graph (world position = Draw Matrix x point); unconnected, no Render Graph and no rows.
        foreach (var connected in new[] { false, true })
        {
            var list = Node("RibbonPointList");
            var plain = Node(RibbonRendererSchema.CpuKind);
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
        // Samples: a Direct Draw that draws only ◆ topologies of particles emitted from the owner gets no Owner Matrix
        // (their points are already in the world); one of a Point Set is placed by it.
        static IEnumerable<GraphSnapshot> Scopes(GraphSnapshot graph) =>
            graph.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => Scopes(node.ChildGraph!)).Prepend(graph);
        static bool[] OwnerOnDirect(string sample) => Scopes(LiberaFx.Services.Samples.ParticleSamples.Create(sample))
            .SelectMany(scope => scope.Nodes.Where(node => DirectDrawSchema.IsNode(node.Kind) &&
                    node.ChildGraph?.Nodes.Any(card => RibbonRendererSchema.Is(card.Kind)) == true)
                .Select(draw => scope.Connections.Any(edge => edge.TargetNodeId == draw.Id && edge.TargetPortId == "drawMatrix")))
            .ToArray();
        Require(OwnerOnDirect("CpuTopologyRibbons") is { Length: > 0 } particles && particles.All(wired => !wired),
            "CpuTopologyRibbons: Direct Draws of particle ◆ topologies keep their Draw Matrix unconnected.");
        InGroup();
        Require(OwnerOnDirect(LiberaFx.Services.Samples.ParticleSamples.PointSetRingsName) is { Length: > 0 } rings && rings.All(wired => wired),
            "DirectPointSetRings: Direct Draws of a Point Set ◆ keep their Draw Matrix.");
        Console.WriteLine("Topology Draw Matrix: one Draw Matrix per point (the Direct Draw's), CPU and GPU, passed.");
    }

    // The same Direct Draws in a Spawnable Group: their unconnected Draw Matrix is the identity there too, not the world
    // origin as seen from the effect's own (T(-O)), as their points are already in effect world.
    private static void InGroup()
    {
        var sample = LiberaFx.Services.Samples.ParticleSamples.Create("CpuTopologyRibbons");
        var inside = sample.Nodes.Where(node => !GraphLayers.IsLayer(node.Kind) && node.Kind.Value != "Comment").ToArray();
        var ids = inside.Select(node => node.Id).ToHashSet();
        var start = Node("OnStart");
        var group = Node("SpawnableGroup") with { ChildGraph = new(inside, sample.Connections.Where(edge => ids.Contains(edge.SourceNodeId) && ids.Contains(edge.TargetNodeId)).ToArray()) };
        var package = SpawnableGroupPackage.Compile(new([start, group, .. sample.Nodes.Where(node => GraphLayers.IsLayer(node.Kind))], [new(start.Id, group.Id, "spawn", "then")]));
        using var scene = JsonDocument.Parse(package.Templates.Single().RenderConfiguration);
        var ribbons = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(node => node.TryGetProperty("kind", out var kind) && kind.GetString() == "ribbon").ToArray();
        Require(ribbons.Length >= 5, $"CpuTopologyRibbons in a Spawnable Group draws its ribbons ({ribbons.Length}).");
        Require(ribbons.All(ribbon => ribbon.GetProperty("drawMatrixRowNodeIds").ValueKind == JsonValueKind.Null),
            "In a Spawnable Group too, a Direct Draw of a particle ◆ topology without a Draw Matrix has none (identity).");
    }

    // Sparks (x + 100) and Embers (quarter turn about Z, then x - 100) chained and merged into one Ribbon renderer,
    // lifted by its own Draw Matrix (0, 50, 0) when ownMatrix.
    internal static GraphSnapshot Merged(bool ownMatrix)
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
        var ribbon = Node(RibbonRendererCompiler.CpuTypeId, Text(TopologyLayer.DrawParameter, "Wake"));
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
        public float filterLength, maxLength;
        public uint closed; // #183 Point Order
        public uint curve, loop; // #409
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
