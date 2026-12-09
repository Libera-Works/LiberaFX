using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaGpu.Core;

namespace LiberaFx.Tests;

// GPU particles read Point Sets (#103 phase 2): the DSL and ops, the scope table bound at compile, and
// the block the native world packs after the World Fields. A C# twin of PointSet.lsl walks that block,
// so the layout the shader reads is checked without an engine.
internal static class PointSetGpuTests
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
        // #103 carried colour: a World Field's Color output is the nearest point's colour (Float4, selector 23).
        var carried = GpuDsl.Compile("@Color = worldField(\"Body:color\", @Position);", "update", KernelStage.Update)
            .Nodes.Single(node => node.Op == GpuOp.WorldField);
        Require(carried.Type == GpuType.Float4 && carried.ComponentIndex == 23 && carried.Resource == "Body", "worldField(\"Body:color\") reads the carried colour.");

        var graph = Graph();
        var package = SpawnableGroupPackage.Compile(graph);
        Require(BitConverter.ToUInt32(package.CpuPrograms.AsSpan(0, 4)) == 10, "A GPU-only scope reading Point Sets carries CPU package v10.");
        var bound = GpuPointSetBinding.Bind(graph, PointSetTable.Extract(graph));
        var program = GpuParticleEditorService.ReadState(bound.Nodes.Single(node => node.KindDomain == "GpuParticle")).Program;
        Require(program.PointSets?.SequenceEqual([ParticleSamples.MeshSurfacePointSet]) == true, "The GPU program gets the scope's Point Set table.");
        var compiled = GpuCompiler.Compile(program);
        var instructions = compiled.RegisterKernels.SelectMany(k => k.Instructions).ToArray();
        var sampleOp = instructions.Single(i => i.Opcode == GpuInstructionOpcode.PointSetSample);
        Require(sampleOp.Aux == 0 && sampleOp.Integer0 == 1, "Point Set Sample lowers to the set index and the pick.");
        Require(instructions.Count(i => i.Opcode == GpuInstructionOpcode.PointSetRead) == 2 &&
            GpuBackendCapabilities.Unreal.Opcodes.Contains(GpuInstructionOpcode.PointSetRead), "Reads lower to op 58, which Unreal runs.");
        Require(GpuCompiler.Validate(program with { PointSets = ["Other"] }).Any(d => d.Code == "PointSetReference"),
            "A Point Set outside the table is rejected.");
        Expect(() => SpawnableGroupPackage.Compile(GraphLayers.StripLayers(graph)), "is not in the Attribute Graph");

        // The GPU workspace adds Point Set nodes on the Attribute Graph's first Point Set.
        var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        using (var vm = new LiberaFx.ViewModels.Panels.GpuWorkspaceViewModel(workspace, graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id))
        {
            vm.EnterKernel(vm.State.Program.Kernels.Single(k => k.Stage == KernelStage.Spawn).Id);
            var added = vm.Add(GpuOp.PointSetSample, GpuType.Float4);
            Require(added.Resource == ParticleSamples.MeshSurfacePointSet && added.ComponentIndex == 1 && added.Type == GpuType.Float4,
                "Point Set Sample starts on the first Point Set, surface.");
            var reader = vm.Add(GpuOp.PointSetRead, GpuType.Float3);
            Require(reader.ComponentIndex == 0 && reader.Type == GpuType.Float3, "Read Point Attributes starts on Position.");
            var info = vm.Add(GpuOp.PointSetCount, GpuType.Float);
            Require(info.Resource == ParticleSamples.MeshSurfacePointSet && info.ComponentIndex == 1, "Point Set Info starts on the triangle count.");
        }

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
                Check(gpuData(host, new byte[16], 0, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, words, size, out _));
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

            // Point Set Weight (Position.y masked at 0.01): the shader's surface and vertex picks stay on the upper half.
            var weighted = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                PointSetCompilationTests.Weighted(graph, "Position", "y", .01, .01)));
            Check(Export<Create>("libera_spawnable_host_create")(weighted, (ulong)weighted.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
            try
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, .5, .5));
                var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
                Check(gpuData(host, new byte[16], 0, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, words, size, out _));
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
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Point Sets on GPU: DSL, op validation, scope table binding, v10 package and the packed block passed.");
    }

    // Engine fixture: 64 GPU particles on the unit Sphere, Color = (normal, triangle count).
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
        // Unity binds the GPU Particle node by id.
        File.WriteAllText(Path.Combine(directory, "gpu-point-set.node.txt"),
            graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id.ToString("D"));
        // #103 Engine Mesh: the same effects on the engine's 1 m cube (each engine binds the identity to its cube).
        var gpuMesh = EngineMesh(graph);
        File.WriteAllBytes(Path.Combine(directory, "gpu-engine-mesh.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(gpuMesh)));
        var cpuMesh = EngineMesh(ParticleSamples.Create("CpuMeshSurface"));
        File.WriteAllBytes(Path.Combine(directory, "engine-mesh.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(cpuMesh)));
        File.WriteAllText(Path.Combine(directory, "engine-mesh.system.txt"),
            cpuMesh.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
        // #103 phase 5: the same GPU effect on each engine's skeletal test mesh.
        foreach (var (engine, identity) in SkeletalIdentities)
            File.WriteAllBytes(Path.Combine(directory, $"gpu-skeletal-mesh-{engine}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineMesh(graph, identity, true))));
        // Bone groups: the Unity skeletal effect weighted by the bone "Hand_L" (a mask at 0.5).
        File.WriteAllBytes(Path.Combine(directory, "gpu-skeletal-bones-unity.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            PointSetCompilationTests.Weighted(EngineMesh(graph, SkeletalIdentities.Single(item => item.Engine == "unity").Identity, true),
                "Bones", "x", .5, .5, "Hand_L"))));
        Console.WriteLine("Point Set GPU fixture written to " + directory);
    }

    public const string EngineMeshIdentity = "/Engine/BasicShapes/Cube.Cube";
    public static readonly (string Engine, string Identity)[] SkeletalIdentities =
        [("unreal", "/Engine/EngineMeshes/SkeletalCube.SkeletalCube"), ("unity", "Assets/LiberaSkeletalTest.asset"), ("godot", "res://skeletal_test.tres")];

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

    // The CpuMeshSurface Attribute Graph (Sphere) and one GPU particle that spawns on it.
    private static GraphSnapshot Graph()
    {
        var sampleGraph = ParticleSamples.Create("CpuMeshSurface");
        var layer = sampleGraph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var spawn = GpuDsl.Compile("""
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
            Program = state.Program with { Capacity = 64, InitialBurst = 64, SpawnRate = 0, Kernels = [spawn, update] }
        };
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("GpuParticle"))!;
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuSurface", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 64)], [])));
        return new GraphSnapshot([gpu, layer], []);
    }

    // PointSet.lsl in C#: the same words, the same arithmetic.
    private sealed class Reference(uint[] words)
    {
        private float Fl(uint index) => F(words[index]);
        private uint Header(uint set)
        {
            var block = words[26];
            return block == 0 || set >= words[block] ? 0 : block + 1 + set * 21;
        }

        private static uint Hash(uint x)
        {
            // GpuSupport.lsl LiberaGpuHash.
            x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
            return x;
        }
        private static float Random(uint x) => (Hash(x) >> 8) * (1f / 16777216f);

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
            if (index >= 0) picked = (uint)MathF.Floor(index) % count;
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

        private float[] Lanes(uint column, uint index, uint width) =>
            Enumerable.Range(0, 4).Select(lane => lane < width ? Fl(column + index * width + (uint)lane) : 0f).ToArray();

        public float[] Read(float[] location, uint column)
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

    private static float F(uint word) => BitConverter.Int32BitsToSingle((int)word);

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
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, uint[]? output, uint capacity, out uint words);
}
