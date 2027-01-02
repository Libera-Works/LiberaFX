using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Tests;

// #491 Point Attributes write Normal: nothing connected = the rule of before; the editor's preview gives the Normals at length 1; the sparks
// of the sample CpuPointNormals fly the written way from a shape that stays as it is; a spline refuses it.
internal static partial class PointSetCompilationTests
{
    public static void PointNormals()
    {
        static bool Names(byte[] rule, string output) => rule.AsSpan().IndexOf(Encoding.ASCII.GetBytes(output)) >= 0;
        var plain = PointSetTable.Extract(BundledSamples.Open("CpuPointAttributes")).Find("Patches")!.AttributeRule!;
        Require(Names(plain, "color") && !Names(plain, "normal"), "Without a connection the rule has no Normal, so its bytes are those of before.");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var preview = Export<AttributesPreview>("libera_point_set_attributes_preview");
        // Three points: on the X axis, off all axes, and on the up axis, where the cross product has no direction.
        float[][] places = [[2, 0, 0], [1, 1, -1], [0, 1, 0]];
        var vertices = new float[3 * 18];
        for (var point = 0; point < 3; point++)
        {
            places[point].CopyTo(vertices, point * 18);
            vertices[point * 18 + 5] = 1; // the points' own Normal: +Z
        }
        float[] Normals(byte[] rule)
        {
            var (colors, normals) = (new float[12], new float[9]);
            Check(preview(rule, (uint)rule.Length, vertices, 3, colors, normals));
            return normals;
        }
        void Same(byte[] rule, float[] expected, string what)
        {
            var found = Normals(rule);
            Require(found.Zip(expected, (a, b) => Math.Abs(a - b)).All(difference => difference < 1e-6), $"{what}: ({string.Join(", ", found)}).");
        }
        byte[] Rule(PointAttributesFixture.Normals normals) => PointAttributeCompilation.Compile(PointAttributesFixture.Card(normals));
        var half = MathF.Sqrt(.5f);
        Require(Names(Rule(PointAttributesFixture.Normals.Up), "normal"), "A connected Normal is an output of the rule.");
        Same(Rule(PointAttributesFixture.Normals.Up), [0, 1, 0, 0, 1, 0, 0, 1, 0], "(0, 2, 0) is written at length 1");
        Same(Rule(PointAttributesFixture.Normals.Round), [0, 0, -1, -half, 0, -half, 0, 0, 1], "Up x Position runs round the axis, and the point on it keeps its own");
        Same(Rule(PointAttributesFixture.Normals.Nothing), [0, 0, 1, 0, 0, 1, 0, 0, 1], "A zero Normal keeps the points' own");
        Same(plain, [0, 0, 1, 0, 0, 1, 0, 0, 1], "A rule without Normal gives the points' own");

        Sparks(Export<Create>("libera_spawnable_host_create"), Export<Advance>("libera_spawnable_host_advance"), Export<Release>("libera_spawnable_host_release"),
            Export<Count>("libera_spawnable_host_cpu_particle_count"), Export<Particle>("libera_spawnable_host_cpu_particle_at"));

        Expect(() => PointSetTable.Extract(PointSetGpuTests.Attributes(PointSetGpuTests.Spline(PointSetGpuTests.Graph(), PointSetGpuTests.CircleKnots, closed: true),
            PointAttributesFixture.Card(PointAttributesFixture.Normals.Up))), "the Normal of a spline comes from its curve");
        Console.WriteLine("Point Attributes, Normal: preview, a zero result, the two spheres of CpuPointNormals and the refused spline passed.");
    }

    // The sample: both spheres have radius 1 and their sparks 0.6 m/s. On the left they leave along the radius, on the right at a right angle to it.
    private static void Sparks(Create create, Advance advance, Release release, Count count, Particle particle)
    {
        var graph = BundledSamples.Open("CpuPointNormals");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            double[][] Places(string name, double centre)
            {
                var id = graph.Nodes.Single(node => node.Name == name).Id.ToByteArray(true);
                Check(count(host, id, out var alive));
                return [.. Enumerable.Range(0, (int)alive).Select(index =>
                {
                    Check(particle(host, id, (uint)index, memory));
                    return new[] { CpuParticleSnapshotLayout.Lane(memory, 0) - centre, CpuParticleSnapshotLayout.Lane(memory, 1), CpuParticleSnapshotLayout.Lane(memory, 2) };
                })];
            }
            // Nobody dies in the first second, so a spark keeps its index.
            for (var step = 1; step <= 5; step++) Check(advance(host, step * .1, .1));
            var before = new[] { Places("Own Normal", -1.6), Places("Written Normal", 1.6) };
            Check(advance(host, .6, .1));
            var after = new[] { Places("Own Normal", -1.6), Places("Written Normal", 1.6) };
            for (var sphere = 0; sphere < 2; sphere++)
            {
                Require(before[sphere].Length > 300, $"Sphere {sphere} gives sparks ({before[sphere].Length}).");
                for (var index = 0; index < before[sphere].Length; index++)
                {
                    var (p, q) = (before[sphere][index], after[sphere][index]);
                    double[] way = [q[0] - p[0], q[1] - p[1], q[2] - p[2]];
                    var (radius, length) = (Math.Sqrt(p.Sum(lane => lane * lane)), Math.Sqrt(way.Sum(lane => lane * lane)));
                    Require(Math.Abs(length - .06) < 1e-3, $"Sphere {sphere}, spark {index} goes 0.06 m in 0.1 s ({length}).");
                    if (sphere == 0)
                        Require((p[0] * way[0] + p[1] * way[1] + p[2] * way[2]) / (radius * length) > .98, $"Spark {index} of the left sphere flies outward.");
                    else if (Math.Abs(p[1]) < .9) // the triangles at the two poles have a corner that keeps its own Normal
                        Require(Math.Abs(way[1]) < 1e-5 && p[2] * way[0] - p[0] * way[2] > 0 && radius < 1.06,
                            $"Spark {index} of the right sphere flies round the axis ({string.Join(", ", way)}) from {string.Join(", ", p)}.");
                }
            }
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
    }
}
