using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #183 Point Set → Point Order → Direct Ribbon with no particle system: Sort Points compiles into the Point Set table
// (and refuses splines, GPU sources and a second card), Point Order takes only Point Set sources, and the
// DirectPointSetRings sample builds and draws on the native runtime: four Direct Ribbons draw one ring topology, built
// once, each moved by its own Draw Matrix.
internal static class PointSetSortTests
{
    public static void Run()
    {
        var graph = ParticleSamples.Create(ParticleSamples.PointSetRingsName);
        GraphValidator.ValidateDocument(graph);
        Require(!graph.Nodes.Any(node => node.Kind.Value is "CpuParticle" or "GpuParticle"), "DirectPointSetRings has no particle system.");

        // Sort Points: the angle around Y, a strip a ring by UV0.y.
        var table = PointSetTable.Extract(graph);
        var disk = table.Find(ParticleSamples.PointSetRingsSet) ?? throw new InvalidOperationException("No Disk Point Set.");
        Require(disk.Sort is { Key: 2, Axis: 1, Strips: 2, StripAttribute: 3, StripLane: 1, StripStep: .5f, Descending: false },
            "Disk is sorted by the angle around Y, a strip a UV0.y step: " + disk.Sort);

        // Four Direct Ribbons draw ◆ Rim: Point Order over Point Set Disk, no particle system next to them.
        var package = SpawnableGroupPackage.Compile(graph);
        using (var render = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var ribbons = render.RootElement.GetProperty("cpuParticles").EnumerateArray()
                .Where(draw => draw.TryGetProperty("ribbon", out _)).Select(draw => draw.GetProperty("ribbon")).ToArray();
            Require(ribbons.Length == 4 && ribbons.All(ribbon => ribbon.GetProperty("sourceKind").GetString() == "pointSet" &&
                    ribbon.GetProperty("pointSet").GetInt32() == table.IndexOf(ParticleSamples.PointSetRingsSet) &&
                    ribbon.GetProperty("topology").GetProperty("rule").GetString() == "pointOrder" &&
                    ribbon.GetProperty("topology").GetProperty("closed").GetInt32() == 1),
                "Four Direct Ribbons draw the closed Point Order of Disk.");
        }
        Draw(package);

        // The rule and the card refuse what they cannot do.
        Expect(() => SpawnableGroupPackage.Compile(WithTopologyRule(ParticleSamples.Create("CpuTopologyRibbons"), "Chain rule", TopologyLayer.PointOrderKind.Value)),
            "Point Order joins the points of a Point Set");
        Expect(() => PointSetTable.Extract(WithSecondSort(graph)), "one Sort Points card");
        Expect(() => PointSetTable.Extract(WithSortBefore(ParticleSamples.Create("CpuCurveSweep"))), "already in order along it");
        Expect(() => PointSetTable.Extract(WithSort(graph, ("strips", "string", "parts"), ("parts", "int", 0))), "Parts is a whole number");
        Expect(() => PointSetTable.Extract(WithSort(graph, ("strips", "string", "attribute"), ("stripStep", "float", 0d))), "Strip step above 0");
        Expect(() => PointSetTable.Extract(WithSort(graph, ("sortBy", "string", "attribute"), ("attribute", "string", "UV0"), ("lane", "string", "z"))),
            "choose an attribute and one of its channels");
        var gpu = WithSortBefore(ParticleSamples.GpuPointSetSources(), ParticleSamples.GpuPointSetPoints);
        Expect(() => SpawnableGroupPackage.Compile(gpu), "Sort Points runs on the CPU");

        // A Sort Points card shows its order and strips.
        var line = SortCard(graph);
        Require(line is { Id: var id } && id != Guid.Empty, "The sample has a Sort Points card.");
        Overview(graph);
        Console.WriteLine("Point Set sort: Sort Points, Point Order and the no-particle Direct Ribbon sample pass.");
    }

    // The root overview: an Attribute → World Topology arrow naming the Point Sets a World Topology Source reads, and the
    // particle systems that own a Topology Graph on the World Topology card.
    private static void Overview(GraphSnapshot rings)
    {
        ShowOverview(rings, Named =>
        {
            Require(Named("AttributeToTopologyArrow").IsVisible && Named("AttributeToTopologyText").IsVisible &&
                Named("AttributeToTopologyText").Text!.Contains(ParticleSamples.PointSetRingsSet, StringComparison.Ordinal),
                "The overview shows the Attribute → World Topology arrow naming Disk.");
            Require(!Named("TopologyOwnerList").IsVisible, "No particle owns a Topology Graph in the rings sample.");
        });
        var curve = ParticleSamples.Create("CpuCurveRibbon");
        var particle = curve.Nodes.Single(node => GraphLayers.ParticleTopology(node) is not null).Name;
        ShowOverview(curve, Named =>
        {
            Require(!Named("AttributeToTopologyArrow").IsVisible && !Named("AttributeToTopologyText").IsVisible,
                "No arrow when no World Topology Source reads a Point Set.");
            var owners = Named("TopologyOwnerList");
            Require(owners.IsVisible && owners.Text!.Contains(particle, StringComparison.Ordinal),
                $"The World Topology card lists '{particle}' as owning a Topology Graph ({owners.Text}).");
        });
    }

    private static void ShowOverview(GraphSnapshot snapshot, Action<Func<string, TextBlock>> check)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(snapshot);
        graph.StartAtRootOverview();
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1280, Height = 800, Content = view };
        window.Show();
        try
        {
            Pump(window);
            var overview = view.GetVisualDescendants().OfType<EffectOverviewView>().Single();
            check(name => overview.GetVisualDescendants().OfType<TextBlock>().Single(item => item.Name == name));
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    // The sample on the native runtime: every Direct Ribbon draws its ring; the topology is built once.
    private static void Draw(SpawnableGroupPackage package)
    {
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 64 * 1024 * 1024, 1024, 10000, out var host), "create");
        var describe = Export<Describe>("libera_render_describe");
        var json = package.RootRenderConfiguration;
        var message = new byte[256];
        Check(describe(json, (ulong)json.Length, 0, out var description, message, (uint)message.Length),
            "describe: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
        var create = Export<AdapterCreate>("libera_ribbon_adapter_create");
        var adapters = new List<IntPtr>();
        for (var draw = 0u; draw < 16; draw++)
            if (create(description, draw, out var adapter) == 0) adapters.Add(adapter);
        Export<DescriptionDestroy>("libera_render_description_destroy")(description);
        Require(adapters.Count == 4, $"Four ribbon draws ({adapters.Count}).");
        var update = Export<AdapterUpdate>("libera_ribbon_adapter_update");
        var geometry = Export<AdapterGeometry>("libera_ribbon_adapter_geometry");
        var status = Export<AdapterStatus>("libera_ribbon_adapter_topology_status");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var camera = new Camera { StructSize = (uint)Marshal.SizeOf<Camera>(), Position = [0, 10, 0], Back = [0, 1, 0], Projection = [0, Math.PI / 2, 1, .1] };
        Check(advance(host, 0, 0), "start");
        var first = new double[adapters.Count];
        var last = new double[adapters.Count];
        for (var frame = 1; frame <= 30; frame++)
        {
            var time = frame / 60.0;
            Check(advance(host, time, 1 / 60.0), "advance");
            for (var index = 0; index < adapters.Count; index++)
            {
                Check(update(adapters[index], host, IntPtr.Zero, time, ref camera), "update");
                Check(geometry(adapters[index], out var vertices, out _, out var counts), "geometry");
                // Closed: 32 rim points make 32 segments (6 indices each per plane), the last one back to the first.
                Require(counts.Vertices > 0 && counts.Indices > 0 && counts.Indices % (6 * 32) == 0,
                    $"Ring {index + 1} draws a closed ring at frame {frame} ({counts.Indices} indices).");
                // The first vertex turns with the ring (Effect Age × degrees a second) at its radius.
                var x = Marshal.PtrToStructure<float>(vertices);
                var z = Marshal.PtrToStructure<float>(vertices + 8);
                if (frame == 1) first[index] = Math.Atan2(z, x);
                last[index] = Math.Atan2(z, x);
                var radius = Math.Sqrt(x * x + z * z);
                var expected = new[] { .6, 1, 1.4, 1.8 }[index];
                Require(Math.Abs(radius - expected) < .2, $"Ring {index + 1} has radius {radius:0.###}, not about {expected}.");
            }
        }
        // #194: an effect with only Direct Draws at its root has nothing that ends by itself, so it stays until stopped,
        // even with End automatically when idle on (the sample keeps the default).
        Require(package.AutoDestroyWhenIdle, "The rings sample keeps End automatically when idle on.");
        Check(Export<RootFinished>("libera_spawnable_host_root_finished")(host, out var finished), "root finished");
        Require(finished == 0, "The Direct Draw-only rings are still playing after half a second (End automatically when idle is on).");
        for (var index = 0; index < adapters.Count; index++)
        {
            var built = new TopologyStatus { StructSize = (uint)Marshal.SizeOf<TopologyStatus>() };
            Check(status(adapters[index], ref built), "status");
            Require(built.CpuUpdates == 1 && built.ComputeUpdates == 0, $"Ring {index + 1} built its topology {built.CpuUpdates} times; once is enough.");
            Require(Math.Abs(last[index] - first[index]) > .05, $"Ring {index + 1} turns with its Draw Matrix.");
            Export<AdapterDestroy>("libera_ribbon_adapter_destroy")(adapters[index]);
        }
        Check(Export<Release>("libera_spawnable_host_release")(host), "release");
    }

    private static GraphNodeSnapshot? SortCard(GraphSnapshot graph) =>
        GraphLayers.Find(graph, GraphLayer.Attribute)?.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind.Value == PointSetTable.SortKind);

    // The sample's Sort Points card with some settings replaced.
    private static GraphSnapshot WithSort(GraphSnapshot graph, params (string Id, string Type, object Value)[] values) =>
        MapAttributes(graph, attributes => attributes with
        {
            Nodes = attributes.Nodes.Select(node => node.Kind.Value != PointSetTable.SortKind ? node : node with
            {
                Parameters = [.. (node.Parameters ?? []).Where(parameter => values.All(value => value.Id != parameter.Id)),
                    .. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]
            }).ToArray()
        });

    // A second Sort Points card in front of the first.
    private static GraphSnapshot WithSecondSort(GraphSnapshot graph) => MapAttributes(graph, attributes =>
    {
        var sort = attributes.Nodes.Single(node => node.Kind.Value == PointSetTable.SortKind);
        var feed = attributes.Connections.Single(edge => edge.TargetNodeId == sort.Id);
        var second = sort with { Id = Guid.NewGuid() };
        return attributes with
        {
            Nodes = [.. attributes.Nodes, second],
            Connections = [.. attributes.Connections.Where(edge => edge != feed), feed with { TargetNodeId = second.Id },
                new GraphConnectionSnapshot(second.Id, sort.Id, "value", "points")]
        };
    });

    // A Sort Points card in front of a Point Set Output (the named one, or the first).
    private static GraphSnapshot WithSortBefore(GraphSnapshot graph, string? name = null) => MapAttributes(graph, attributes =>
    {
        var output = attributes.Nodes.First(node => node.Kind.Value == PointSetTable.OutputKind &&
            (name is null || node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value.GetString() == name));
        var feed = attributes.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "model");
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == PointSetTable.SortKind);
        var sort = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Sort", 0, 0, definition.PortType, definition.PortCategory, Parameters: []);
        return attributes with
        {
            Nodes = [.. attributes.Nodes, sort],
            Connections = [.. attributes.Connections.Where(edge => edge != feed), feed with { TargetNodeId = sort.Id, TargetPortId = "value" },
                new GraphConnectionSnapshot(sort.Id, output.Id, "model", "points")]
        };
    });

    private static GraphSnapshot MapAttributes(GraphSnapshot graph, Func<GraphSnapshot, GraphSnapshot> change) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value == GraphLayers.AttributeLayerKind && node.ChildGraph is { } child
            ? node with { ChildGraph = change(child) } : node).ToArray()
    };

    // The graph with every topology rule named `name` (in any Topology Graph) turned into `kind`.
    private static GraphSnapshot WithTopologyRule(GraphSnapshot graph, string name, string kind)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        GraphSnapshot Map(GraphSnapshot scope) => scope with
        {
            Nodes = scope.Nodes.Select(node => TopologyLayer.IsRule(node.Kind) && node.Name == name
                ? node with { Kind = definition.Kind, Parameters = [] }
                : node.ChildGraph is { } child ? node with { ChildGraph = Map(child) } : node).ToArray()
        };
        return Map(graph);
    }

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
    private struct Counts { public uint Vertices, Indices; }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct TopologyStatus
    {
        public uint StructSize, Backend, LastOnCompute, Fallback;
        public ulong ComputeUpdates, CpuUpdates;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootFinished(ulong host, out uint finished);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Describe(byte[] json, ulong bytes, uint preview, out IntPtr description, byte[] message, uint capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void DescriptionDestroy(IntPtr description);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterCreate(IntPtr description, uint draw, out IntPtr adapter);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void AdapterDestroy(IntPtr adapter);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterUpdate(IntPtr adapter, ulong host, IntPtr scope, double time, ref Camera camera);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterGeometry(IntPtr adapter, out IntPtr vertices, out IntPtr indices, out Counts counts);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdapterStatus(IntPtr adapter, ref TopologyStatus status);
}
