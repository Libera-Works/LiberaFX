using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

// #106 Point Attributes: the CpuPointAttributes sample's per-point graph (Point Noise into red and green, blue and alpha 1)
// compiles to an LFPA rule on its Point Set; the editor's preview runs it as Core does; the native CPU particles are born
// with those colours (the Point Set Weight reads them, so the burst favours the bright patches).
internal static partial class PointSetCompilationTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int AttributesPreview(byte[] rule, uint ruleBytes, float[] vertices, uint count, float[] colors);

    public static void PointAttributes()
    {
        var graph = ParticleSamples.Create("CpuPointAttributes");
        var table = PointSetTable.Extract(graph);
        var set = table.Find(ParticleSamples.PointAttributesPointSet) ?? throw new InvalidOperationException("The sample names its Point Set.");
        Require(set.AttributeRule is { Length: > 16 } && set.Weighting is { Attribute: 5, Lane: 0, Low: .55f, High: .55f },
            "The Point Set carries its Point Attributes rule and its Point Set Weight.");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var preview = Marshal.GetDelegateForFunctionPointer<AttributesPreview>(NativeLibrary.GetExport(library, "libera_point_set_attributes_preview"));
        var vertices = new float[3 * 18];
        for (var point = 0; point < 3; point++)
        {
            vertices[point * 18] = point * .37f;
            vertices[point * 18 + 1] = .5f - point * .21f;
            vertices[point * 18 + 4] = 1;
            for (var lane = 14; lane < 18; lane++) vertices[point * 18 + lane] = 1;
        }
        var colors = new float[12];
        Check(preview(set.AttributeRule!, (uint)set.AttributeRule!.Length, vertices, 3, colors));
        for (var point = 0; point < 3; point++)
            Require(colors[point * 4] is >= 0 and <= 1 && Math.Abs(colors[point * 4] - colors[point * 4 + 1]) < 1e-6 &&
                    Math.Abs(colors[point * 4 + 2] - 1) < 1e-6 && Math.Abs(colors[point * 4 + 3] - 1) < 1e-6,
                $"Point {point} is coloured by the rule: ({string.Join(", ", colors.Skip(point * 4).Take(4))}).");
        Require(colors[0] != colors[4] || colors[4] != colors[8], "Point Noise varies with the position.");
        Require(preview([1, 2, 3], 3, vertices, 3, colors) != 0, "A malformed rule is refused.");

        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(80);
        try
        {
            for (var step = 1; step <= 4; step++) Check(advance(host, step * .1, .1));
            var id = system.Id.ToByteArray(true);
            Check(count(host, id, out var alive));
            Require(alive > 20, $"The sparks are born ({alive}).");
            double red = 0;
            for (uint index = 0; index < alive; ++index)
            {
                Check(particle(host, id, index, memory));
                var c = Enumerable.Range(0, 4).Select(lane => BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 32 + lane * 8))).ToArray();
                Require(Math.Abs(c[0] - c[1]) < 1e-5 && Math.Abs(c[2] - 1) < 1e-5, $"Particle {index} has its point's colour ({string.Join(", ", c)}).");
                red += c[0];
            }
            Require(red / alive > .5, $"The weight favours the bright patches (mean red {red / alive:0.###}).");
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }

        // A second Point Attributes card on the same Point Set is an error that says what to do.
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var attributes = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.AttributesKind);
        var second = attributes with { Id = Guid.NewGuid() };
        var edge = layer.ChildGraph.Connections.Single(item => item.TargetNodeId == attributes.Id);
        var doubled = layer.ChildGraph with
        {
            Nodes = [.. layer.ChildGraph.Nodes, second],
            Connections = [.. layer.ChildGraph.Connections.Where(item => item != edge), edge with { TargetNodeId = second.Id },
                new(second.Id, attributes.Id, "value", "points")]
        };
        Expect(() => PointSetTable.Extract(graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = doubled } : node).ToArray() }),
            "one Point Attributes card");
        Console.WriteLine("Point Attributes: rule compiled, editor preview, native particles coloured by their points, one card a Point Set passed.");
    }
}
