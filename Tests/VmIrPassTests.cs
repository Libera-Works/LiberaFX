using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

// #270: the converter IR passes (docs/design/vm-speed.md, "Converter IR: built"). They run on distribution CPU
// particle stages only, every pass does work on a sample built from modules, the programs they do not run on are
// written unchanged, and the result does not depend on anything but the graph. Bit identity at run time is measured
// with liberafx_particle_phase_benchmarks --checksum (the design note gives the run).
internal static class VmIrPassTests
{
    public static void Run()
    {
        var graph = ParticleSamples.Create("ReferenceRainSnow");
        var reports = new List<VfxIrReport>();
        byte[] Compile()
        {
            using (VfxProgram.CollectIrReports(reports.Add))
                return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        }
        var first = Compile();
        var optimized = reports.Where(report => report.Optimized).ToArray();
        var plain = reports.Where(report => !report.Optimized).ToArray();
        if (optimized.Length == 0 || plain.Length == 0)
            throw new InvalidOperationException("ReferenceRainSnow must compile optimized CPU stages and other programs.");
        if (optimized.Sum(report => report.MergedReads) == 0 || optimized.Sum(report => report.SharedValues) == 0 ||
            optimized.Sum(report => report.RemovedUnused) == 0 || optimized.Sum(report => report.UnusedMayFail) == 0)
            throw new InvalidOperationException("Every IR pass must act on ReferenceRainSnow (merged reads, shared values, removed and kept unused results).");
        if (optimized.Any(report => report.InstructionsAfter + report.MergedReads + report.SharedValues + report.RemovedUnused !=
                                    report.InstructionsBefore || report.CodeWordsAfter > report.CodeWordsBefore))
            throw new InvalidOperationException("Each removed instruction must be one the passes counted, and CODE must not grow.");
        if (plain.Any(report => report.InstructionsAfter != report.InstructionsBefore || report.BytesAfter != report.BytesBefore ||
                                report.MergedReads + report.SharedValues + report.RemovedUnused != 0))
            throw new InvalidOperationException("Programs that are not optimized (root, Render Graph) must be written unchanged.");
        reports.Clear();
        if (!Compile().AsSpan().SequenceEqual(first))
            throw new InvalidOperationException("Compiling one graph twice must give the same package.");
        Environment.SetEnvironmentVariable("LIBERAFX_IR_PASSES", "0");
        try
        {
            reports.Clear();
            Compile();
            if (reports.Any(report => report.InstructionsAfter != report.InstructionsBefore))
                throw new InvalidOperationException("LIBERAFX_IR_PASSES=0 must run no pass.");
        }
        finally { Environment.SetEnvironmentVariable("LIBERAFX_IR_PASSES", null); }
        Console.WriteLine($"IR passes: {optimized.Length} stage programs, {optimized.Sum(r => r.InstructionsBefore)} -> " +
                          $"{optimized.Sum(r => r.InstructionsAfter)} instructions.");
    }
}
