using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #193 Constrain Points (docs/design/constraint-domain.md §4): the Constraint domain on a Point Set, no particles. The
// DirectRubberBand sample compiles (the card's links are hidden Topology Points sets over Band; InvMass is read from the
// Point Attributes column), the card refuses what it cannot do, and on the native runtime the ring hangs from its pins:
// the pinned ends stay put, the free rim sags under gravity and comes to rest, and the Direct Ribbon draws it.
internal static class ConstrainPointsTests
{
    public static void Run()
    {
        var graph = ParticleSamples.Create(ParticleSamples.RubberBandName);
        GraphValidator.ValidateDocument(graph);
        Require(!graph.Nodes.Any(node => node.Kind.Value is "CpuParticle" or "GpuParticle"), "DirectRubberBand has no particle system.");
        var table = PointSetTable.Extract(graph);
        var band = table.Find(ParticleSamples.RubberBandSet) ?? throw new InvalidOperationException("No Band Point Set.");
        var index = table.IndexOf(ParticleSamples.RubberBandSet);
        var links = table.Sets.Select((set, at) => (set, at)).Where(item => item.set.Name == CpuParticleCompilation.ConstraintPointSetName(ParticleSamples.RubberBandTopology, 0)).ToArray();
        Require(band.Constraint is { StretchCount: 1, BendCount: 0, InvMassColumn: 0, RestScaleColumn: -1, TensionColumn: -1 } constraint &&
                links.Length == 1 && constraint.StretchFirst == links[0].at && links[0].set.TopologyRoute?.PointSet == index,
            "Band is constrained by ◆ Band (one hidden link set over Band) and reads InvMass: " + band.Constraint);

        // The card refuses what it cannot do.
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("stretchTopology", "string", ""))), "needs its links");
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("stretchTopology", "string", "Nothing here"))), "there is no topology");
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("bendTopology", "string", ParticleSamples.RubberBandTopology))), "both Stretch and Bend");
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("damping", "float", 2d))), "Damping must be from 0 to 1");
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("breakStretch", "float", .5d))), "Break Stretch is 0");
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("collideFriction", "float", 2d))), "Collide friction must be from 0 to 1");
        Expect(() => PointSetTable.Extract(WithShapes(graph, 1, ("normal", "vector3", new double[3]))), "Normal must not be zero");
        Expect(() => PointSetTable.Extract(WithShapes(graph, 9)), "a Constraint has at most 8 shapes");
        Require(PointSetTable.Extract(WithShapes(graph, 8)).Sets[index].Constraint!.Shapes.Count == 8, "Eight shapes are read.");
        Expect(() => PointSetTable.Extract(WithConstrain(graph, ("iterations", "int", 0))), "Iterations must be a whole number");

        // A floor under the band: its free rim, which sags past -0.15, lies on it.
        var floored = new List<double>();
        Frames(SpawnableGroupPackage.Compile(WithShapes(graph, 1, ("offset", "float", -.1d))), 240, (_, vertices, counts) =>
            floored.Add(Enumerable.Range(0, (int)counts.Vertices).Min(vertex => Marshal.PtrToStructure<float>(vertices + vertex * 36 + 4))));
        Console.WriteLine($"Band over a floor, lowest: {floored[^1]:0.###}");
        Require(floored[^1] is > -.16 and < -.08, $"The band lies on the Plane shape ({floored[^1]:0.###}).");

        // #461 the same floor by the Matrix pin of its shape.
        var below = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", new[] { 0, -.1, 0 }));
        var wired = WithShapes(graph, 1);
        wired = wired with
        {
            Nodes = wired.Nodes.Select(node => node.Kind != GraphLayers.AttributeKind ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = [.. node.ChildGraph.Nodes, below],
                    Connections = [.. node.ChildGraph.Connections, new(below.Id, node.ChildGraph.Nodes.Single(card => card.Kind.Value == PointSetConstraintCompilation.ShapeKind).Id, "matrix", "value")]
                }
            }).ToArray()
        };
        GraphValidator.ValidateDocument(wired);
        GraphValidator.ValidateDocument(wired with
        {
            Nodes = wired.Nodes.Select(node => node.Kind != GraphLayers.AttributeKind ? node : node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, FinishFixtures.Node("OwnerMatrix")] } }).ToArray()
        });
        var lowest = double.MaxValue;
        Frames(SpawnableGroupPackage.Compile(wired), 240, (_, vertices, counts) =>
            lowest = Enumerable.Range(0, (int)counts.Vertices).Min(vertex => Marshal.PtrToStructure<float>(vertices + vertex * 36 + 4)));
        Require(Math.Abs(lowest - floored[^1]) < 1e-4, $"The Matrix pin places the shape of a Point Set ({lowest:0.###}, {floored[^1]:0.###}).");

        PushedByAFluid(graph);
        BrokenLinks(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Draw(package);
        Require(!RenderText(package).Contains("\"tear\""), "A band that cannot break is written as before.");
        // §11.1 choice 3: the ribbon tears where the Constraint broke a link: fewer segments, the rest still drawn.
        var snapping = SpawnableGroupPackage.Compile(WithConstrain(graph, ("breakStretch", "float", 1.02d)));
        Require(RenderText(snapping).Contains("\"tear\":1"), "The band's ribbon reads its broken links.");
        Tear(snapping);
        Console.WriteLine("Constrain Points: the rubber band compiles, refuses bad settings and hangs from its pins.");
    }

    // Event Points of the band's broken links (§11.1) name the Point Set; the editor offers it for that value only.
    // #455: a fluid of the effect is a Field like any other: its flow pushes the points, here up, against gravity.
    private static void PushedByAFluid(GraphSnapshot graph)
    {
        var fluid = GraphNodeDefinition.Find(GpuParticleEditorService.FluidKind)!;
        var breeze = new GraphNodeSnapshot(Guid.NewGuid(), fluid.Kind, "Breeze", 0, 0, fluid.PortType, fluid.PortCategory,
            Parameters: [new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(new GpuEditorState { Fluid2D = new Fluid2DSettings() }, GpuParticleEditorService.Json))]);
        graph = GraphLayers.EnsureLocalField(WithConstrain(graph, ("field", "string", "Breeze"), ("fieldStrength", "float", 2d)), out var layer);
        graph = graph with { AutoDestroyWhenIdle = false, Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new GraphSnapshot([breeze], []) } : node)] };
        var package = SpawnableGroupPackage.Compile(graph);
        using (var gpu = JsonDocument.Parse(package.RootGpuPrograms))
            Require(gpu.RootElement.GetProperty("fluidPrograms")[0].TryGetProperty("fieldGrid", out _), "A fluid that only Constrain Points reads makes its grid.");
        double Rim(float up)
        {
            var highest = 0d;
            var readers = 0u;
            Action? ask = null;
            Frames(package, 120, (_, vertices, counts) =>
                {
                    ask!();
                    highest = Enumerable.Range(0, (int)counts.Vertices).Max(vertex => (double)Marshal.PtrToStructure<float>(vertices + vertex * 36 + 4));
                },
                (library, host) =>
                {
                    ask = () => Check(Marshal.GetDelegateForFunctionPointer<FluidReaders>(NativeLibrary.GetExport(library,
                        "libera_spawnable_host_fluid_field_source_readers"))(host, 7, out readers), "readers");
                    double[] identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
                    Check(Marshal.GetDelegateForFunctionPointer<SetFluidSource>(NativeLibrary.GetExport(library, "libera_spawnable_host_set_fluid_field_source"))(
                        host, 7, [WorldFieldTable.FluidTag(breeze.Id)], 1, identity, [-2, -2, -2], [4, 4, 4], [1, 1, 1], [0, up, 0, 0]), "fluid");
                });
            Require(readers == 1, $"The fluid is read back for the Constraint, and only for the CPU ({readers}).");
            return highest;
        }
        var (still, blown) = (Rim(0), Rim(10));
        Console.WriteLine($"Band in a fluid, highest: {still:0.###} in still air, {blown:0.###} in a flow of 10 m/s up");
        Require(still < .1 && blown > .15, $"The flow of a fluid lifts the band ({still:0.###}, {blown:0.###}).");
    }

    private static void BrokenLinks(GraphSnapshot graph)
    {
        GraphSnapshot Listen(GraphSnapshot effect, string source, string kind = PointSetTable.BrokenEventsValue) => effect with
        {
            Nodes = effect.Nodes.Select(node => node.Kind.Value == GraphLayers.AttributeLayerKind && node.ChildGraph is { } child
                ? node with { ChildGraph = With(child, source, kind) } : node).ToArray()
        };
        static GraphSnapshot With(GraphSnapshot child, string source, string kind)
        {
            var events = Card(PointSetTable.EventsKind, ("system", source), ("events", kind));
            var output = Card(PointSetTable.OutputKind, ("name", "Snaps"));
            return child with { Nodes = [.. child.Nodes, events, output], Connections = [.. child.Connections, new(events.Id, output.Id, "model", "points")] };
        }
        static GraphNodeSnapshot Card(string kind, params (string Id, string Value)[] values)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, "string", JsonSerializer.SerializeToElement(value.Value))).ToArray());
        }
        Require(PointSetTable.ConstrainedNames(graph).SequenceEqual([ParticleSamples.RubberBandSet]), "Band is the Point Set with broken links to read.");
        var breaking = WithConstrain(graph, ("breakStretch", "float", 1.5d));
        var listening = Listen(breaking, ParticleSamples.RubberBandSet);
        var table = PointSetTable.Extract(listening);
        Require(table.Find("Snaps") is { Events: PointSetTable.BrokenEvents, ParticleSystem: null } snaps &&
                snaps.BrokenOf == table.IndexOf(ParticleSamples.RubberBandSet) && table.FindColumn("PointA") is { Width: 1 } && table.FindColumn("PointB") is { Width: 1 },
            "The Event Points read Band's broken links and give PointA and PointB.");
        _ = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(listening));
        Expect(() => PointSetTable.Extract(Listen(graph, ParticleSamples.RubberBandSet)), "its Constrain Points never breaks a link");
        Expect(() => SpawnableGroupPackage.Compile(Listen(breaking, ParticleSamples.RubberBandSet, "death")), "not a particle system of this effect");

        // The card's list: particle systems (none here), and Band once Broken links is chosen.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        Require(workspace.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        var card = workspace.CreateNode(new GraphNodeKind(PointSetTable.EventsKind), 100, 100)!;
        var system = card.InlineParameters.Single(parameter => parameter.Id == "system");
        var events = card.InlineParameters.Single(parameter => parameter.Id == "events");
        Require(system.StringChoices.Select(choice => choice.Value).SequenceEqual([""]), "Without a particle system there is nothing whose deaths to read.");
        var told = false;
        system.PropertyChanged += (_, change) => told |= change.PropertyName == nameof(system.StringChoices);
        events.StringChoice = PointSetTable.BrokenEventsValue;
        Require(told && system.StringChoices.Select(choice => choice.Value).SequenceEqual(["", ParticleSamples.RubberBandSet]), "Broken links offers the constrained Point Set.");
        system.StringChoice = ParticleSamples.RubberBandSet;
        Require(system.StringChoice == ParticleSamples.RubberBandSet && workspace.PointAttributeColumnList().Count(column => column.Name is "PointA" or "PointB") == 2,
            "The choice is kept, and readers are offered PointA and PointB.");
    }

    private static string RenderText(SpawnableGroupPackage package) => System.Text.Encoding.UTF8.GetString(package.RootRenderConfiguration);

    private static void Tear(SpawnableGroupPackage package)
    {
        var indices = new List<uint>();
        Frames(package, 120, (_, _, counts) => indices.Add(counts.Indices));
        Console.WriteLine($"Torn band indices: {indices[0]} -> {indices[^1]}");
        Require(indices[^1] < indices[0] && indices[^1] > 0, $"The torn band draws fewer segments ({indices[0]} -> {indices[^1]}).");
        Require(indices.Zip(indices.Skip(1)).All(pair => pair.Second <= pair.First), "A broken link stays broken.");
        var again = new List<uint>();
        Frames(package, 120, (_, _, counts) => again.Add(counts.Indices));
        Require(again.SequenceEqual(indices), "Two runs tear at the same frames.");
    }

    // The sample on the native runtime: the band's pinned ends stay at x = ±1, the free rim sags and settles.
    private static void Draw(SpawnableGroupPackage package)
    {
        var lowest = new List<double>();
        Frames(package, 240, (frame, vertices, counts) =>
        {
            Require(counts.Vertices > 0 && counts.Indices > 0, $"The band draws at frame {frame}.");
            var low = double.MaxValue;
            var endHeight = 0d;
            for (var vertex = 0; vertex < counts.Vertices; vertex++)
            {
                var x = Marshal.PtrToStructure<float>(vertices + vertex * 36);
                var y = Marshal.PtrToStructure<float>(vertices + vertex * 36 + 4);
                Require(float.IsFinite(x) && float.IsFinite(y), $"Frame {frame}: vertex {vertex} is not finite.");
                low = Math.Min(low, y);
                if (Math.Abs(x) > .97) endHeight = Math.Max(endHeight, Math.Abs(y));
            }
            Require(endHeight < .1, $"Frame {frame}: the pinned ends stay at the height they started ({endHeight:0.###}).");
            lowest.Add(low);
        });
        Console.WriteLine($"Band lowest: {lowest[59]:0.###} {lowest[119]:0.###} {lowest[179]:0.###} {lowest[^1]:0.###}");
        Require(lowest[^1] < -.15, $"The free rim sags under gravity ({lowest[^1]:0.###}).");
        Require(lowest[^1] > -1.5, $"The links hold the rim up ({lowest[^1]:0.###}).");
        Require(Math.Abs(lowest[^1] - lowest[^30]) < .03, $"The band comes to rest ({lowest[^30]:0.###} → {lowest[^1]:0.###}).");
    }

    // Plays the package at 60 FPS on the native runtime and hands over each frame's ribbon (frame, vertices, counts).
    internal static void Frames(SpawnableGroupPackage package, int frames, Action<int, IntPtr, Counts> each, Action<IntPtr, ulong>? prepare = null)
    {
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 64 * 1024 * 1024, 1024, 10000, out var host), "create");
        var render = SpawnableGroupPackageBinary.DrawBlock(package.RootRenderConfiguration);
        var message = new byte[256];
        Check(Export<Describe>("libera_render_describe")(render, (ulong)render.Length, 0, 0, out var description, message, (uint)message.Length),
            "describe: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
        Check(Export<AdapterCreate>("libera_ribbon_adapter_create")(description, 0, out var adapter), "ribbon adapter");
        Export<DescriptionDestroy>("libera_render_description_destroy")(description);
        var update = Export<AdapterUpdate>("libera_ribbon_adapter_update");
        var geometry = Export<AdapterGeometry>("libera_ribbon_adapter_geometry");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var camera = new Camera { StructSize = (uint)Marshal.SizeOf<Camera>(), Position = [0, 0, 10], Back = [0, 0, 1], Projection = [0, Math.PI / 2, 1, .1] };
        prepare?.Invoke(library, host);
        Check(advance(host, 0, 0), "start");
        for (var frame = 1; frame <= frames; frame++)
        {
            var time = frame / 60.0;
            Check(advance(host, time, 1 / 60.0), "advance");
            Check(update(adapter, host, IntPtr.Zero, time, ref camera), "update");
            Check(geometry(adapter, out var vertices, out _, out var counts), "geometry");
            each(frame, vertices, counts);
        }
        Export<AdapterDestroy>("libera_ribbon_adapter_destroy")(adapter);
        Check(Export<Release>("libera_spawnable_host_release")(host), "release");
    }

    private static GraphSnapshot WithConstrain(GraphSnapshot graph, params (string Id, string Type, object Value)[] values) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value == GraphLayers.AttributeLayerKind && node.ChildGraph is { } child
            ? node with
            {
                ChildGraph = child with
                {
                    Nodes = child.Nodes.Select(card => card.Kind.Value != PointSetConstraintCompilation.Kind ? card : card with
                    {
                        Parameters = [.. (card.Parameters ?? []).Where(parameter => values.All(value => value.Id != parameter.Id)),
                            .. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]
                    }).ToArray()
                }
            }
            : node).ToArray()
    };

    // `count` Constraint Shape cards between Constrain Points and what reads it.
    private static GraphSnapshot WithShapes(GraphSnapshot graph, int count, params (string Id, string Type, object Value)[] values) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            if (node.Kind.Value != GraphLayers.AttributeLayerKind || node.ChildGraph is not { } child ||
                child.Nodes.FirstOrDefault(card => card.Kind.Value == PointSetConstraintCompilation.Kind) is not { } card) return node;
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == PointSetConstraintCompilation.ShapeKind);
            var shapes = Enumerable.Range(0, count).Select(_ => new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
                definition.PortType, definition.PortCategory,
                Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))])).ToArray();
            var leaving = child.Connections.Where(edge => edge.SourceNodeId == card.Id).ToArray();
            var arriving = leaving[0];
            return node with
            {
                ChildGraph = child with
                {
                    Nodes = [.. child.Nodes, .. shapes],
                    Connections = [.. child.Connections.Where(edge => edge.SourceNodeId != card.Id),
                        .. shapes.Select((shape, index) => arriving with { SourceNodeId = index == 0 ? card.Id : shapes[index - 1].Id,
                            SourcePortId = index == 0 ? arriving.SourcePortId : "points", TargetNodeId = shape.Id, TargetPortId = "value" }),
                        .. leaving.Select(edge => edge with { SourceNodeId = shapes[^1].Id, SourcePortId = "points" })]
                }
            };
        }).ToArray()
    };

    private static void Expect(Action action, string text)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(text, StringComparison.Ordinal)) { return; }
        catch (InvalidDataException error) { throw new InvalidOperationException($"Expected '{text}', got: {error.Message}"); }
        throw new InvalidOperationException($"Expected an error with '{text}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Check(int result, string what)
    {
        if (result != 0) throw new InvalidOperationException($"{what} returned {result}.");
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Camera
    {
        public uint StructSize, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public float[] Position;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public float[] Back;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)] public double[] Projection;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Counts { public uint Vertices, Indices; }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FluidReaders(ulong host, uint source, out uint readers);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetFluidSource(ulong host, uint source,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags, uint tagCount, double[] domainToEffect,
        double[] boxMin, double[] boxSize, uint[] dims, float[] cells);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Describe(byte[] json, ulong bytes, uint preview, uint featureLevel, out IntPtr description, byte[] message, uint capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void DescriptionDestroy(IntPtr description);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterCreate(IntPtr description, uint draw, out IntPtr adapter);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void AdapterDestroy(IntPtr adapter);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterUpdate(IntPtr adapter, ulong host, IntPtr scope, double time, ref Camera camera);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterGeometry(IntPtr adapter, out IntPtr vertices, out IntPtr indices, out Counts counts);
}
