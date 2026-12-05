using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// Ribbon Field (#82 M3): a CPU particle reads how close it is to another CPU
// system's birth-ordered particle chain, compiled and executed natively.
internal static class RibbonFieldTests
{
    public static void Run()
    {
        var author = Definition("CpuParticleRibbonField");
        Require(!author.IsInternalRuntime && Definition("CpuParticleRibbonFieldScalar").IsInternalRuntime &&
            GraphNodeDefinition.AuthoringCore.Contains(author), "Ribbon Field is an author node lowered to a hidden runtime read.");
        var graph = Create("Ribbon");
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(SpawnableGroupPackage.Compile(graph).CpuPrograms.SequenceEqual(package.CpuPrograms), "Ribbon Field lowering is deterministic.");
        foreach (var (source, expected) in new[] { ("Missing", "matches 0"), ("Sparks", "not its own") })
        {
            try { SpawnableGroupPackage.Compile(Create(source)); throw new InvalidOperationException("Invalid ribbon source accepted: " + source); }
            catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal)) { }
        }
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var create = Export<CreateHost>("libra_spawnable_host_create");
            var advance = Export<Advance>("libra_spawnable_host_advance");
            var release = Export<Release>("libra_spawnable_host_release");
            var count = Export<Count>("libra_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libra_spawnable_host_cpu_particle_at");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(80);
            try
            {
                Check(advance(host, 0, 0));
                Check(advance(host, .1, .1));
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                Check(count(host, sparks, out var alive));
                Require(alive == 2, "Both sparks are alive.");
                var seen = 0;
                for (uint index = 0; index < alive; ++index)
                {
                    Check(particle(host, sparks, index, memory));
                    var id = Marshal.ReadInt64(memory);
                    double Lane(int lane) => BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 32 + lane * 8));
                    var (influence, inside, distance, along) = (Lane(0), Lane(1), Lane(2), Lane(3));
                    if (id == 1)
                    {
                        // (2.5, 2.5, 2.5) lies on the ribbon (1,1,1)→(4,4,4), halfway along it.
                        Require(inside == 1 && Math.Abs(influence - 1) < 1e-9 && Math.Abs(distance) < 1e-9 && Math.Abs(along - .5) < 1e-9,
                            $"A spark on the ribbon reads full influence halfway along: {influence} {inside} {distance} {along}");
                        seen |= 1;
                    }
                    else if (id == 2)
                    {
                        // (5, 5, 5) is √3 from the ribbon end, outside Radius 1.
                        Require(inside == 0 && influence == 0 && Math.Abs(distance - 1) < 1e-9,
                            $"A spark outside Radius reads no influence and Radius as distance: {influence} {inside} {distance}");
                        seen |= 2;
                    }
                }
                Require(seen == 3, "Both sparks were inspected.");
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        }
        finally { NativeLibrary.Free(library); }
        VerifySample();
        Console.WriteLine("Ribbon Field: lowering, source validation, native start-of-frame proximity and the CpuRibbonGlow sample passed.");
    }

    // CpuRibbonGlow: sparks near the stream are brighter than sparks far from it.
    private static void VerifySample()
    {
        var graph = LiberaFx.Services.Samples.ParticleSamples.Create("CpuRibbonGlow");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var advance = Export<Advance>("libra_spawnable_host_advance");
            var count = Export<Count>("libra_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libra_spawnable_host_cpu_particle_at");
            Check(Export<CreateHost>("libra_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(80);
            try
            {
                for (var frame = 0; frame <= 60; ++frame) Check(advance(host, frame / 60d, frame == 0 ? 0 : 1 / 60d));
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                Check(count(host, sparks, out var alive));
                double near = 0, far = double.MaxValue;
                for (uint index = 0; index < alive; ++index)
                {
                    Check(particle(host, sparks, index, memory));
                    double Read(int offset) => BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, offset));
                    var (x, z, alpha) = (Read(8), Read(24), Read(56));
                    var fromStream = Math.Sqrt(x * x + z * z);
                    if (fromStream < .2) near = Math.Max(near, alpha);
                    else if (fromStream > 1.5) far = Math.Min(far, alpha);
                }
                Require(alive > 20 && near > .5 && far < .2, $"Sparks near the stream glow ({near}) and far sparks stay dim ({far}).");
            }
            finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libra_spawnable_host_release")(host)); }
        }
        finally { NativeLibrary.Free(library); }
    }

    // "Ribbon": four particles at (k, k, k), k = 1..4, joined in birth order.
    // "Sparks": two particles at (2.5k, 2.5k, 2.5k) whose Color records the
    // Ribbon Field outputs (influence, inside, distance, position along).
    private static GraphSnapshot Create(string source)
    {
        var ribbon = System("Ribbon", 4, (spawn, output, nodes, edges) =>
        {
            var id = Node("CpuParticleId");
            var position = Node("ScalarToVector3");
            nodes.AddRange([id, position]);
            edges.AddRange([new(id.Id, position.Id, "a", "value"), new(position.Id, output.Id, "position")]);
        }, null);
        var sparks = System("Sparks", 2, (spawn, output, nodes, edges) =>
        {
            var id = Node("CpuParticleId");
            var scale = Node("Multiply", Parameter("b", "float", 2.5d));
            var position = Node("ScalarToVector3");
            nodes.AddRange([id, scale, position]);
            edges.AddRange([new(id.Id, scale.Id, "a", "value"), new(scale.Id, position.Id, "a"), new(position.Id, output.Id, "position")]);
        }, (update, output, nodes, edges) =>
        {
            var field = Node("CpuParticleRibbonField", Parameter("source", "string", source), Parameter("radius", "float", 1d));
            var rgba = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            nodes.AddRange([field, rgba, color]);
            edges.AddRange([new(field.Id, rgba.Id, "r", "influence"), new(field.Id, rgba.Id, "g", "inside"),
                new(field.Id, rgba.Id, "b", "distance"), new(field.Id, rgba.Id, "a", "along"),
                new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        });
        return new GraphSnapshot([ribbon, sparks], []);
    }

    private delegate void StageEdit(GraphNodeSnapshot stage, GraphNodeSnapshot output, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges);

    private static GraphNodeSnapshot System(string name, int burst, StageEdit spawnEdit, StageEdit? updateEdit)
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", burst)) with
        {
            Name = name, ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        GraphNodeSnapshot Edit(GraphNodeSnapshot stage, StageEdit edit, string[] replaced)
        {
            var graph = stage.ChildGraph!;
            var output = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var nodes = graph.Nodes.ToList();
            var edges = graph.Connections.Where(edge => !(edge.TargetNodeId == output.Id && replaced.Contains(edge.TargetPortId))).ToList();
            edit(stage, output, nodes, edges);
            return stage with { ChildGraph = graph with { Nodes = nodes, Connections = edges } };
        }
        var zero = new[] { "position", "velocity" };
        return system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    // Still particles: Spawn writes position and leaves velocity unconnected (zero).
                    "CpuParticleSpawn" => Edit(node, spawnEdit, zero),
                    "CpuParticleUpdate" => Edit(node, updateEdit ?? ((_, _, _, _) => { }), updateEdit is null ? [] : ["color", "position", "velocity"]),
                    "CpuParticleSpriteDraw" => node with { Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native ribbon field operation failed: " + result);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
