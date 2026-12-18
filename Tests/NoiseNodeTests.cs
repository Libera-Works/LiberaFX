using System.Numerics;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;


// #166 CPU noise nodes and the Noise Force module, on the native runtime: a CPU particle whose Update sets
// Position = Curl Noise(Position) moves every particle to exactly the GPU reference value (GpuNoise, the C# twin of
// GpuSupport.lsl); the Noise Force module compiles, swirls a fountain and is deterministic.
internal static class NoiseNodeTests
{
    public static void Run()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size * 1024);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");

            // Frames 0..last; per frame the particles by id.
            List<Dictionary<ulong, Vector3>> Play(GraphSnapshot graph, int last)
            {
                GraphValidator.ValidateDocument(graph);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                try
                {
                    var key = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
                    var frames = new List<Dictionary<ulong, Vector3>>();
                    for (var frame = 0; frame <= last; ++frame)
                    {
                        Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                        Check(count(host, key, out var alive));
                        var particles = new Dictionary<ulong, Vector3>();
                        for (var index = 0u; index < alive; ++index)
                        {
                            Check(particle(host, key, index, memory));
                            particles[(ulong)Marshal.ReadInt64(memory)] = new((float)CpuParticleSnapshotLayout.Lane(memory, 0),
                                (float)CpuParticleSnapshotLayout.Lane(memory, 1), (float)CpuParticleSnapshotLayout.Lane(memory, 2));
                        }
                        frames.Add(particles);
                    }
                    return frames;
                }
                finally { Check(release(host)); }
            }

            // 1. Position = Curl Noise(Position, seed 5, 3 octaves, gain 0.5): each step is Core's Curl Noise node called once.
            var curlFrames = Play(EditUpdate((input, output, nodes, edges) =>
            {
                var curl = Node("CurlNoise", ("seed", "float", 5d), ("octaves", "float", 3d), ("gain", "float", .5));
                nodes.Add(curl);
                edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "position");
                edges.Add(new(input.Id, curl.Id, "position", "position"));
                edges.Add(new(curl.Id, output.Id, "position", "value"));
            }), 20);
            var compared = 0;
            var worst = 0f;
            for (var frame = 1; frame < curlFrames.Count; ++frame)
                foreach (var (id, before) in curlFrames[frame - 1])
                {
                    if (!curlFrames[frame].TryGetValue(id, out var after)) continue;
                    var expected = CoreValues.CurlNoise(before, 5, 3, .5f);
                    worst = MathF.Max(worst, (after - expected).Length());
                    ++compared;
                }
            Require(compared > 50 && worst < 2e-6f, $"The CPU VM steps are Core's Curl Noise: {compared} steps, worst {worst:G4}.");
            Console.WriteLine($"  CPU VM Curl Noise = Core node over {compared} particle steps (worst {worst:G3})");

            // 2. Noise Force module: compiles, moves particles away from the plain fountain, same result twice.
            Require(CpuParticleModuleLibrary.TryCreate(CpuParticleModuleLibrary.NoiseForceId, out var noiseForce) &&
                noiseForce.Graph.Nodes.Any(node => node.Kind.Value == "CurlNoise"), "Noise Force is a standard module built on Curl Noise.");
            GraphSnapshot WithNoiseForce(double strength) => EditUpdate((input, output, nodes, edges) =>
            {
                var group = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.GraphGroup, noiseForce.Name, 300, 300, "Float",
                    GraphPortCategory.Parameter, ChildGraph: noiseForce.Graph, GroupAsset: new GroupAssetReference(noiseForce.Id, noiseForce.Revision, false));
                string In(string name) => GroupBoundarySchema.InputPortId(noiseForce.Graph.Nodes.Single(node => node.Name == name &&
                    node.Kind.Value is "GroupInputVector3" or "GroupInputFloat").Id);
                var velocityOut = GroupBoundarySchema.OutputPortId(noiseForce.Graph.Nodes.Single(node => node.Kind.Value == "GroupOutputVector3").Id);
                var strengthValue = Node("Float", ("value", "float", strength));
                nodes.Add(group);
                nodes.Add(strengthValue);
                var velocityEdge = edges.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "velocity");
                edges.Remove(velocityEdge);
                edges.Add(new(velocityEdge.SourceNodeId, group.Id, In("Velocity"), velocityEdge.SourcePortId));
                edges.Add(new(input.Id, group.Id, In("Position"), "position"));
                edges.Add(new(input.Id, group.Id, In("Delta"), "stepDelta"));
                edges.Add(new(strengthValue.Id, group.Id, In("Strength"), null));
                edges.Add(new(group.Id, output.Id, "velocity", velocityOut));
            });
            static double Spread(Dictionary<ulong, Vector3> frame) =>
                frame.Values.Average(p => Math.Sqrt(p.X * p.X + p.Z * p.Z));
            var still = Play(WithNoiseForce(0), 90);
            var pushed = Play(WithNoiseForce(30), 90);
            var again = Play(WithNoiseForce(30), 90);
            Require(pushed[^1].Count > 10 && pushed[^1].Count == again[^1].Count &&
                pushed[^1].All(item => again[^1].TryGetValue(item.Key, out var other) && other == item.Value),
                "Noise Force is deterministic: the same effect plays the same positions.");
            var moved = pushed[^1].Where(item => still[^1].ContainsKey(item.Key))
                .Average(item => (item.Value - still[^1][item.Key]).Length());
            Require(moved > .05, $"Noise Force pushes the particles off the plain fountain (mean {moved:F3} m after 1.5 s).");
            Console.WriteLine($"  Noise Force: mean offset {moved:F3} m, spread {Spread(still[^1]):F2} -> {Spread(pushed[^1]):F2} m");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            NativeLibrary.Free(library);
        }
    }

    // The CpuFountain sample with its Update graph edited.
    private static GraphSnapshot EditUpdate(Action<GraphNodeSnapshot, GraphNodeSnapshot, List<GraphNodeSnapshot>, List<GraphConnectionSnapshot>> edit)
    {
        var graph = ParticleSamples.Create("CpuFountain");
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var nodes = update.ChildGraph!.Nodes.ToList();
        var edges = update.ChildGraph.Connections.ToList();
        var input = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var output = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        edit(input, output, nodes, edges);
        var newUpdate = update with { ChildGraph = update.ChildGraph with { Nodes = [.. nodes], Connections = [.. edges] } };
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != system.Id ? node : system with
            {
                ChildGraph = child with { Nodes = child.Nodes.Select(item => item.Id == update.Id ? newUpdate : item).ToArray() }
            }).ToArray()
        };
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, value.Type,
                System.Text.Json.JsonSerializer.SerializeToElement(value.Value))).ToArray());
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
