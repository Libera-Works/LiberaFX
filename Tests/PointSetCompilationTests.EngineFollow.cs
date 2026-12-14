using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

// #164 engine content: particles that ride an Engine Spline (Follow Curve), not only start on it. CpuCurveOrbit with
// its Procedural Spline replaced by the Engine Spline slot "Rail": 8 particles born evenly along the spline (curve
// uniform, so a quarter-circle knot apart on a 4- or 8-knot circle) ride it at 1/16 of the loop a second with no orbit
// radius. Each engine sends a closed circle of radius 3 m round the owner in the effect's XZ plane: after one second
// every particle is still on the circle and has moved 22.5 degrees, so the angles are 22.5 degrees off the 45 degree
// grid they were born on (whichever way the engine's circle runs).
internal static partial class PointSetCompilationTests
{
    public const int FollowParticles = 8;
    public const double FollowSpeed = 1.0 / 16, FollowRadius = 3;
    public const int FollowFrames = 60;

    public static GraphSnapshot EngineSplineFollowFixture()
    {
        var graph = ParticleSamples.Create("CpuCurveOrbit");
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var spline = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.ProceduralSplineKind);
        graph = Source(graph, spline.Id, PointSetTable.EngineSplineKind, ("slot", "string", "Rail"), ("count", "int", 1));
        // Only the ride is checked: the CPU Ribbon Renderer (which needs a texture binding in each engine) goes.
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value != "CpuParticle" ? node
                : With(node, ("burst", "int", FollowParticles), ("capacity", "int", 64)) with { ChildGraph = WithoutRibbons(node.ChildGraph!) }).ToArray()
        };
        return Update(graph, stage => stage with
        {
            Nodes = stage.Nodes.Select(node => node.Kind.Value != "PointSetCurveFollow" ? node
                : With(node, ("speed", "float", FollowSpeed), ("radius", "float", 0d), ("angularSpeed", "float", 0d))).ToArray()
        });
    }

    private static GraphSnapshot WithoutRibbons(GraphSnapshot graph)
    {
        var ribbons = graph.Nodes.Where(node => RibbonRendererSchema.Is(node.Kind)).Select(node => node.Id).ToHashSet();
        return graph with
        {
            Nodes = graph.Nodes.Where(node => !ribbons.Contains(node.Id))
                .Select(node => node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind) ? node with { ChildGraph = WithoutRibbons(child) } : node).ToArray(),
            Connections = graph.Connections.Where(edge => !ribbons.Contains(edge.SourceNodeId) && !ribbons.Contains(edge.TargetNodeId)).ToArray()
        };
    }

    public static void WriteEngineSplineFollowFixture(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = EngineSplineFollowFixture();
        File.WriteAllBytes(Path.Combine(directory, "spline-follow.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "spline-follow.txt"),
        [
            "system " + graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"),
            FormattableString.Invariant($"follow {FollowParticles} {FollowRadius} {FollowFrames} {FollowSpeed * 360 * FollowFrames / 60.0}")
        ]);
    }

    // Core plays the fixture with an 8-knot Catmull-Rom circle of radius 3 (what the engines send, in effect axes): one
    // step puts the particles on the 45 degree grid, a second of 1/60 s steps moves each 22.5 degrees along the circle.
    public static void CheckEngineSplineFollow()
    {
        var graph = EngineSplineFollowFixture();
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id;
        var library = NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var setCurve = Export<SetCurve>("libera_spawnable_host_set_point_set_curve");
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                var knots = new float[8 * 16];
                for (var k = 0; k < 8; ++k)
                {
                    knots[k * 16] = (float)(FollowRadius * Math.Cos(k * Math.PI / 4));
                    knots[k * 16 + 2] = (float)(FollowRadius * Math.Sin(k * Math.PI / 4));
                    for (var lane = 13; lane < 16; ++lane) knots[k * 16 + lane] = 1;
                }
                Check(setCurve(host, "Rail", 0, 1, 1, knots, 8));
                Check(advance(host, 0, 1.0 / 60));
                var born = FollowAngles(Positions(host, system, count, particle, memory));
                Require(born.Length == FollowParticles && born.All(angle => GridOffset(angle) < 1),
                    $"The particles are born on the 45 degree grid of the circle ({string.Join(", ", born)}).");
                for (var frame = 1; frame <= FollowFrames; ++frame) Check(advance(host, frame / 60.0, 1.0 / 60));
                var moved = FollowAngles(Positions(host, system, count, particle, memory));
                var shift = FollowSpeed * 360 * FollowFrames / 60.0;
                Require(moved.Length == FollowParticles && moved.All(angle => Math.Abs(GridOffset(angle) - shift) < 2),
                    $"After {FollowFrames} frames each particle has ridden {shift} degrees along the circle ({string.Join(", ", moved)}).");
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
        }
        finally { NativeLibrary.Free(library); }
    }

    // The angle of each particle round the circle (degrees, XZ plane); throws when one leaves the circle.
    private static double[] FollowAngles(Point3[] points)
    {
        foreach (var p in points)
            Require(Math.Abs(Math.Sqrt(p.X * p.X + p.Z * p.Z) - FollowRadius) < .05 && Math.Abs(p.Y) < .01,
                $"Particle at ({p.X}, {p.Y}, {p.Z}) is on the circle.");
        return [.. points.Select(p => Math.Atan2(p.Z, p.X) * 180 / Math.PI)];
    }

    // How far an angle sits past the 45 degree grid, folded to 0..22.5 (the direction a circle runs does not matter).
    private static double GridOffset(double angle)
    {
        var offset = ((angle % 45) + 45) % 45;
        return Math.Min(offset, 45 - offset);
    }
}
