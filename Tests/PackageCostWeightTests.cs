using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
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
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(SpawnableGroupPackageBinary.Deserialize(bytes).CostWeight == package.CostWeight, "The weight round-trips.");
        var none = SpawnableGroupPackageBinary.Serialize(package with { CostWeight = 0 });
        Require(none.Length == bytes.Length - sizeof(ulong) && SpawnableGroupPackageBinary.Deserialize(none).CostWeight == 0,
            "Without a weight the flag and its 8 bytes are left out.");
        // The C ABI statistics (LiberaEffectStatistics.scheduleWeight) and the MCP report carry it to the user.
        if (new[] { "LIBERAFX_NATIVE_TEST_LIBRARY", "LIBERAFX_PREVIEW_NATIVE_LIBRARY" }
                .Select(Environment.GetEnvironmentVariable).FirstOrDefault(path => !string.IsNullOrEmpty(path)) is { } library)
        {
            var report = EffectStatisticsMeasurement.Measure(fountain, library, 0.1);
            Require(report.Last.ScheduleWeight == package.CostWeight && report.Last.ScheduleWork > 0,
                $"The native statistics carry the weight ({report.Last.ScheduleWeight}, work {report.Last.ScheduleWork}).");
            var json = System.Text.Json.JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(report));
            Require(json.Contains($"\"Weight\":{package.CostWeight}") || json.Contains($"\"weight\":{package.CostWeight}"),
                "libera_statistics reports the weight: " + json[..Math.Min(json.Length, 400)]);
        }
        else Console.WriteLine("  (no native library set: the statistics check is skipped)");
        Console.WriteLine($"PASS package cost weight (CpuFountain {package.CostWeight}, capacity {capacity})");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
