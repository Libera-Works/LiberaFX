using System.Buffers.Binary;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

public static partial class CpuParticleCompilationTests
{
    // #145: every CPU system ends with its Rotation / Orientation channels (8 bytes); distribution compilation must
    // optimize each system's kernels and keep the systems in order.
    private static void VerifyMultiSystemOptimization()
    {
        var graph = CreateLifetimeFadeGraph();
        var second = LiberaFx.Services.Assets.GroupCompilationResolver.Clone(CreateLifetimeFadeGraph(), Guid.NewGuid(), out _).Nodes.Single(Cpu);
        Require(graph.Nodes.All(node => node.Id != second.Id), "The second CPU system must be a separate node.");
        var twoSystems = graph with { Nodes = [.. graph.Nodes, second with { Name = second.Name + " 2", X = second.X + 400 }] };
        var source = SpawnableGroupPackage.Compile(twoSystems, options: new VfxCompileOptions { OptimizeCpuParticleKernels = false });
        Require(BinaryPrimitives.ReadInt32LittleEndian(source.CpuPrograms.AsSpan(4)) == 2, "The fixture must hold two CPU systems.");
        var optimized = SpawnableGroupPackage.Compile(twoSystems);
        Require(BinaryPrimitives.ReadInt32LittleEndian(optimized.CpuPrograms.AsSpan(4)) == 2,
            "Distribution compilation must keep both CPU systems.");
        Require(!optimized.CpuPrograms.SequenceEqual(source.CpuPrograms), "Distribution compilation must run its passes.");
    }
}
