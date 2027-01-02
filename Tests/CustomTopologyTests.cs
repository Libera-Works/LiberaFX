using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// custom-topology-plan: a Custom Topology's rule graph runs once per point on the
// Topology VM (the Render Graph evaluator) and links each point to another one.
public static partial class TopologyLayerTests
{
    public static void RunCustom()
    {
        VerifyCustomAuthoring();
        VerifyCustomRoute();
        VerifyCustomRuntime();
        VerifyCustomGpu();
        Console.WriteLine("Custom Topology: default rule graph, placement, route, payload, native Topology VM and GPU program passed.");
    }

    private static GraphNodeSnapshot Custom(GraphSnapshot? rule = null)
    {
        var definition = GraphNodeDefinition.Find(TopologyLayer.CustomKind)!;
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            ChildGraph: rule ?? RenderGraphSchema.CreateDefault(definition.Kind));
    }

    private static void VerifyCustomAuthoring()
    {
        var custom = Custom();
        RenderGraphSchema.Validate(custom);
        Require(custom.ChildGraph!.Nodes.Any(node => node.Kind.Value == CustomTopologyCompilation.PointKind) &&
                custom.ChildGraph.Nodes.Any(node => node.Kind.Value == CustomTopologyCompilation.BirthOffsetKind),
            "A new Custom Topology links each point to the previous one.");
        var point = GraphNodeDefinition.Find(new GraphNodeKind(CustomTopologyCompilation.PointKind))!.Kind;
        var view = GraphNodeDefinition.Find(new GraphNodeKind(RenderGraphSchema.ViewKind))!.Kind;
        Require(RenderGraphSchema.PlacementError(point, NodePlace.Effect) is not null, "Topology Point is not placed outside a Custom Topology.");
        Require(RenderGraphSchema.PlacementError(point, NodePlace.CpuRender) is not null, "Topology Point is not placed in a renderer's Render Graph.");
        Require(RenderGraphSchema.PlacementError(point, NodePlace.CustomTopology) is null, "Topology Point is placed in a Custom Topology.");
        Require(RenderGraphSchema.PlacementError(view, NodePlace.CustomTopology) is not null, "Render View is not placed in a Custom Topology.");
        Require(RenderGraphSchema.PlacementError(GraphNodeKind.Add, NodePlace.CustomTopology) is null, "Math nodes are placed in a Custom Topology.");

        // In the editor: a Custom Topology added to a particle's Topology Graph opens as a node canvas.
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(Particles(Node(TopologyLayer.ChainKind)));
        Require(graph.EnterLayer(GraphLayer.Topology), "The World Topology opens.");
        var node = graph.CreateNode(TopologyLayer.CustomKind, 0, 0);
        Require(graph.IsLayerFlow, "The Topology Graph is a flow view.");
        Require(graph.EnterGraph(node) && !graph.IsLayerFlow && graph.IsEffectLayer, "A Custom Topology's rule graph is a node canvas.");
        Require(graph.Nodes.Any(item => item.Definition.Kind.Value == CustomTopologyCompilation.PointKind), "Its default rule graph is shown.");
    }

    private static void VerifyCustomRoute()
    {
        var topology = RibbonNode(Particles(Custom())).GetProperty("ribbon").GetProperty("topology");
        var program = Convert.FromBase64String(topology.GetProperty("program").GetString()!);
        Require(topology.GetProperty("rule").GetString() == "custom" && BitConverter.ToUInt32(program, 0) == CustomTopologyCompilation.Magic,
            "The Custom Topology rule graph reaches the engine as an LFTP program.");
        var chain = RibbonNode(Particles(Node(TopologyLayer.ChainKind))).GetProperty("ribbon").GetProperty("topology");
        Require(chain.GetProperty("program").GetString() == "", "Built-in rules carry no program.");
    }

    // GPU particles: the rule graph travels as a Render-stage register packet with its input table.
    private static void VerifyCustomGpu()
    {
        var draw = GpuTopologyDraws(GpuParticles(Custom(NearestRule(2.5, "older"))), out _).EnumerateArray().Single();
        var custom = draw.GetProperty("custom");
        var packet = Convert.FromBase64String(custom.GetProperty("packet").GetString()!);
        var inputs = custom.GetProperty("inputs").EnumerateArray().Select(item => item.GetDouble()).ToArray();
        Require(draw.GetProperty("rule").GetString() == "custom" && packet.Length >= 64 && packet[0] == 'L' && packet[3] == 'K' &&
                BitConverter.ToUInt32(packet, 20) == 2 && custom.GetProperty("stride").GetInt32() >= 6 &&
                inputs.SequenceEqual([2.0, 1.0, 2.5, 0.0]),
            "A GPU Custom Topology carries its rule graph packet and the Nearest Point input.");
        var outputs = new[] { "linkTo", "width", "color" }.Select(id => custom.GetProperty(id).GetInt32()).ToArray();
        Require(outputs.Distinct().Count() == 3 && outputs.All(offset => offset + 1 <= custom.GetProperty("stride").GetInt32()),
            "Link To, Width and Color have their own output offsets.");
        var defaults = GpuTopologyDraws(GpuParticles(Custom()), out _).EnumerateArray().Single().GetProperty("custom");
        Require(defaults.GetProperty("inputs").EnumerateArray().Select(item => item.GetDouble()).SequenceEqual([4.0, 0.0, -1.0, 0.0]),
            "The default rule reads the previous point by birth offset.");
        // #98: a GPU particle has its age in its record, so the rule reads it without an input of its own.
        foreach (var port in new[] { "age", "life", "normalizedAge" })
            Require(GpuTopologyDraws(GpuParticles(Custom(AgeRule(port))), out _).EnumerateArray().Single().GetProperty("custom").GetProperty("inputs").GetArrayLength() == 0,
                $"A GPU Custom Topology reads the {port} of its point.");
        Reject(() => EffectBinary.Compile(GpuParticles(Custom(), capacity: TopologyLayer.GpuNeighbourMaxCapacity + 1)),
            $"capacity of up to {TopologyLayer.GpuNeighbourMaxCapacity}");
    }

    // Rule graph: Nearest Point (radius, Pick) → Link To.
    private static GraphSnapshot NearestRule(double radius, string direction)
    {
        GraphNodeSnapshot Make(string kind, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        var nearest = Make(CustomTopologyCompilation.NearestKind, new NodeParameterSnapshot("radius", "float", JsonSerializer.SerializeToElement(radius)),
            new NodeParameterSnapshot("direction", "string", JsonSerializer.SerializeToElement(direction)));
        var output = Make(RenderGraphSchema.OutputKind, new NodeParameterSnapshot(RenderGraphSchema.RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(GraphNodeDefinition.Find(TopologyLayer.CustomKind)!.TypeId.ToString("D"))));
        return new GraphSnapshot([nearest, output], [new(nearest.Id, output.Id, "linkTo", "point")]);
    }

    // Rule graph: Time, or the curve y = x without a wire → Link To.
    private static GraphSnapshot TimeRule(bool curve)
    {
        var rule = NearestRule(1, "any");
        var definition = GraphNodeDefinition.Find(curve ? GraphNodeKind.FloatFCurve : GraphNodeKind.Time)!;
        var source = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Curve: curve ? new([new(Guid.NewGuid(), 0, 0, 0, 0, CurveInterpolation.Linear), new(Guid.NewGuid(), 100, 100, 0, 0, CurveInterpolation.Linear)]) : null);
        var output = rule.Nodes[1];
        return new([source, output], [new(source.Id, output.Id, "linkTo", definition.OutputPorts?.FirstOrDefault()?.Id)]);
    }

    // #98 Rule graph: a value of the point itself → Link To.
    private static GraphSnapshot AgeRule(string port)
    {
        var output = NearestRule(1, "any").Nodes[1];
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(CustomTopologyCompilation.PointKind))!;
        var point = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
        return new([point, output], [new(point.Id, output.Id, "linkTo", port)]);
    }

    // Rule graph: Random Float 0 to 3 with Sample Index 9 → Link To.
    private static GraphSnapshot RandomRule()
    {
        var output = NearestRule(1, "any").Nodes[1];
        var random = SystemSeedTests.Node("RandomFloat", SystemSeedTests.Number("sampleIndex", 9), SystemSeedTests.Number("max", 3));
        return new([random, output], [new(random.Id, output.Id, "linkTo", "value")]);
    }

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
        public uint joinGroup; // #524
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Snapshot
    {
        public ulong id;
        public float x, y, z, r, g, b, a, width, height, random; // LiberaCpuParticleSnapshot (48 bytes)
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Options
    {
        public uint facing, uvMode;
        public float upX, upY, upZ, cameraX, cameraY, cameraZ, repeatLength;
        public float headLength, tailLength, headRatio, tailRatio, headU, tailU;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(ref Desc desc, out IntPtr topology);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProgram(IntPtr topology, byte[] bytes, uint size);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Update(IntPtr topology, double time, Snapshot[] particles, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Generate(IntPtr topology, ref Options options, uint mode,
        float width, float[] tint, IntPtr vertices, uint vertexCapacity, IntPtr indices, uint indexCapacity, out ulong counts);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(IntPtr topology);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate uint ReadsTiming(IntPtr topology);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetTiming(IntPtr topology, double[] ageAndLife, uint count);

    private static void VerifyCustomRuntime()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_ribbon_topology_create");
        var setProgram = Export<SetProgram>("libera_ribbon_topology_set_program");
        var update = Export<Update>("libera_ribbon_topology_update");
        var generate = Export<Generate>("libera_ribbon_topology_generate");
        var destroy = Export<Destroy>("libera_ribbon_topology_destroy");
        var readsTiming = Export<ReadsTiming>("libera_ribbon_topology_reads_timing");
        var setTiming = Export<SetTiming>("libera_ribbon_topology_set_timing");
        // Four points on a line, one unit apart, born in order.
        var points = Enumerable.Range(0, 4).Select(index => new Snapshot
            { id = (ulong)(index + 1), x = index, r = 1, g = 1, b = 1, a = 1, width = 0.1f, height = 0.1f }).ToArray();
        // Segments drawn: each 2-point strip is 4 vertices.
        int Segments(GraphSnapshot? rule, double time = 0, double[]? ageAndLife = null)
        {
            var desc = new Desc { rule = 7, maxParticles = 64, tailWidth = 1, tailAlpha = 1, subdivisions = 1 };
            Require(create(ref desc, out var handle) == 0, "A custom topology is created.");
            try
            {
                Require(update(handle, 0, points, (uint)points.Length) == 7, "A custom topology needs its program first.");
                var program = CustomTopologyCompilation.Compile(Custom(rule));
                Require(setProgram(handle, program, (uint)program.Length) == 0, "The rule graph program loads.");
                Require(readsTiming(handle) == (ageAndLife is null ? 0u : 1u), "The topology tells whether its rule reads ages.");
                Require(ageAndLife is null ? setTiming(handle, new double[8], 4) != 0 : update(handle, time, points, 4) != 0 && setTiming(handle, ageAndLife, 4) == 0,
                    "Ages are needed when the rule reads them, and refused when it does not.");
                Require(update(handle, time, points, (uint)points.Length) == 0, "The Topology VM runs the rule graph.");
                var options = new Options { facing = 0, uvMode = 0, upY = 1, repeatLength = 1 };
                var result = generate(handle, ref options, 0, 1, [1, 1, 1, 1], IntPtr.Zero, 0, IntPtr.Zero, 0, out var counts);
                var vertices = (uint)(counts & 0xffffffff);
                Require(result is 0 or 4 && vertices % 4 == 0, "The segments are generated.");
                return (int)(vertices / 4);
            }
            finally { destroy(handle); }
        }
        Require(Segments(null) == 3, "The default rule (previous point) links 4 points with 3 segments.");
        Require(Segments(NearestRule(1.5, "any")) == 3, "Nearest Point links neighbours once per pair.");
        Require(Segments(NearestRule(0.5, "any")) == 0, "Nothing is linked when no point is within the radius.");
        Require(Segments(NearestRule(1.5, "younger")) == 3, "Nearest younger point: 0→1, 1→2, 2→3.");
        // #389: Time and an F-Curve without a wire follow the time of the update: every point links to point 0, then to a point that is not there.
        foreach (var curve in new[] { false, true })
            Require(Segments(TimeRule(curve)) == 3 && Segments(TimeRule(curve), 100) == 0,
                $"{(curve ? "An F-Curve without a wire" : "Time")} in a Custom Topology follows the effect's time.");
        // #98: each point has its own age and life, also when the particles come in another order than they were born in.
        Require(Segments(AgeRule("age"), 0, [1, 9, 2, 9, 3, 9, 3, 9]) == 3, "0 to 1, 1 to 2, 2 to 3, and 3 to itself.");
        Require(Segments(AgeRule("life"), 0, [1, 3, 2, 3, 3, 3, 3, 3]) == 3, "All but the last to 3.");
        Require(Segments(AgeRule("normalizedAge"), 0, [0, 4, 2, 2, 0, 4, 4, 4]) == 2, "1 is itself; 2 and 3 to 0 and 1.");
        Array.Reverse(points);
        Require(Segments(AgeRule("age"), 0, [3, 9, 3, 9, 3, 9, 0, 9]) == 2, "The last of the array was born first: 0 and 3 are themselves, 1 and 2 to 3.");
        Array.Reverse(points);
        // #416: a Random node has the Seed of its point. Without one, all would pick the same point.
        var picked = points.Select((_, index) =>
        {
            points[index].random = (index * 5 + 1) / 32f;
            var unit = CoreValues.RandomUnit((uint)(points[index].random * (1 << 24)), 9);
            return (From: index, To: (int)Math.Round(3 * unit, MidpointRounding.AwayFromZero));
        }).ToArray();
        Require(picked.Select(pair => pair.To).Distinct().Count() > 1, "The numbers of this test tell the points apart.");
        var pairs = picked.Where(pair => pair.From != pair.To).Select(pair => (Math.Min(pair.From, pair.To), Math.Max(pair.From, pair.To))).Distinct().Count();
        Require(Segments(RandomRule()) == pairs, $"Each point links to the point that its own Seed picks: {pairs} segments.");
        var bad = new Desc { rule = 7, maxParticles = 64, tailWidth = 1, tailAlpha = 1, subdivisions = 1 };
        Require(create(ref bad, out var other) == 0, "A second custom topology is created.");
        Require(setProgram(other, [1, 2, 3, 4], 4) != 0, "An invalid program is rejected.");
        destroy(other);
    }
}
