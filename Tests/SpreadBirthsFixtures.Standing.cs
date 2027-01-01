using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// #624: standing-births.lfxp has the cpu and the gpu system of spread-births.lfxp without an Emitter Matrix, so they stand still. The place of a
// particle on its way of 2 m/s along Z tells its age. standing-births-fixed.lfxp is the same with a 60 Hz fixed step. The .txt files have the ids. Engine checks: Tests/Engines/standing_births.py.
internal static partial class SpreadBirthsFixtures
{
    private static void WriteStanding(string directory)
    {
        GraphNodeSnapshot[] systems = [Cpu("cpu", 1000, false), Gpu()];
        var graph = RibbonTestGraphs.Direct(new GraphSnapshot(systems, []));
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "standing-births.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllBytes(Path.Combine(directory, "standing-births-fixed.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with { FixedStepRate = FixedRate })));
        foreach (var name in new[] { "standing-births.txt", "standing-births-fixed.txt" })
            File.WriteAllLines(Path.Combine(directory, name), systems.Select(system => $"{system.Name} {system.Id:D}"));

        // #346: timed-births.lfxp has the same two with an end and a train of bursts: 10 births of the rate, and 3 times 5 from 0.02 s on.
        GraphNodeSnapshot[] timed = [.. systems.Select(system => EmissionTimingTests.Timed(system,
            [("value", 5), (BurstTiming.Delay, .02), (BurstTiming.Interval, .05), (BurstTiming.Repeats, 3)], [("rate", 100), (BurstTiming.Duration, .1)]))];
        var both = RibbonTestGraphs.Direct(new GraphSnapshot(timed, []));
        GraphValidator.ValidateDocument(both);
        File.WriteAllBytes(Path.Combine(directory, "timed-births.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(both)));
        File.WriteAllLines(Path.Combine(directory, "timed-births.txt"), timed.Select(system => $"{system.Name} {system.Id:D}"));
    }
}
