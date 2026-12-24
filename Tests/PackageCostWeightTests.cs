using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #251 (docs/design/thread-provider.md §6b): the compiler writes a static cost weight into every package (header flag
// 128, of the lowered graph) in the runtime's work-estimate unit; the effect world orders effects by it until it has measured them.
// liberafx_thread_provider_tests checks, with the CpuFountain-N fixtures, that the weight it reads back is the one in
// CpuFountain-N.weight and reaches the scheduler (EffectStatistics::scheduleWeight).
// --package-cost-weight
internal static class PackageCostWeightTests
{
    public static void Run()
    {
        var fountain = ParticleSamples.Create("CpuFountain");
        var package = SpawnableGroupPackage.Compile(fountain);
        Require(package.CostWeight > 0, "Every compiled package carries a cost weight.");
        var system = fountain.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var capacity = (ulong)CpuParticleCompilation.Parameter(system, "capacity").GetInt32();
        Require(package.CostWeight >= capacity, $"A CPU system weighs at least its capacity ({package.CostWeight} < {capacity}).");
        var doubled = fountain with { Nodes = fountain.Nodes.Select(node => node.Id != system.Id ? node : node with
        {
            Parameters = (node.Parameters ?? []).Where(p => p.Id != "capacity")
                .Append(new("capacity", "int", System.Text.Json.JsonSerializer.SerializeToElement((int)capacity * 2))).ToArray()
        }).ToArray() };
        Require(PackageCostWeight.Of(doubled) > package.CostWeight, "More capacity weighs more.");
        // How a graph is arranged is no work: the comment frames and named reroutes of a graph in blocks (#358).
        var blocks = ParticleSamples.Create(ParticleSamples.DroneShowBreakName);
        Require(SpawnableGroupPackage.Compile(blocks).CostWeight == SpawnableGroupPackage.Compile(GraphSnapshot.WithoutArrangement(blocks)).CostWeight,
            "A graph in blocks must weigh what it weighs without them.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(SpawnableGroupPackageBinary.Deserialize(bytes).CostWeight == package.CostWeight, "The weight round-trips.");
        var none = SpawnableGroupPackageBinary.Serialize(package with { CostWeight = 0 });
        Require(none.Length == bytes.Length - sizeof(ulong) && SpawnableGroupPackageBinary.Deserialize(none).CostWeight == 0,
            "Without a weight the flag and its 8 bytes are left out.");
        // The C ABI statistics (LiberaEffectStatistics.scheduleWeight) and the MCP report carry it to the user.
        var report = EffectStatisticsMeasurement.Measure(fountain, TestEnvironment.NativeLibrary(), 0.1);
        Require(report.Last.ScheduleWeight == package.CostWeight && report.Last.ScheduleWork > 0,
            $"The native statistics carry the weight ({report.Last.ScheduleWeight}, work {report.Last.ScheduleWork}).");
        var json = System.Text.Json.JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(report));
        Require(json.Contains($"\"Weight\":{package.CostWeight}") || json.Contains($"\"weight\":{package.CostWeight}"),
            "libera_statistics reports the weight: " + json[..Math.Min(json.Length, 400)]);
        Console.WriteLine($"PASS package cost weight (CpuFountain {package.CostWeight}, capacity {capacity})");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
