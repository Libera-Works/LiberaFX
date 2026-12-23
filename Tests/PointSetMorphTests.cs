using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;

// #101 Point Sets as emitter and goal: MorphFixtures.PointSetMorph through the native runtime. Point Set Count feeds
// the burst (one particle per sphere point), particle i starts on sphere point i and Arrive lands it on torus point
// floor(i × torus points / sphere points) (Index mode Fit). A Point Set Weight on the sphere narrows both the count and
// the index picks to the selected part.
internal static class PointSetMorphTests
{
    public static void Run()
    {
        var graph = ParticleSamples.Place(LiberaFx.Tests.MorphFixtures.PointSetMorph(), "PointSetMorph");
        var sphere = Points(graph, "Sphere");
        var torus = Points(graph, "Torus");
        Require(sphere.Length > 100 && torus.Length > sphere.Length, $"The effect morphs {sphere.Length} sphere points onto {torus.Length} torus points.");
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");

            // Whole sphere: one particle per point, each on its point, then on its partner on the torus.
            var particles = Run(graph, steps: 0);
            Require(particles.Count == sphere.Length, $"Point Set Count spawns one particle per sphere point: {particles.Count} of {sphere.Length}.");
            foreach (var (id, position) in particles)
                Require(Near(position, sphere[(int)(id % (ulong)sphere.Length)]), $"Particle {id} starts on sphere point {id % (ulong)sphere.Length}.");
            var landed = Run(graph, steps: 160);
            Require(landed.Count == sphere.Length, "Every particle is still alive when it lands.");
            foreach (var (id, position) in landed)
            {
                var partner = (int)(id * (ulong)torus.Length / (ulong)sphere.Length % (ulong)torus.Length);
                Require(Near(position, torus[partner]), $"Particle {id} lands on torus point {partner} (Fit): ({string.Join(", ", position)}).");
            }

            // The upper half only (Position y ≥ 0): the count and the index picks run through the selected points.
            var upper = sphere.Select((point, index) => (point, index)).Where(item => item.point[1] >= 0).Select(item => item.index).ToArray();
            var half = Run(PointSetCompilationTests.Weighted(graph, "Position", "y", 0, 0), steps: 0);
            Require(half.Count == upper.Length, $"A weighted set counts its selected part: {half.Count} of {upper.Length}.");
            foreach (var (id, position) in half)
                Require(Near(position, sphere[upper[(int)(id % (ulong)upper.Length)]]), $"Particle {id} starts on the {id % (ulong)upper.Length}-th upper point.");
            Console.WriteLine($"Point Set morph: Point Set Count spawned {sphere.Length} particles, each from sphere point i onto torus point i × {torus.Length} / {sphere.Length} (Fit), and a weighted half counted and picked {upper.Length} points.");

            List<(ulong Id, double[] Position)> Run(GraphSnapshot source, int steps)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(source));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Check(advance(host, 0, 0));
                    const double delta = 1.0 / 60;
                    for (var step = 1; step <= steps; ++step) Check(advance(host, step * delta, delta));
                    var id = system.Id.ToByteArray(true);
                    Check(count(host, id, out var alive));
                    var result = new List<(ulong, double[])>();
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, id, index, memory));
                        result.Add(((ulong)Marshal.ReadInt64(memory, 0),
                            Enumerable.Range(0, 3).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray()));
                    }
                    return result;
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            }
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        }
        finally { NativeLibrary.Free(library); }
    }

    // The points of the Attribute Graph's procedural model `name`, as the Point Set holds them (pivot relative).
    private static double[][] Points(GraphSnapshot graph, string name)
    {
        var model = GraphLayers.Find(graph, GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => node.Name == name);
        var frame = ProceduralMeshPreview.Render(model, 0, CancellationToken.None);
        return Enumerable.Range(0, frame.Vertices.Length / 18)
            .Select(point => Enumerable.Range(0, 3).Select(lane => (double)frame.Vertices[point * 18 + lane] - frame.Pivot[lane]).ToArray()).ToArray();
    }

    private static bool Near(double[] a, double[] b) => Math.Sqrt(a.Zip(b, (x, y) => (x - y) * (x - y)).Sum()) < 1e-4;
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native morph operation failed: " + result);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
