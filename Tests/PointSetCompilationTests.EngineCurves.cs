using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;

// #105 Engine Spline, External Points and the Curve Field: the table, the host slots and what the particles see.
internal static partial class PointSetCompilationTests
{
    private static void EngineCurves(GraphSnapshot curveGraph, Guid splineId, Guid system, nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var curveSlots = Export<CurveSlots>("libera_spawnable_host_point_set_curve_slots");
        var setCurve = Export<SetCurve>("libera_spawnable_host_set_point_set_curve");
        var pointSlots = Export<MeshIdentities>("libera_spawnable_host_point_set_point_slots");
        var setPoints = Export<SetPoints>("libera_spawnable_host_set_point_set_points");
        var name = ParticleSamples.MeshSurfacePointSet;

        // Engine Spline, slot Rail, two splines: the sets are Sphere and Sphere#1.
        var engine = Source(curveGraph, splineId, PointSetTable.EngineSplineKind, ("slot", "string", "Rail"), ("count", "int", 2));
        var table = PointSetTable.Extract(engine);
        Require(table.Sets.Select(set => set.Name).SequenceEqual([name, name + "#1"]) && table.Sets.All(set => set.CurveSlot == "Rail") &&
                table.Sets[1].SlotIndex == 1 && PointSetTable.Names(engine).SequenceEqual([name, name + "#1"]),
            "An Engine Spline with two splines makes two sets named Name and Name#1.");
        Expect(() => PointSetTable.Extract(Source(curveGraph, splineId, PointSetTable.EngineSplineKind, ("slot", "string", " "), ("count", "int", 1))), "name the slot");
        Expect(() => PointSetTable.Extract(Source(curveGraph, splineId, PointSetTable.EngineSplineKind, ("slot", "string", "Rail"), ("count", "int", 17))), "Most splines");

        var uniform = Spawn(engine, stage => Pick(stage, "uniform", 1));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(uniform));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            Require(curveSlots(host, null, 0, null, 0, out var size, out var slots) == 4 && slots == 1, "The host lists one spline slot.");
            var buffer = new byte[size];
            var maxima = new uint[1];
            Check(curveSlots(host, buffer, size, maxima, 1, out _, out _));
            Require(System.Text.Encoding.UTF8.GetString(buffer, 0, (int)size - 1) == "Rail" && maxima[0] == 2, "The slot is Rail with two splines.");
            Require(pointSlots(host, null, 0, out _, out var none) == 0 && none == 0, "No External Points slots.");
            Require(setCurve(host, "Rail", 64, 1, 1, new float[32], 2) != 0, "A spline index of 64 or more is rejected.");

            // Before the game sends the spline the set is empty: particles start at the emitter.
            Check(advance(host, 0, 0));
            var early = Positions(host, system, count, particle, memory);
            Require(early.Length == 256 && early.All(p => Math.Abs(p.X) + Math.Abs(p.Y) + Math.Abs(p.Z) < 1e-6), "Without a spline the particles start at the emitter.");

            // A closed Catmull-Rom circle of radius 3 at y = 1: the next burst lies on it, all the way round.
            var knots = new float[8 * 16];
            for (var k = 0; k < 8; ++k)
            {
                knots[k * 16] = (float)(3 * Math.Cos(k * Math.PI / 4));
                knots[k * 16 + 1] = 1;
                knots[k * 16 + 2] = (float)(3 * Math.Sin(k * Math.PI / 4));
                for (var lane = 13; lane < 16; ++lane) knots[k * 16 + lane] = 1;
            }
            Require(setCurve(host, "Rail", 0, 1, 1, knots, 1) != 0, "A spline needs two knots.");
            Check(setCurve(host, "Rail", 0, 1, 1, knots, 8));
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }

        // A fresh host with the spline sent before the first step.
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
        memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var knots = new float[8 * 16];
            for (var k = 0; k < 8; ++k)
            {
                knots[k * 16] = (float)(3 * Math.Cos(k * Math.PI / 4));
                knots[k * 16 + 1] = 1;
                knots[k * 16 + 2] = (float)(3 * Math.Sin(k * Math.PI / 4));
                for (var lane = 13; lane < 16; ++lane) knots[k * 16 + lane] = 1;
            }
            Check(setCurve(host, "Rail", 0, 1, 1, knots, 8));
            Check(advance(host, 0, 0));
            var placed = Positions(host, system, count, particle, memory);
            Require(placed.Length == 256 && placed.All(p => Math.Abs(Math.Sqrt(p.X * p.X + p.Z * p.Z) - 3) < .05 && Math.Abs(p.Y - 1) < 1e-3),
                $"The particles start on the spline the game sent ({placed.FirstOrDefault()}).");
            Require(placed.Count(p => p.X > 0) > 100 && placed.Count(p => p.Z > 0) > 100, "Uniform goes all the way round the spline.");
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }

        // External Points, slot Hits: three points at y = 5, picked by vertex.
        var external = Spawn(Source(curveGraph, splineId, PointSetTable.ExternalPointsKind, ("slot", "string", "Hits")), stage => Pick(stage, "vertex", 1));
        Require(PointSetTable.Extract(external).Sets.Single().PointSlot == "Hits", "External Points read their slot.");
        bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(external));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
        memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            Require(pointSlots(host, null, 0, out var size, out var slots) == 4 && slots == 1, "The host lists the Hits slot.");
            var vertices = new float[3 * 18];
            for (var v = 0; v < 3; ++v)
            {
                vertices[v * 18] = v;
                vertices[v * 18 + 1] = 5;
                vertices[v * 18 + 4] = 1;
                vertices[v * 18 + 17] = 1;
            }
            Check(setPoints(host, "Hits", vertices, 3));
            Check(advance(host, 0, 0));
            var placed = Positions(host, system, count, particle, memory);
            Require(placed.Length == 256 && placed.All(p => Math.Abs(p.Y - 5) < 1e-6 && new[] { 0d, 1, 2 }.Any(x => Math.Abs(p.X - x) < 1e-6)),
                "The particles start at the points the game sent.");
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }

        // Curve Field: a Derived Field from the curve tags the curve set; a mesh or a missing set is an error.
        var field = WithCurveField(curveGraph, name);
        Require(PointSetTable.Extract(field).Sets.Single().Tags.SequenceEqual([WorldFieldTable.DerivedTag(0)]), "The Curve Field tags its curve Point Set.");
        var fieldTable = WorldFieldTable.Extract(field);
        Require(fieldTable.Fields.Single() is { SelfOnly: true, DerivedPointSet: "Sphere", Flow: 2, Swirl: 3 }, "The Curve Field keeps Flow and Swirl.");
        _ = SpawnableGroupPackage.Compile(field);
        Expect(() => PointSetTable.Extract(WithCurveField(curveGraph, "Nowhere")), "no Point Set named");
        Expect(() => PointSetTable.Extract(WithCurveField(LiberaFx.Tests.MeshSurfaceFixture.Create(), name)), "is not a curve");
        Expect(() => PointSetTable.Extract(WithCurveField(LiberaFx.Tests.PointSetGpuTests.Several(curveGraph), name)), "holds several curves");
    }

    // Engine fixture (#105): CpuMeshSurface emitting 256 particles evenly along the spline the engine sends to slot Rail
    // (curve uniform). Unreal, Unity and Godot each send a circle of radius 3 round the owner (XZ plane) and check it.
    public static GraphSnapshot EngineSplineFixture()
    {
        var graph = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var model = layer.ChildGraph!.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        return Spawn(Source(graph, model.Id, PointSetTable.EngineSplineKind, ("slot", "string", "Rail"), ("count", "int", 1)),
            stage => Pick(stage, "uniform", 1));
    }

    private readonly record struct Point3(double X, double Y, double Z);

    private static Point3[] Positions(ulong host, Guid system, Count count, Particle particle, nint memory)
    {
        var id = system.ToByteArray(true);
        Check(count(host, id, out var alive));
        var points = new Point3[alive];
        for (uint index = 0; index < alive; ++index)
        {
            Check(particle(host, id, index, memory));
            points[index] = new(CpuParticleSnapshotLayout.Lane(memory, 0),
                CpuParticleSnapshotLayout.Lane(memory, 1), CpuParticleSnapshotLayout.Lane(memory, 2));
        }
        return points;
    }

    // The Attribute Graph's source node `id` replaced by a node of `kind`.
    private static GraphSnapshot Source(GraphSnapshot root, Guid id, string kind, params (string Id, string Type, object Value)[] values)
    {
        var layer = root.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var replaced = With(New(kind), values) with { Id = Guid.NewGuid() };
        child = child with
        {
            Nodes = [.. child.Nodes.Where(node => node.Id != id), replaced],
            Connections = child.Connections.Select(edge => edge.SourceNodeId == id ? edge with { SourceNodeId = replaced.Id, SourcePortId = "points" } : edge).ToArray()
        };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    private static GraphSnapshot WithCurveField(GraphSnapshot root, string pointSet)
    {
        var graph = GraphLayers.Ensure(root, GraphLayer.Field, out var container);
        var derived = With(New(WorldFieldTable.DerivedKind), ("fieldName", "string", "Wind"), ("source", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e22", 2),
            ("pointSet", "string", pointSet), ("radius", "float", 1d), ("strength", "float", 1d), ("flow", "float", 2d), ("swirl", "float", 3d));
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = new GraphSnapshot([derived], []) } : node).ToArray()
        };
    }

    static void Expect(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException exception) when (exception.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected an error containing '{message}'.");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CurveSlots(ulong host, byte[]? buffer, uint capacity, uint[]? maxima, uint maximaCapacity, out uint bytes, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetCurve(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot, uint index, uint type, uint closed, float[] knots, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetPoints(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot, float[] vertices, uint count);
}
