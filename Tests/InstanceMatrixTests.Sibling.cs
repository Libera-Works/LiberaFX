using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #273 (docs/design/spawn-output-matrix.md): a Group Output (Matrix) hands the expiring instance's matrix to the
// sibling it spawns on Destroy, into that sibling's Instance Matrix pin.
internal static partial class InstanceMatrixTests
{
    private static (GraphSnapshot Graph, GraphNodeSnapshot Launch, GraphNodeSnapshot Burst) Launched()
    {
        var start = Node("OnStart");
        var end = Node("Transform", ("position", new[] { 3.0, 0.0, 4.0 }));
        var output = Node(SpawnInputMatrixLowering.OutputKindName);
        var launch = Node("SpawnableGroup") with
        {
            ChildGraph = new([Node("LifeTime", ("seconds", 0.05)), end, output], [new(end.Id, output.Id, "a", "value")])
        };
        var burst = Node("SpawnableGroup") with { ChildGraph = new([Node("LifeTime", ("seconds", 2.0))], []) };
        return (new GraphSnapshot([start, launch, burst],
        [
            new(start.Id, launch.Id, "spawn", "then"),
            new(launch.Id, burst.Id, "spawn", "destroy"),
            new(launch.Id, burst.Id, InstanceMatrixLowering.PortId, SpawnableGroupSchema.OutputPortId(output.Id))
        ]), launch, burst);
    }

    private static void VerifySiblingMatrix()
    {
        var (graph, launch, burst) = Launched();
        GraphValidator.Validate(graph);
        var lowered = OwnerMatrixLowering.Lower(graph);
        Require(!All(lowered).Any(node => SpawnInputMatrixLowering.IsOutputNode(node.Kind)) &&
                lowered.Nodes.Single(node => node.Id == launch.Id).ChildGraph!.Nodes.Count(node => node.Kind.Value == "SpawnOutputVector4") == 4,
            "A Group Output (Matrix) becomes four Group Output (Vector4) rows.");
        Require(lowered.Connections.Count(edge => edge.SourceNodeId == launch.Id && edge.TargetNodeId == burst.Id &&
                edge.SourcePortId != "destroy") == 4 && Inputs(lowered, burst.Id).Length == 4,
            "The matrix travels row to row into the burst's Instance Matrix rows.");

        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.Templates.Single(item => item.ContainerId == burst.Id).InstanceMatrixInput is not null,
            "The burst records its Instance Matrix rows.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);

        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var next = Export<NextEvent>("libera_spawnable_host_next_event");
        var matrix = Export<InstanceMatrix>("libera_spawnable_host_instance_matrix");
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var handle), "create");
        try
        {
            var bursts = new List<ulong>();
            for (var frame = 0; frame < 12 && bursts.Count == 0; frame++)
            {
                Check(advance(handle, frame / 60.0, frame == 0 ? 0 : 1 / 60.0), $"advance {frame}");
                while (true)
                {
                    Check(next(handle, out var item, out var has), "next event");
                    if (has == 0) break;
                    if (item.Kind == 1 && new Guid(item.Container, bigEndian: true) == burst.Id) bursts.Add(item.Instance);
                }
            }
            Require(bursts.Count == 1, $"The launch's Destroy spawns one burst ({bursts.Count}).");
            var values = new double[16];
            Check(matrix(handle, burst.Id.ToByteArray(true), bursts[0], values), "burst instance matrix");
            Require(Math.Abs(values[3] - 3) < 1e-6 && Math.Abs(values[7]) < 1e-6 && Math.Abs(values[11] - 4) < 1e-6 && values[0] == 1,
                $"The burst's Instance Matrix is the launch's end point ({string.Join(", ", values)}).");
        }
        finally { Check(release(handle), "release"); }
    }
}
