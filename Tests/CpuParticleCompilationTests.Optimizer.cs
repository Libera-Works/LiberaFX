using System.Buffers.Binary;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

public static partial class CpuParticleCompilationTests
{
    // #145: every CPU system ends with its Rotation / Orientation channels (8 bytes); the binary optimizer must step
    // over them, or the second system is read from the wrong place.
    private static void VerifyMultiSystemBinaryOptimization()
    {
        var graph = CreateFusableLifetimeFadeGraph();
        var second = CreateFusableLifetimeFadeGraph().Nodes.Single(Cpu);
        Require(graph.Nodes.All(node => node.Id != second.Id), "The second CPU system must be a separate node.");
        var twoSystems = graph with { Nodes = [.. graph.Nodes, second with { Name = second.Name + " 2", X = second.X + 400 }] };
        var source = SpawnableGroupPackage.Compile(twoSystems, options: new VfxCompileOptions { OptimizeCpuParticleKernels = false });
        Require(BinaryPrimitives.ReadInt32LittleEndian(source.CpuPrograms.AsSpan(4)) == 2, "The fixture must hold two CPU systems.");
        var fromSource = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(twoSystems));
        var fromBinary = CpuParticleBinaryOptimizer.OptimizePackage(SpawnableGroupPackageBinary.Serialize(source));
        Require(fromBinary.SequenceEqual(fromSource),
            "Optimization from the binary must match optimization from the source with two CPU systems.");
        Require(CpuParticleBinaryOptimizer.OptimizePackage(fromBinary).SequenceEqual(fromBinary),
            "Optimizing a two-system binary again must change nothing.");
    }
}
