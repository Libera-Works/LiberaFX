using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;

// #377 What an engine hands to an effect by name (a mesh, a spline, points) reaches a placed effect too: the host asks for
// the same names, and the particles start where they start alone, moved by the node's Matrix.
internal static partial class PointSetCompilationTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedCount(ulong host, byte[] container, ulong instance, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedParticle(ulong host, byte[] container, ulong instance, byte[] id, uint index, nint output);

    /// <summary><paramref name="effect"/> played by an Effect node, that node and the copy's CPU particle system.</summary>
    private static GraphSnapshot Placed(GraphSnapshot effect, double[]? place, out Guid node, out Guid system)
    {
        var parent = EffectNodePlayTests.Parent(new EffectNodeAssets.LoadedEffect(Path.GetFullPath("handed.lfxproj"), effect, "1", []), place is null ? null : [place]);
        var copy = parent.Nodes.Single(item => item.Kind.Value == "SpawnableGroup");
        (node, system) = (copy.Id, copy.ChildGraph!.Nodes.Single(item => item.Kind.Value == "CpuParticle").Id);
        return parent;
    }

    // The same calls as at the root, for the first instance of an Effect node.
    private static (Count Count, Particle Particle) Inside(Guid node, nint library)
    {
        var count = Marshal.GetDelegateForFunctionPointer<ScopedCount>(NativeLibrary.GetExport(library, "libera_spawnable_host_scoped_cpu_particle_count"));
        var particle = Marshal.GetDelegateForFunctionPointer<ScopedParticle>(NativeLibrary.GetExport(library, "libera_spawnable_host_scoped_cpu_particle_at"));
        var container = node.ToByteArray(true);
        return ((ulong host, byte[] id, out uint alive) => count(host, container, 1, id, out alive),
            (ulong host, byte[] id, uint index, nint output) => particle(host, container, 1, id, index, output));
    }

    private static void HandedToPlacedEffect(GraphSnapshot graph, Guid model, Guid system, nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var setMesh = Export<SetMesh>("libera_spawnable_host_set_point_set_mesh");
        var setCurve = Export<SetCurve>("libera_spawnable_host_set_point_set_curve");
        var setPoints = Export<SetPoints>("libera_spawnable_host_set_point_set_points");
        var meshes = Export<MeshIdentities>("libera_spawnable_host_point_set_mesh_identities");
        var points = Export<MeshIdentities>("libera_spawnable_host_point_set_point_slots");
        var curves = Export<CurveSlots>("libera_spawnable_host_point_set_curve_slots");

        const string rock = "/Game/Test/SM_Quad.SM_Quad";
        var vertices = new float[3 * 18];
        for (var v = 0; v < 3; ++v)
        {
            (vertices[v * 18], vertices[v * 18 + 1], vertices[v * 18 + 2]) = (v == 1 ? 1 : 0, 5, v == 2 ? 1 : 0);
            vertices[v * 18 + 4] = vertices[v * 18 + 6] = vertices[v * 18 + 9] = 1;
            for (var lane = 14; lane < 18; ++lane) vertices[v * 18 + lane] = 1;
        }
        var knots = new float[2 * 16];
        for (var k = 0; k < 2; ++k)
        {
            (knots[k * 16], knots[k * 16 + 1]) = (4 * k, 5);
            for (var lane = 13; lane < 16; ++lane) knots[k * 16 + lane] = 1;
        }
        Same("Engine Mesh", PointSetTable.EngineMeshKind, [("mesh", "string", rock)], "vertex",
            host => meshes(host, null, 0, out _, out var names) == 4 && names == 1, host => Check(setMesh(host, rock, vertices, 3, [0, 2, 1], 3)));
        Same("Engine Spline", PointSetTable.EngineSplineKind, [("slot", "string", "Rail"), ("count", "int", 1)], "uniform",
            host => curves(host, null, 0, null, 0, out _, out var names) == 4 && names == 1, host => Check(setCurve(host, "Rail", 0, 1, 0, knots, 2)));
        Same("External Points", PointSetTable.ExternalPointsKind, [("slot", "string", "Hits")], "vertex",
            host => points(host, null, 0, out _, out var names) == 4 && names == 1, host => Check(setPoints(host, "Hits", vertices, 3)));

        void Same(string what, string kind, (string, string, object)[] values, string pick, Func<ulong, bool> asks, Action<ulong> send)
        {
            var effect = Spawn(Source(graph, model, kind, values), stage => Pick(stage, pick, 1)) with { FixedSeed = 1 };
            var alone = Start(effect, system, Export<Count>("libera_spawnable_host_cpu_particle_count"), Export<Particle>("libera_spawnable_host_cpu_particle_at"));
            var parent = Placed(effect, [10, 0, -2], out var node, out var inner);
            var (count, particle) = Inside(node, library);
            var placed = Start(parent, inner, count, particle);
            Require(alone.Length == 256 && alone.All(p => Math.Abs(p.Y - 5) < 1e-5), $"{what}: the particles start on what the engine sent.");
            Require(placed.Length == alone.Length && alone.Zip(placed).All(pair => Math.Abs(pair.First.X + 10 - pair.Second.X) < 1e-4 &&
                Math.Abs(pair.First.Y - pair.Second.Y) < 1e-4 && Math.Abs(pair.First.Z - 2 - pair.Second.Z) < 1e-4), $"{what}: in an Effect node they start there too, moved by the node's Matrix.");

            Point3[] Start(GraphSnapshot source, Guid particles, Count count, Particle particle)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(source));
                Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Require(asks(host), $"{what}: the host asks for it once.");
                    send(host);
                    Check(Export<Advance>("libera_spawnable_host_advance")(host, 0, 0));
                    return Positions(host, particles, count, particle, memory);
                }
                finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libera_spawnable_host_release")(host)); }
            }
        }
    }
}
