using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// GPU particles read Point Sets (#103 phase 2): the DSL and ops, the scope table bound at compile, and
// the block the native world packs after the World Fields. A C# twin of PointSet.lsl walks that block,
// so the layout the shader reads is checked without an engine.
internal static partial class PointSetGpuTests
{
    public static void Run()
    {
        var kernel = GpuDsl.Compile("""
            let where = pointSetSample("Sphere:surface:2", -1);
            @Position = pointSetRead("Position", where);
            @Velocity = pointSetRead("Normal", where) * pointSetCount("Sphere:triangles");
            """, "spawn", KernelStage.Spawn);
        var sample = kernel.Nodes.Single(node => node.Op == GpuOp.PointSetSample);
        Require(sample.Resource == "Sphere" && sample.ComponentIndex == 1 && sample.Value.SequenceEqual([2d]) && sample.Type == GpuType.Float4,
            "pointSetSample parses the set, the pick and the stream.");
        Require(kernel.Nodes.Count(node => node.Op == GpuOp.PointSetRead) == 2 &&
            kernel.Nodes.Single(node => node.Op == GpuOp.PointSetCount).ComponentIndex == 1, "pointSetRead and pointSetCount parse.");
        var printed = GpuDsl.Emit(kernel).Text;
        Require(printed.Contains("pointSetSample(\"Sphere:surface:2\", ", StringComparison.Ordinal) &&
            printed.Contains("pointSetRead(\"Normal\", ", StringComparison.Ordinal) &&
            printed.Contains("pointSetCount(\"Sphere:triangles\")", StringComparison.Ordinal), "The Point Set calls print back:\n" + printed);
        Expect(() => GpuDsl.Compile("@Position = pointSetRead(\"Speed\", float4(0, 0, 0, 0));", "spawn", KernelStage.Spawn), "pointSetRead needs");
        // #107 user attributes: pointSetRead("Name:Type", …) by name; unbound it reads zeros (no column), bound it takes 8 + k.
        var user = GpuDsl.Compile("@Velocity = float3(pointSetRead(\"Glow:Float\", float4(0, 0, 0, 0)), 0, 0);", "spawn", KernelStage.Spawn)
            .Nodes.Single(node => node.Op == GpuOp.PointSetRead);
        Require(user.Resource == "Glow" && user.Type == GpuType.Float && user.ComponentIndex is null && GpuPointSets.IsUserRead(user),
            "pointSetRead(\"Glow:Float\") reads a user attribute by name.");
        Require(GpuDsl.Emit(new KernelGraph { Id = "spawn", Stage = KernelStage.Spawn, Nodes = [new() { Id = "l", Op = GpuOp.Constant, Type = GpuType.Float4, Value = [0, 0, 0, 0] }, user with { Inputs = ["l"] }] })
            .Text.Contains("pointSetRead(\"Glow:Float\", ", StringComparison.Ordinal), "A user attribute read prints back.");
        Expect(() => GpuDsl.Compile("@Position = pointSetRead(\"Normal:Float3\", float4(0, 0, 0, 0));", "spawn", KernelStage.Spawn), "user attribute");
        Expect(() => GpuDsl.Compile("@Position = pointSetRead(\"Glow:Int\", float4(0, 0, 0, 0));", "spawn", KernelStage.Spawn), "user attribute");
        // #103 carried colour: a World Field's Color output is the nearest point's colour (Float4, selector 23).
        var carried = GpuDsl.Compile("@Color = worldField(\"Body:color\", @Position);", "update", KernelStage.Update)
            .Nodes.Single(node => node.Op == GpuOp.WorldField);
        Require(carried.Type == GpuType.Float4 && carried.ComponentIndex == 23 && carried.Resource == "Body", "worldField(\"Body:color\") reads the carried colour.");

        var graph = Graph();
        var package = SpawnableGroupPackage.Compile(graph);
        Require(BitConverter.ToUInt32(package.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "A GPU-only scope reading Point Sets carries a CPU package.");
        var bound = GpuPointSetBinding.Bind(graph, PointSetTable.Extract(graph));
        var program = GpuParticleEditorService.ReadState(bound.Nodes.Single(node => node.KindDomain == "GpuParticle")).Program;
        Require(program.PointSets?.SequenceEqual(["Sphere"]) == true, "The GPU program gets the scope's Point Set table.");
        var compiled = GpuCompiler.Compile(program);
        var instructions = compiled.RegisterKernels.SelectMany(k => k.Instructions).ToArray();
        var sampleOp = instructions.Single(i => i.Opcode == GpuInstructionOpcode.PointSetSample);
        Require(sampleOp.Aux == 0 && sampleOp.Integer == 1, "Point Set Sample lowers to the set index and the pick.");
        Require(instructions.Count(i => i.Opcode == GpuInstructionOpcode.PointSetRead) == 2, "Reads lower to op 58.");
        Require(GpuCompiler.Validate(program with { PointSets = ["Other"] }).Any(d => d.Code == "PointSetReference"),
            "A Point Set outside the table is rejected.");
        Expect(() => SpawnableGroupPackage.Compile(GraphLayers.StripLayers(graph)), "is not in the Attribute Graph");

        // The native world packs the Sphere after an identity World Field header.
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, .5, .5));
                var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
                Check(gpuData(host, new byte[16], 0, -1, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, -1, words, size, out _));
                Require(size > 32 && words[0] == 0x3146574Cu && words[1] == 0 && F(words[2]) == 1 && F(words[7]) == 1,
                    "With no World Field the block starts with an identity header.");
                var block = words[26];
                Require(block == 32 && words[block] == 1, $"Header word 26 locates one packed Point Set ({block}).");
                var points = words[block + 1];
                var triangles = words[block + 2];
                Require(points > 100 && triangles > 100, $"The Sphere is packed ({points} points, {triangles} triangles).");
                var reference = new Reference(words);
                var outward = 0;
                for (var particle = 0u; particle < 2000; particle++)
                {
                    var location = reference.Sample(0, 1, -1, particle * 2654435761u, 0);
                    var position = reference.Read(location, 0);
                    var normal = reference.Read(location, 1);
                    var radius = Math.Sqrt(position[0] * position[0] + position[1] * position[1] + position[2] * position[2]);
                    Require(radius is > .95 and <= 1.0001, $"GPU surface samples lie on the unit sphere ({radius}).");
                    Require(Math.Abs(Math.Sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]) - 1) < 1e-4, "Normals are unit length.");
                    if (position[0] * normal[0] + position[1] * normal[1] + position[2] * normal[2] > .9 * radius) outward++;
                }
                Require(outward == 2000, $"Every sampled normal points outward ({outward}).");
                var vertex = reference.Sample(0, 0, 7, 0, 0);
                Require(vertex[1] == 7 && vertex[0] == 0 && reference.Read(vertex, 3).Length == 4, "An index picks that point.");
                Require(reference.Read([4 * 5, 0, 0, 0], 0).All(value => value == 0), "A Location outside the table reads zero.");
                Require(words[block + 1 + 16] == 0, "An unweighted set has no point weight table.");
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }

            // GpuPointSetBand: a random surface Location per particle, kept from Spawn, reads another place 1 s later (Wave and Noise move).
            var band = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BundledSamples.Open("GpuPointSetBand")));
            Check(Export<Create>("libera_spawnable_host_create")(band, (ulong)band.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
            try
            {
                Reference At(double time, double delta)
                {
                    Check(Export<Advance>("libera_spawnable_host_advance")(host, time, delta));
                    var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
                    Check(gpuData(host, new byte[16], 0, -1, null, 0, out var size));
                    var words = new uint[size];
                    Check(gpuData(host, new byte[16], 0, -1, words, size, out _));
                    const int count = 160 * 9; // Segments 159 and 8 of its plane
                    Require(words[words[26] + 1] == count, $"The band is its grid of points: {words[words[26] + 1]} of {count}.");
                    return new Reference(words);
                }
                var spawn = At(.5, .5);
                var locations = Enumerable.Range(0, 3600).Select(seed => spawn.Sample(0, 1, -1, (uint)seed, 1)).ToArray();
                Require(locations.Select(location => (location[1], location[2], location[3])).Distinct().Count() > locations.Length * .99, "Each particle has a place of its own.");
                var start = locations.Select(location => spawn.Read(location, 0)).ToArray();
                var advanced = At(1.5, 1);
                var later = locations.Select(location => advanced.Read(location, 0));
                var moved = start.Zip(later, (a, b) => Math.Abs(a[1] - b[1])).Average();
                Require(moved > .1, $"The band waves: its places change their height by {moved} m on average in 1 s.");
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }

            // Point Set Weight (Position.y masked at 0.01): the shader's surface and vertex picks stay on the upper half.
            var weighted = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                PointSetCompilationTests.Weighted(graph, "Position", "y", .01, .01)));
            Check(Export<Create>("libera_spawnable_host_create")(weighted, (ulong)weighted.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
            try
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, .5, .5));
                var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
                Check(gpuData(host, new byte[16], 0, -1, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, -1, words, size, out _));
                Require(words[words[26] + 1 + 16] != 0, "A weighted set carries its point weight table.");
                var reference = new Reference(words);
                for (var particle = 0u; particle < 2000; particle++)
                {
                    var surface = reference.Read(reference.Sample(0, 1, -1, particle * 2654435761u, 0), 0);
                    var vertex = reference.Read(reference.Sample(0, 0, -1, particle * 2654435761u, 0), 0);
                    Require(surface[1] >= -1e-6 && vertex[1] >= .01f, $"Weighted GPU picks stay on the upper half ({surface[1]}, {vertex[1]}).");
                }
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
            Curves(Export<Create>("libera_spawnable_host_create"), Export<Advance>("libera_spawnable_host_advance"),
                Export<GpuData>("libera_spawnable_host_world_field_gpu_data"), Export<Release>("libera_spawnable_host_release"));
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Point Sets on GPU: DSL, op validation, scope table binding, package, the packed block and curves passed.");
    }

    // #105 curve sets: the shader's curve reads (C# twin) against the circle they describe, and against the knot
    // columns Core writes from its own frames (normal, tangent, global u), so the GPU and CPU evaluations agree.
    private static void Curves(Create create, Advance advance, GpuData gpuData, Release release)
    {
        uint[] Pack(GraphSnapshot graph)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                Check(advance(host, .5, .5));
                Check(gpuData(host, new byte[16], 0, -1, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, -1, words, size, out _));
                return words;
            }
            finally { Check(release(host)); }
        }
        float Distance(float[] a, float[] b) => MathF.Sqrt(Enumerable.Range(0, 3).Sum(l => (a[l] - b[l]) * (a[l] - b[l])));

        // A closed Catmull-Rom circle of radius 2 in the XZ plane.
        var circle = Pack(Spline(Graph(), CircleKnots, closed: true));
        var header = circle[26] + 1;
        Require(circle[header] == 8 && circle[header + 1] == 8 && (circle[header + 11] & 9) == 9 && circle[header + 21] == (1u | 256u),
            "A closed Catmull-Rom curve packs 8 knots, 8 segments, flags lines | curve, type 1 and closed.");
        var reference = new Reference(circle);
        var total = F(circle[circle[26] + circle[header + 23] + 1]);
        Require(Math.Abs(total - 4 * Math.PI) < .1, $"The total length is near the circumference (eight Catmull-Rom knots) ({total}).");
        for (var particle = 0u; particle < 2000; particle++)
        {
            var location = reference.Sample(0, 1, -1, particle * 2654435761u, 0);
            var position = reference.Read(location, 0);
            var tangent = reference.Read(location, 2);
            var normal = reference.Read(location, 1);
            var uv0 = reference.Read(location, 3);
            var uv1 = reference.Read(location, 4);
            var radius = MathF.Sqrt(position[0] * position[0] + position[2] * position[2]);
            Require(Math.Abs(radius - 2) < .03 && Math.Abs(position[1]) < 1e-5, $"Curve samples lie on the circle ({radius}).");
            Require(Math.Abs(tangent[0] * position[0] + tangent[2] * position[2]) < .05 * radius && tangent[3] == 1 &&
                Math.Abs(tangent[0] * tangent[0] + tangent[1] * tangent[1] + tangent[2] * tangent[2] - 1) < 1e-4, "The tangent runs round the circle.");
            Require(Math.Abs(normal[0] * tangent[0] + normal[1] * tangent[1] + normal[2] * tangent[2]) < 1e-4 && Math.Abs(normal[1]) > .999,
                $"The normal stays on the effect's up for a flat circle ({normal[1]}).");
            var angle = (MathF.Atan2(position[2], position[0]) / (2 * MathF.PI) + 1) % 1;
            var around = Math.Abs(angle - uv0[0]);
            Require(Math.Min(around, 1 - around) < .01 && Math.Abs(uv1[0] - uv0[0] * total) < 1e-3, $"Global u and length follow the angle ({angle}, {uv0[0]}).");
        }
        for (var u = 0f; u <= 1f; u += .0625f)
        {
            var at = reference.Read(reference.CurveLocation(0, u), 3);
            Require(Math.Abs(at[0] - u % 1) < 1e-4 || (u == 1 && at[0] < 1e-4), $"CurveLocation inverts global u ({u} → {at[0]}).");
        }

        // An open 3D curve with an up and a roll: at every knot the shader's frame equals the knot columns Core
        // wrote from its own curveFrame.
        var knots = "[{\"position\":[0,0,0],\"up\":[0,0,1]},{\"position\":[1,1,0.5]},{\"position\":[2,0,1.5],\"roll\":0.7}," +
            "{\"position\":[3,1,1],\"up\":[1,1,0],\"scale\":[2,2,2]},{\"position\":[4.5,0.2,0]}]";
        var open = Pack(Spline(Graph(), knots, closed: false));
        reference = new Reference(open);
        header = open[26] + 1;
        Require(open[header] == 5 && open[header + 1] == 4 && open[header + 21] == 1, "An open curve packs 4 segments.");
        for (var knot = 0u; knot < 5; knot++)
        {
            var (segment, u) = knot < 4 ? (knot, 0f) : (3u, 1f);
            float[] point = [0, knot, 0, 0], at = [1, segment, u, 0];
            foreach (var column in new uint[] { 0, 1, 2 })
            {
                var core = reference.Read(point, column);
                var shader = reference.Read(at, column);
                Require(Distance(core, shader) < 2e-4, $"Knot {knot} column {column}: shader {string.Join(", ", shader)} vs Core {string.Join(", ", core)}.");
            }
            Require(Math.Abs(reference.Read(point, 3)[0] - reference.Read(at, 3)[0]) < 1e-5, $"Knot {knot}: global u agrees.");
        }
        var scaled = reference.Curve(header, 2, 1, 7);
        Require(Math.Abs(scaled[0] - 2) < 1e-6 && Math.Abs(reference.Curve(header, 2, .5f, 7)[1] - 1.5f) < 1e-6, "Scale blends between knots.");
        var frameNormal = reference.Curve(header, 1, .3f, 1);
        var frameTangent = reference.Curve(header, 1, .3f, 2);
        var binormal = reference.Curve(header, 1, .3f, 6);
        Require(Math.Abs(Distance(binormal, [frameTangent[1] * frameNormal[2] - frameTangent[2] * frameNormal[1],
            frameTangent[2] * frameNormal[0] - frameTangent[0] * frameNormal[2], frameTangent[0] * frameNormal[1] - frameTangent[1] * frameNormal[0]])) < 1e-6,
            "Binormal = tangent × normal.");

        // Binormal and Scale through Read: a curve's frame (a knot reads its segment's start, the last knot the end)...
        for (var knot = 0u; knot < 5; knot++)
        {
            var (segment, u) = knot < 4 ? (knot, 0f) : (3u, 1f);
            foreach (var column in new uint[] { 6, 7 })
                Require(Distance(reference.Read([0, knot, 0, 0], column), reference.Curve(header, segment, u, column)) < 1e-6 &&
                    Distance(reference.Read([1, segment, u, 0], column), reference.Curve(header, segment, u, column)) < 1e-6,
                    $"Knot {knot} reads column {column} from the frame.");
        }
        // ... and on the sphere normal x tangent.xyz * tangent.w and a scale of 1.
        var sphere = new Reference(Pack(Graph()));
        var place = sphere.Sample(0, 1, -1, 12345u, 0);
        var (sphereNormal, sphereTangent) = (sphere.Read(place, 1), sphere.Read(place, 2));
        float[] expected = [.. Enumerable.Range(0, 3).Select(l => (sphereNormal[(l + 1) % 3] * sphereTangent[(l + 2) % 3] -
            sphereNormal[(l + 2) % 3] * sphereTangent[(l + 1) % 3]) * sphereTangent[3])];
        Require(Distance(sphere.Read(place, 6), expected) < 1e-6 && sphere.Read(place, 7) is [1, 1, 1, 0],
            "A mesh reads Binormal = normal × tangent and Scale 1.");

        // #491: the written Normal is what the shader reads, blended over a triangle and at length 1; the shape is the same.
        foreach (var normals in new[] { PointAttributesFixture.Normals.Up, PointAttributesFixture.Normals.Round })
        {
            var written = new Reference(Pack(Attributes(Graph(), PointAttributesFixture.Card(normals))));
            for (var particle = 0u; particle < 500; particle++)
            {
                var at = written.Sample(0, 1, -1, particle * 2654435761u, 0);
                var (position, normal) = (written.Read(at, 0), written.Read(at, 1));
                Require(Distance(position, sphere.Read(at, 0)) == 0, "A written Normal leaves the shape as it is.");
                Require(Math.Abs(Distance(normal, [0, 0, 0]) - 1) < 1e-5, "A written Normal has the length 1.");
                if (normals == PointAttributesFixture.Normals.Up) Require(Distance(normal, [0, 1, 0]) < 1e-6, "Every Normal is straight up.");
                else if (Math.Abs(position[1]) < .9f)
                    Require(Math.Abs(normal[1]) < 1e-6 && normal[0] * position[2] - normal[2] * position[0] > .99f * MathF.Sqrt(position[0] * position[0] + position[2] * position[2]),
                        $"The Normal at ({string.Join(", ", position)}) runs round the up axis: ({string.Join(", ", normal)}).");
            }
        }

        // Curve picks: uniform spreads one step's spawns (closed: k / n, open: k / (n - 1)); sweep is time / duration.
        reference = new Reference(circle);
        for (var spawn = 0u; spawn < 8; spawn++)
            Require(Math.Abs(reference.Read(reference.CurvePick(0, 4, 0, 0, 0, spawn, 8), 3)[0] - spawn / 8f) < 1e-4, $"Uniform spawn {spawn} of 8 on the circle.");
        Require(Math.Abs(reference.Read(reference.CurvePick(0, 3, 0, 2, .5f, 0, 1), 3)[0] - .25f) < 1e-4, "Sweep: .5 s of 2 s is u = .25.");
        Require(Math.Abs(reference.Read(reference.CurvePick(0, 2, .6f, 0, 0, 0, 1), 3)[0] - .6f) < 1e-4, "Curve: u as given.");
        reference = new Reference(open);
        Require(Math.Abs(reference.Read(reference.CurvePick(0, 4, 0, 0, 0, 3, 4), 3)[0] - 1) < 1e-4, "Uniform reaches the end of an open curve.");
        SeveralCurves(Pack);

        // The DSL: picks and the new columns, with their payloads.
        var dsl = GpuDsl.Compile("""
            let a = pointSetSample("Sphere:curve", 0.5);
            let b = pointSetSample("Sphere:sweep:2.5", 0);
            let c = pointSetSample("Sphere:uniform", 0);
            @Position = pointSetRead("Binormal", a) + pointSetRead("Scale", b) + pointSetRead("Position", c);
            """, "spawn", KernelStage.Spawn);
        var picks = dsl.Nodes.Where(node => node.Op == GpuOp.PointSetSample).OrderBy(node => node.ComponentIndex).ToArray();
        Require(picks.Select(node => node.ComponentIndex) .SequenceEqual(new int?[] { 2, 3, 4 }) && picks[1].Value is [2.5] &&
            picks[0].Value.Count == 0 && picks[2].Value.Count == 0, "pointSetSample reads curve, sweep:seconds and uniform.");
        Require(dsl.Nodes.Where(node => node.Op == GpuOp.PointSetRead && node.ComponentIndex >= 6).All(node => node.Type == GpuType.Float3),
            "Binormal and Scale are Float3.");
        Expect(() => GpuDsl.Compile("let a = pointSetSample(\"Sphere:sweep\", 0); @Position = pointSetRead(\"Position\", a);", "spawn", KernelStage.Spawn), "Set:sweep:seconds");
        Expect(() => GpuDsl.Compile("let a = pointSetSample(\"Sphere:uniform:3\", 0); @Position = pointSetRead(\"Position\", a);", "spawn", KernelStage.Spawn), "Set:uniform");
    }

    // Engine fixture: 64 GPU particles on the unit Sphere, Color = (normal, triangle count); variants weighted, on a
    // curve and with Point Attributes (#106).
    // Libera.Runtime.PointSetGpu (UE), point_set_gpu_smoke.gd (Godot) and LiberaPointSetGpuVerification (Unity) read them back.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new fixture directory.");
        Directory.CreateDirectory(directory);
        var graph = Graph();
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        // #103 Point Set Weight: the same effect emitting from the upper half only (Position.y masked at 0.01).
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-weighted.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(PointSetCompilationTests.Weighted(graph, "Position", "y", .01, .01))));
        // #105: the GPU particles on a closed Procedural Spline (see CurveSpawn). Same GPU Particle node id.
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-curve.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                Spline(Graph(CurveSpawn, graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id), CircleKnots, closed: true))));
        // #116: the same circle as one of three curves in a set.
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-curves.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                Several(Graph(SeveralSpawn, graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id)))));
        // #106 Point Attributes: the same particles with the rule of PointAttributesFixture on the Sphere, copying each point's colour.
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-attributes.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                Attributes(Graph(ColorSpawn, graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id)))));
        // #491: the first effect with a written Normal, straight up and round the up axis (PointAttributesFixture.Normals).
        foreach (var normals in new[] { PointAttributesFixture.Normals.Up, PointAttributesFixture.Normals.Round })
            File.WriteAllBytes(Path.Combine(directory, $"gpu-point-set-normal-{normals}.lfxp".ToLowerInvariant()),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Attributes(graph, PointAttributesFixture.Card(normals)))));
        // #215 Point Set library: the same Sphere read from a library, hard (in the package) and soft (the engine registers
        // gpu-point-set-library.lfxpts before it plays gpu-point-set-library-soft.lfxp). Same particles as gpu-point-set.lfxp.
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(PointSetLibraryTests.Library(graph, null, soft: false, out _))));
        var softLibrary = SpawnableGroupPackage.Compile(PointSetLibraryTests.Library(graph, null, soft: true, out var sphereLibrary));
        var softBytes = SpawnableGroupPackageBinary.Serialize(softLibrary);
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library-soft.lfxp"), softBytes);
        var slot = softLibrary.PointSetLibraries.Single();
        var sphereFile = LiberaFx.Services.PointSets.PointSetLibrary.WriteContainer(
            sphereLibrary.Id, sphereLibrary.Name, slot.Output, sphereLibrary.Revision, slot.Payload);
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library.lfxpts"), sphereFile);
        // #244 swap: another library (a sphere of radius 0.5) with the same output fits the slot; a curve of the same
        // output name does not (point kind). The engines bind them to gpu-point-set-library-soft.lfxp.
        var small = SpawnableGroupPackage.Compile(PointSetLibraryTests.Library(ScaledSphere(graph, 1), null, soft: true, out var smallLibrary,
            "Small shapes")).PointSetLibraries.Single();
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library-small.lfxpts"), LiberaFx.Services.PointSets.PointSetLibrary.WriteContainer(
            smallLibrary.Id, smallLibrary.Name, small.Output, smallLibrary.Revision, small.Payload));
        var curve = SpawnableGroupPackage.Compile(PointSetLibraryTests.Library(Spline(graph, CircleKnots, closed: true), null, soft: true,
            out var curveLibrary, "Rings")).PointSetLibraries.Single();
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library-curve.lfxpts"), LiberaFx.Services.PointSets.PointSetLibrary.WriteContainer(
            curveLibrary.Id, curveLibrary.Name, curve.Output, curveLibrary.Revision, curve.Payload));
        // #244 attribute layout: an effect whose particles read Tangent from its soft library; the frozen Sphere (no
        // Tangent) does not fit it but fits gpu-point-set-library-soft.lfxp (Position and Normal), and the refusal names
        // the column.
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library-tangent.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(PointSetLibraryTests.Library(TangentEffect(), null, soft: true, out _))));
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library-frozen.lfxpts"), FrozenLibraryFile(PreviewNativeLibrary.ResolveLibraryPath()));
        // #244 .lfxbundle: the soft effect and its library; importing it gives both assets, bound.
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-library-soft.lfxbundle"), LiberaFx.Services.Assets.EffectBundle.Write(
            [new(LiberaFx.Services.Assets.EffectBundle.EffectKind, LiberaFx.Services.Assets.EffectBundle.NoSlot, "gpu-point-set-library-soft.lfxp", softBytes),
             new(LiberaFx.Services.Assets.EffectBundle.LibraryKind, 0,
                 LiberaFx.Services.PointSets.PointSetLibrary.EngineFileName(sphereLibrary.Id, sphereLibrary.Name, slot.Output), sphereFile)]));
        // #140 GPU Point Set sources: Swarm publishes Swarm Points and Swarm Lines; Copy reads them on the GPU, Echo on the CPU.
        GpuPointSetSourceTests.WriteFixture(directory);
        // Unity binds the GPU Particle node by id.
        File.WriteAllText(Path.Combine(directory, "gpu-point-set.node.txt"),
            graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id.ToString("D"));
        // #103 Engine Mesh: the same effects on the engine's 1 m cube (each engine binds the identity to its cube).
        var gpuMesh = EngineMesh(graph);
        File.WriteAllBytes(Path.Combine(directory, "gpu-engine-mesh.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(gpuMesh)));
        var cpuMesh = EngineMesh(LiberaFx.Tests.MeshSurfaceFixture.Create());
        File.WriteAllBytes(Path.Combine(directory, "engine-mesh.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(cpuMesh)));
        File.WriteAllText(Path.Combine(directory, "engine-mesh.system.txt"),
            cpuMesh.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
        // #161: the same CPU particles from the tip of each engine's Z-up (Unreal) or Y-up cone only.
        PointSetEngineMeshTip.Write(directory);
        PointSetEngineMeshTip.WritePainted(directory);
        PointSetEngineMeshTip.WriteMissing(directory);
        // #192: from three copies of the engine's cube, made by a Procedural Model of the Attribute Graph.
        ModelInPlanTests.WriteEngineFixture(directory);
        // #105 Engine Spline: CPU particles spread along the spline each engine sends to slot Rail.
        var spline = PointSetCompilationTests.EngineSplineFixture();
        File.WriteAllBytes(Path.Combine(directory, "engine-spline.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(spline)));
        File.WriteAllText(Path.Combine(directory, "engine-spline.system.txt"),
            spline.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
        PointSetCompilationTests.WriteBoneSlotFixture(directory); // #165
        // #103 phase 5: the same GPU effect on each engine's skeletal test mesh.
        foreach (var (engine, identity) in SkeletalIdentities)
            File.WriteAllBytes(Path.Combine(directory, $"gpu-skeletal-mesh-{engine}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineMesh(graph, identity, true))));
        // #165 CPU particles on the skin of a character that walks (Libera.Runtime.BoneSlotFrames): whose pose do they get?
        File.WriteAllBytes(Path.Combine(directory, "walk-mesh.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineMesh(
            BundledSamples.Open("CpuMeshSurface"), "/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP", true))));
        // Bone groups: the Unity and Godot (#210) skeletal effects weighted by the bone "Hand_L" (a mask at 0.5).
        foreach (var engine in new[] { "unity", "godot" })
            File.WriteAllBytes(Path.Combine(directory, $"gpu-skeletal-bones-{engine}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                PointSetCompilationTests.Weighted(EngineMesh(graph, SkeletalIdentities.Single(item => item.Engine == engine).Identity, true),
                    "Bones", "x", .5, .5, "Hand_L"))));
        EmitShapeTests.WriteFixtures(directory); // #192
        Console.WriteLine("Point Set GPU fixture written to " + directory);
    }

    public const string EngineMeshIdentity = "/Engine/BasicShapes/Cube.Cube";
    public static readonly (string Engine, string Identity)[] SkeletalIdentities =
        [("unreal", "/Engine/EngineMeshes/SkeletalCube.SkeletalCube"), ("unity", "Assets/LiberaSkeletalTest.asset"), ("godot", "res://skeletal_test.tres")];

    public const string CircleKnots = "[{\"position\":[2,0,0]},{\"position\":[1.41421356,0,1.41421356]},{\"position\":[0,0,2]}," +
        "{\"position\":[-1.41421356,0,1.41421356]},{\"position\":[-2,0,0]},{\"position\":[-1.41421356,0,-1.41421356]}," +
        "{\"position\":[0,0,-2]},{\"position\":[1.41421356,0,-1.41421356]}]";

    // The Attribute Graph's Procedural Model replaced by a Procedural Spline (Catmull-Rom) of the same Point Set name.
    public static GraphSnapshot Spline(GraphSnapshot graph, string knots, bool closed)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var model = child.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var definition = GraphNodeDefinition.Find(new(PointSetTable.ProceduralSplineKind))!;
        var spline = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Ring", model.X, model.Y, definition.PortType, definition.PortCategory,
            Parameters: [new("closed", "bool", JsonSerializer.SerializeToElement(closed)), new("knots", "string", JsonSerializer.SerializeToElement(knots))]);
        child = child with
        {
            Nodes = [.. child.Nodes.Where(node => node.Id != model.Id), spline],
            Connections = child.Connections.Select(edge => edge.SourceNodeId == model.Id ? edge with { SourceNodeId = spline.Id, SourcePortId = "points" } : edge).ToArray()
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    // #244: the Attribute Graph's procedural sphere with another size (Size = diameter, so 1 gives radius 0.5).
    public static GraphSnapshot ScaledSphere(GraphSnapshot graph, float size)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var model = child.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var sphere = ProceduralGraph.WithRecipe(model, new ProceduralRecipe { Shape = 11, Size = [size, size, size], SegmentsU = 24, SegmentsV = 12 });
        child = child with { Nodes = child.Nodes.Select(node => node.Id == model.Id ? sphere : node).ToArray() };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    // The Attribute Graph's Procedural Model replaced by an Engine Mesh (or Skeletal Mesh) of the same Point Set name.
    public static GraphSnapshot EngineMesh(GraphSnapshot graph, string identity = EngineMeshIdentity, bool skinned = false)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var child = layer.ChildGraph!;
        var model = child.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var definition = GraphNodeDefinition.Find(new(skinned ? PointSetTable.SkeletalMeshKind : PointSetTable.EngineMeshKind))!;
        var mesh = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Cube", model.X, model.Y, definition.PortType, definition.PortCategory,
            Parameters: [new("mesh", "string", JsonSerializer.SerializeToElement(identity))]);
        child = child with
        {
            Nodes = [.. child.Nodes.Where(node => node.Id != model.Id), mesh],
            Connections = child.Connections.Select(edge => edge.SourceNodeId == model.Id ? edge with { SourceNodeId = mesh.Id, SourcePortId = "points" } : edge).ToArray()
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    // #105 engine fixture: the same particles spread evenly round the closed circle (radius 2, XZ plane; the
    // uniform pick, so global u = k / 64), Color = (Tangent.x,
    // Tangent.z, UV0.x = global u, UV1.x = length from the start). Every engine checks the circle, the tangent
    // running round it, the angle against global u, and length = global u × 12.5118885 (the curve's length).
    public const string CurveSpawn = """
        let where = pointSetSample("Sphere:uniform", 0);
        let tangent = pointSetRead("Tangent", where);
        @Position = pointSetRead("Position", where);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 100;
        @Size = float2(1, 1);
        @Color = float4(tangent.x, tangent.z, pointSetRead("UV0", where).x, pointSetRead("UV1", where).x);
        """;

    // #106 engine fixture: the particles copy the point's Color, which the rule of PointAttributesFixture sets to
    // (noise, noise, 1, 1) with Point Noise in 0..1. Every engine checks red = green, blue = alpha = 1 and that
    // red varies over the Sphere (the Sphere's own white would give 1 everywhere).
    public const string ColorSpawn = """
        let where = pointSetSample("Sphere:surface", -1);
        @Position = pointSetRead("Position", where);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 100;
        @Size = float2(1, 1);
        @Color = pointSetRead("Color", where);
        """;

    // The Point Attributes card of PointAttributesFixture put between the Attribute Graph's source and its output.
    public static GraphSnapshot Attributes(GraphSnapshot root, GraphNodeSnapshot? card = null)
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
        var graph = layer.ChildGraph!;
        var rule = card ?? PointAttributesFixture.Card();
        var output = graph.Nodes.First(node => node.Kind.Value == PointSetTable.OutputKind);
        var edge = graph.Connections.Single(item => item.TargetNodeId == output.Id && item.TargetPortId == "model");
        var child = graph with
        {
            Nodes = [.. graph.Nodes, rule],
            Connections = [.. graph.Connections.Where(item => item != edge),
                edge with { TargetNodeId = rule.Id, TargetPortId = "value" },
                new GraphConnectionSnapshot(rule.Id, output.Id, "model", "points")]
        };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    // #244: GPU particles that read the Sphere's Tangent (frozen points do not store it).
    public const string TangentSpawn = """
        let where = pointSetSample("Sphere:surface", -1);
        let tangent = pointSetRead("Tangent", where);
        @Position = pointSetRead("Position", where);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 100;
        @Size = float2(1, 1);
        @Color = tangent;
        """;

    /// <summary>#244: the Sphere effect whose GPU particles read Tangent.</summary>
    public static GraphSnapshot TangentEffect() => Graph(TangentSpawn);

    /// <summary>
    /// #244: a .lfxpts of the Sphere output whose payload is the Sphere frozen (table source 8: Position, Normal, UV0 and
    /// Color only). The editor never exports one (a library holds live sources), but the file format and Core accept it.
    /// </summary>
    public static byte[] FrozenLibraryFile(string nativeLibrary)
    {
        var graph = Graph();
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var output = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var frozen = LiberaFx.Services.Bake.PointSetBaker.Freeze(graph, output, nativeLibrary);
        var payload = new byte[5 + frozen.Length];
        payload[0] = 8;
        BitConverter.TryWriteBytes(payload.AsSpan(1, 4), (uint)frozen.Length);
        frozen.CopyTo(payload, 5);
        return LiberaFx.Services.PointSets.PointSetLibrary.WriteContainer(Guid.Parse("5f0f2d7e-6a51-4c1e-9b0e-24f0c3a1d9b4"), "Frozen shapes",
            PointSetTable.OutputName(output), 1, payload);
    }

    // The CpuMeshSurface Attribute Graph (Sphere) and one GPU particle that spawns on it.
    internal static GraphSnapshot Graph(string? spawnSource = null, Guid? nodeId = null, uint particles = 64)
    {
        var sampleGraph = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var layer = sampleGraph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var spawn = GpuDsl.Compile(spawnSource ?? """
            let where = pointSetSample("Sphere:surface", -1);
            let normal = pointSetRead("Normal", where);
            @Position = pointSetRead("Position", where);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 100;
            @Size = float2(1, 1);
            @Color = float4(normal.x, normal.y, normal.z, pointSetCount("Sphere:triangles"));
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("@Velocity = float3(0, 0, 0);", "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = particles, InitialBurst = particles, SpawnRate = 0, Kernels = [spawn, update] }
        };
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("GpuParticle"))!;
        var id = nodeId ?? Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuSurface", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, particles)], [])));
        return new GraphSnapshot([gpu, layer], []);
    }

    // PointSet.lsl in C#: the same words, the same arithmetic.
    internal sealed class Reference(uint[] words)
    {
        private float Fl(uint index) => F(words[index]);
        private uint Header(uint set)
        {
            var block = words[26];
            return block == 0 || set >= words[block] ? 0 : block + 1 + set * 26;
        }

        private static uint Hash(uint x)
        {
            // GpuSupport.lsl LiberaGpuHash.
            x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
            return x;
        }
        private static float Random(uint x) => (Hash(x) >> 8) * (1f / 16777216f);

        private uint Picks(uint header, uint domain)
        {
            var table = words[header + 25];
            if (table == 0) return 0;
            var list = words[words[26] + table + domain];
            return list == 0 ? 0 : words[26] + list;
        }

        public uint Count(uint set, uint domain)
        {
            var header = Header(set);
            if (header == 0 || domain > 1) return 0;
            var picks = Picks(header, domain);
            return picks != 0 ? words[picks] : words[header + domain];
        }

                public float[] Sample(uint set, uint domain, float index, uint seed, uint stream)
        {
            var empty = new float[] { set * 4 + domain, 0, 0, 0 };
            var header = Header(set);
            if (header == 0) return empty;
            var count = words[header + domain];
            if (count == 0) return empty;
            var s = stream * 3;
            float r0 = Random(seed ^ Hash(s + 1)), r1 = Random(seed ^ Hash(s + 2)), r2 = Random(seed ^ Hash(s + 3));
            uint picked;
            if (index >= 0)
            {
                // #101: a weighted set counts only its selected part (pick lists, header word 25).
                var picks = Picks(header, domain);
                var selected = picks != 0 ? words[picks] : 0;
                picked = selected != 0 ? words[picks + 1 + (uint)MathF.Floor(index) % selected] : (uint)MathF.Floor(index) % count;
            }
            else if (domain == 0 && words[header + 16] == 0) picked = Math.Min((uint)(r0 * count), count - 1);
            else
            {
                var area = Fl(header + (domain == 0 ? 17u : 10u));
                if (!(area > 0)) return empty;
                var target = r0 * area;
                var table = words[26] + words[header + (domain == 0 ? 16u : 9u)];
                uint low = 0, high = count;
                for (var step = 0; step < 32 && low < high; step++)
                {
                    var middle = (low + high) / 2;
                    if (Fl(table + middle) > target) high = middle; else low = middle + 1;
                }
                picked = Math.Min(low, count - 1);
            }
            float u = 0, v = 0;
            if (domain == 1 && (words[header + 11] & 1) != 0) u = r1; // lines
            else if (domain == 1) { var root = MathF.Sqrt(r1); u = root * (1 - r2); v = root * r2; }
            return [set * 4 + domain, picked, u, v];
        }

        // PointSet.lsl curve functions (#105): word 22 = 145 floats a segment, word 23 = twist, total, 5 floats a knot.
        private float[] V3(uint at) => [Fl(at), Fl(at + 1), Fl(at + 2)];
        private static float[] Lerp(float[] a, float[] b, float f) => [a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f];
        private static float Dot(float[] a, float[] b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        private static float[] Cross(float[] a, float[] b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
        private static float[] Scale(float[] a, float s) => [a[0] * s, a[1] * s, a[2] * s];
        private static float[] Sub(float[] a, float[] b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
        private static float Length(float[] a) => MathF.Sqrt(Dot(a, a));
        private float[] Derivative(uint controls, float t)
        {
            var s = 1 - t;
            var (p0, p1, p2, p3) = (V3(controls), V3(controls + 3), V3(controls + 6), V3(controls + 9));
            return [.. Enumerable.Range(0, 3).Select(l => (p1[l] - p0[l]) * 3 * s * s + (p2[l] - p1[l]) * 6 * s * t + (p3[l] - p2[l]) * 3 * t * t)];
        }
        private float[] Tangent(uint controls, float t)
        {
            var d = Derivative(controls, t);
            if (Length(d) > 1e-12f) return Scale(d, 1 / Length(d));
            d = Derivative(controls, Math.Clamp(t < .5f ? t + .001f : t - .001f, 0f, 1f));
            if (Length(d) > 1e-12f) return Scale(d, 1 / Length(d));
            d = Sub(V3(controls + 9), V3(controls));
            return Length(d) > 1e-12f ? Scale(d, 1 / Length(d)) : [0, 0, 1];
        }
        private static float[] Perpendicular(float[] v, float[] t)
        {
            var p = Sub(v, Scale(t, Dot(v, t)));
            if (Length(p) > 1e-6f) return Scale(p, 1 / Length(p));
            float[] other = MathF.Abs(t[1]) >= .9f ? [1, 0, 0] : [0, 1, 0];
            p = Sub(other, Scale(t, Dot(other, t)));
            return Scale(p, 1 / Length(p));
        }
        public float[] Curve(uint header, uint segment, float u, uint column)
        {
            var block = words[26];
            var table = block + words[header + 22] + segment * 145;
            var knots = block + words[header + 23];
            var at = Math.Clamp(u, 0f, 1f);
            var x = at * 32;
            var j = Math.Min((uint)x, 31u);
            var f = x - j;
            var step = table + 13 + j * 4;
            var t = Fl(step) + (Fl(step + 4) - Fl(step)) * f;
            var begin = segment > 0 ? Fl(table - 145) : 0;
            var along = begin + (Fl(table) - begin) * at;
            var (twist, total) = (Fl(knots), Fl(knots + 1));
            var strips = Strips(header);
            var strip = StripOf(strips, segment, 1);
            var (firstKnot, firstSegment, points, segments) = StripPart(header, strips, strip);
            if (strips != 0)
            {
                var before = LengthBefore(header, firstSegment);
                twist = Fl(strips + 4 + strip * 4);
                total = LengthBefore(header, firstSegment + segments) - before;
                along -= before;
            }
            if (column == 0)
            {
                var s = 1 - t;
                var w = new[] { s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t };
                return [.. Enumerable.Range(0, 3).Select(l => Enumerable.Range(0, 4).Sum(k => Fl(table + 1 + (uint)k * 3 + (uint)l) * w[k])), 0];
            }
            if (column == 3) return [total > 0 ? along / total : 0, at, 0, 0];
            var place = segment - firstSegment;
            var a = knots + 2 + (firstKnot + place) * 5;
            var b = knots + 2 + (firstKnot + (place + 1) % Math.Max(points, 1)) * 5;
            if (column == 7) return [.. Lerp(V3(a + 2), V3(b + 2), at), 0];
            var upDelta = Fl(b) - Fl(a);
            upDelta -= 6.28318530718f * MathF.Floor(upDelta / 6.28318530718f + .5f);
            var roll = Fl(a) + upDelta * at + Fl(a + 1) + (Fl(b + 1) - Fl(a + 1)) * at;
            if (column == 4) return [along, roll, 0, 0];
            var tangent = Tangent(table + 1, t);
            if (column == 2) return [.. tangent, 1];
            var angle = roll + (total > 0 ? twist * along / total : 0);
            var n = Perpendicular(Lerp(V3(step + 1), V3(step + 5), f), tangent);
            n = [.. Enumerable.Range(0, 3).Select(l => n[l] * MathF.Cos(angle) + Cross(tangent, n)[l] * MathF.Sin(angle))];
            return column == 6 ? [.. Cross(tangent, n), 0] : [.. n, 0];
        }

        // #116 several curves in one set: LiberaPointSetStrips, StripNumber, StripOf, StripPart and LengthBefore.
        private uint Strips(uint header) => (words[header + 21] & 512) == 0 ? 0 : words[26] + words[header + 23] + 2 + words[header] * 5;
        private uint StripNumber(uint strips, float number)
        {
            if (strips == 0) return 0;
            var (whole, many) = (MathF.Floor(number), (float)words[strips]);
            var rest = whole - MathF.Floor(whole / many) * many;
            return rest >= 0 && rest < many ? Math.Min((uint)rest, words[strips] - 1) : 0;
        }
        private uint StripOf(uint strips, uint index, uint word)
        {
            if (strips == 0) return 0;
            uint low = 0, high = words[strips];
            while (low < high)
            {
                var middle = (low + high) / 2;
                if (words[strips + 1 + middle * 4 + word] > index) high = middle; else low = middle + 1;
            }
            return Math.Max(low, 1) - 1;
        }
        private (uint Knot, uint Segment, uint Knots, uint Segments) StripPart(uint header, uint strips, uint strip)
        {
            if (strips == 0) return (0, 0, words[header], words[header + 1]);
            var entry = strips + 1 + strip * 4;
            return (words[entry], words[entry + 1], words[entry + 4] - words[entry], words[entry + 5] - words[entry + 1]);
        }
        private float LengthBefore(uint header, uint segment) => segment > 0 ? Fl(words[26] + words[header + 22] + (segment - 1) * 145) : 0;

        public float[] CurveLocation(uint set, float u, float curve = 0)
        {
            var header = Header(set);
            if (header == 0 || (words[header + 11] & 8) == 0) return [set * 4 + 1, 0, 0, 0];
            var table = words[26] + words[header + 22];
            var strips = Strips(header);
            var part = StripPart(header, strips, StripNumber(strips, curve));
            if (part.Segments == 0) return [set * 4 + 1, words[header + 1], 0, 0];
            var before = LengthBefore(header, part.Segment);
            var total = LengthBefore(header, part.Segment + part.Segments) - before;
            var wrapped = part.Segments == part.Knots ? u - MathF.Floor(u) : Math.Clamp(u, 0f, 1f);
            var target = before + wrapped * total;
            uint low = part.Segment, high = part.Segment + part.Segments;
            for (var search = 0; search < 32 && low < high; search++)
            {
                var middle = (low + high) / 2;
                if (Fl(table + middle * 145) > target) high = middle; else low = middle + 1;
            }
            var segment = Math.Min(low, part.Segment + part.Segments - 1);
            var begin = segment > 0 ? Fl(table + (segment - 1) * 145) : 0;
            var span = Fl(table + segment * 145) - begin;
            return [set * 4 + 1, segment, span > 0 ? Math.Clamp((target - begin) / span, 0f, 1f) : 0, 0];
        }

        private float[] Lanes(uint column, uint index, uint width) =>
            Enumerable.Range(0, 4).Select(lane => lane < width ? Fl(column + index * width + (uint)lane) : 0f).ToArray();

        // PointSet.lsl LiberaPointSetCurvePick: 2 at u, 3 sweep (time / duration), 4 uniform over the step's spawns.
        public float[] CurvePick(uint set, uint mode, float u, float duration, float time, uint spawnIndex, uint spawnCount, float curve = 0)
        {
            var at = u;
            if (mode == 3) at = duration > 0 ? time / duration : 0;
            else if (mode == 4)
            {
                var header = Header(set);
                var part = header != 0 ? StripPart(header, Strips(header), StripNumber(Strips(header), curve)) : default;
                var spans = header != 0 && part.Segments == part.Knots ? (float)spawnCount : spawnCount - 1f;
                at = spans > 0 && spawnIndex < spawnCount ? spawnIndex / spans : 0;
            }
            return CurveLocation(set, at, curve);
        }

        // LiberaPointSetRead: the built-in columns, then 6 Binormal and 7 Scale.
        public float[] Read(float[] location, uint column)
        {
            if (column <= 5) return ReadColumn(location, column);
            var zero = new float[4];
            var packed = (uint)location[0];
            var domain = packed % 4;
            var header = Header(packed / 4);
            if (column > 7 || header == 0 || domain > 1) return zero;
            var index = (uint)location[1];
            if (index >= words[header + domain]) return zero;
            if ((words[header + 11] & 8) != 0)
            {
                var (segment, u) = (index, location[2]);
                if (domain == 0)
                {
                    var part = StripPart(header, Strips(header), StripOf(Strips(header), index, 0));
                    (segment, u) = (part.Segment + index - part.Knot, 0f);
                    if (segment >= part.Segment + part.Segments) (segment, u) = (part.Segment + part.Segments - 1, 1f);
                }
                return Curve(header, segment, u, column);
            }
            if (column == 7) return [1, 1, 1, 0];
            var normal = ReadColumn(location, 1);
            var tangent = ReadColumn(location, 2);
            return [.. Scale(Cross(normal, tangent), tangent[3]), 0];
        }

        public float[] ReadColumn(float[] location, uint column)
        {
            var zero = new float[4];
            var packed = (uint)location[0];
            var domain = packed % 4;
            var header = Header(packed / 4);
            if (header == 0 || domain > 1) return zero;
            var index = (uint)location[1];
            if (index >= words[header + domain]) return zero;
            var block = words[26];
            var width = column <= 1 ? 3u : column is 3 or 4 ? 2u : 4u;
            if (domain == 1 && column <= 4 && (words[header + 11] & 8) != 0) return Curve(header, index, location[2], column);
            var values = block + words[header + 2 + column];
            float[] value;
            if (domain == 0) value = Lanes(values, index, width);
            else
            {
                var face = block + words[header + 8] + index * 3;
                var (a, b, c) = (words[face], words[face + 1], words[face + 2]);
                var w0 = 1 - location[2] - location[3];
                var (la, lb, lc) = (Lanes(values, a, width), Lanes(values, b, width), Lanes(values, c, width));
                value = Enumerable.Range(0, 4).Select(lane => la[lane] * w0 + lb[lane] * location[2] + lc[lane] * location[3]).ToArray();
            }
            if (column == 1)
            {
                var magnitude = MathF.Sqrt(value[0] * value[0] + value[1] * value[1] + value[2] * value[2]);
                if (magnitude > 0) for (var lane = 0; lane < 3; lane++) value[lane] /= magnitude;
                value[3] = 0;
            }
            return value;
        }
    }

    internal static float F(uint word) => BitConverter.Int32BitsToSingle((int)word);

    private static void Check(int result)
    {
        if (result != 0) throw new InvalidOperationException("Native call failed: " + result);
    }

    private static void Expect(Action action, string message)
    {
        try { action(); }
        catch (Exception error) when (error.Message.Contains(message, StringComparison.Ordinal) ||
            error is GpuValidationException validation && validation.Diagnostics.Any(d => d.Message.Contains(message, StringComparison.Ordinal))) { return; }
        throw new InvalidOperationException("Expected an error containing: " + message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, int step, uint[]? output, uint capacity, out uint words);
}
