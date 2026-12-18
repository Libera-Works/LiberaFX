using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

// #270: counts what the converter IR passes do (docs/design/vm-speed.md, "Converter IR"). Compiles every particle
// sample, every game effect template and the benchmark and comparison fixtures, and prints per group the programs, the
// instructions, CODE words, value words, constant words, particle attribute reads and program bytes before and after
// the passes. Usage: --vm-ir-report <new scratch folder> (the fixture writers need a folder).
internal static class VmIrReportTool
{
    private sealed class Totals
    {
        public int Programs, Optimized, Nodes, InstructionsBefore, InstructionsAfter, CodeBefore, CodeAfter, ValuesBefore,
            ValuesAfter, ConstantsBefore, ConstantsAfter, ReadsBefore, ReadsAfter,
            Merged, Shared, Removed, MayFail, Moves, MovesGone, DryGone, PlainMoves, PlainMovesGone, PlainDryGone, PlainInstructions;
        public long BytesBefore, BytesAfter;

        public void Add(VfxIrReport report)
        {
            Programs++;
            if (report.Optimized) Optimized++;
            Nodes += report.Nodes;
            InstructionsBefore += report.InstructionsBefore; InstructionsAfter += report.InstructionsAfter;
            CodeBefore += report.CodeWordsBefore; CodeAfter += report.CodeWordsAfter;
            ValuesBefore += report.ValueWordsBefore; ValuesAfter += report.ValueWordsAfter;
            ConstantsBefore += report.ConstantWordsBefore; ConstantsAfter += report.ConstantWordsAfter;
            ReadsBefore += report.AttributeReadsBefore; ReadsAfter += report.AttributeReadsAfter;
            BytesBefore += report.BytesBefore; BytesAfter += report.BytesAfter;
            Merged += report.MergedReads; Shared += report.SharedValues; Removed += report.RemovedUnused;
            MayFail += report.UnusedMayFail;
            Moves += report.ConstantMoves; MovesGone += report.ConstantMovesGone; DryGone += report.DryInstructionsGone;
            if (!report.Optimized)
            {
                PlainMoves += report.ConstantMoves; PlainMovesGone += report.ConstantMovesGone;
                PlainDryGone += report.DryInstructionsGone; PlainInstructions += report.InstructionsBefore;
            }
        }

        public string Row(string name) =>
            $"{name},{Programs},{Optimized},{Nodes},{InstructionsBefore},{InstructionsAfter},{CodeBefore},{CodeAfter}," +
            $"{ValuesBefore},{ValuesAfter},{ConstantsBefore},{ConstantsAfter},{ReadsBefore},{ReadsAfter},{BytesBefore},{BytesAfter}," +
            $"{Merged},{Shared},{Removed},{MayFail},{Moves},{MovesGone},{DryGone},{PlainInstructions},{PlainMoves},{PlainMovesGone},{PlainDryGone}";
    }

    // --vm-ir-variants <folder> <name>...: each sample's graph is made once and compiled with LIBERAFX_IR_PASSES 0, 1 and
    // unset (all), into <folder>/<passes>/<name>.lfxp, so the packages differ only by the passes (ids are the same).
    public static void Variants(string directory, IEnumerable<string> names)
    {
        foreach (var name in names)
        {
            var graph = ParticleSamples.Create(name);
            foreach (var passes in new[] { "0", "1", "all" })
            {
                Environment.SetEnvironmentVariable("LIBERAFX_IR_PASSES", passes == "all" ? null : passes);
                Directory.CreateDirectory(Path.Combine(directory, passes));
                File.WriteAllBytes(Path.Combine(directory, passes, name + ".lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            }
        }
        Environment.SetEnvironmentVariable("LIBERAFX_IR_PASSES", null);
    }

    public static void Run(string directory)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_IR_COLUMNS") is { Length: > 0 })
        {
            // Per optimized program: estimated batch columns now and with column reuse, and the chunk width each allows.
            static int Width(int columns) { var lanes = 32; while (lanes * 2 <= 1024 && columns * lanes * 2 * 4 <= 256 * 1024) lanes *= 2; return lanes; }
            void Columns(string name, Action compile)
            {
                using (VfxProgram.CollectIrReports(report =>
                {
                    if (report.Optimized && report.InstructionsAfter > 0)
                        Console.WriteLine($"{name},{report.InstructionsAfter},{report.BatchColumns},{Width(report.BatchColumns)}," +
                                          $"{report.BatchColumnsReused},{Width(report.BatchColumnsReused)}");
                })) compile();
            }
            Console.WriteLine("program,instructions,columns,width,columns_reused,width_reused");
            foreach (var name in ParticleSamples.Names)
                Columns(name, () => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleSamples.Create(name))));
            Columns("benchmark", () => ParticleBenchmarkFixtures.Write(Path.Combine(directory, "bench")));
            Columns("comparison", () => EngineComparisonFixtures.Write(Path.Combine(directory, "comparison")));
            return;
        }
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new scratch folder.");
        Console.WriteLine("group,programs,optimized,nodes,instructions_before,instructions_after,code_words_before," +
            "code_words_after,value_words_before,value_words_after,constant_words_before,constant_words_after," +
            "attribute_reads_before,attribute_reads_after,bytes_before,bytes_after,merged_reads,shared_values," +
            "removed_unused,unused_may_fail,constant_moves,constant_moves_gone_if_optimized,instructions_gone_if_optimized," +
            "unoptimized_instructions,unoptimized_constant_moves,unoptimized_moves_gone_if_optimized,unoptimized_gone_if_optimized");
        var all = new Totals();
        void Group(string name, Action compile)
        {
            var totals = new Totals();
            using (VfxProgram.CollectIrReports(report => { totals.Add(report); all.Add(report); })) compile();
            Console.WriteLine(totals.Row(name));
        }
        foreach (var name in ParticleSamples.Names)
            Group("sample:" + name, () => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleSamples.Create(name))));
        foreach (var name in GameEffectTemplates.Names)
            Group("template:" + name, () => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                GameEffectTemplates.Create(name, duration: GameEffectTemplates.DefaultDuration(name)))));
        Group("fixtures:benchmark", () => ParticleBenchmarkFixtures.Write(Path.Combine(directory, "bench")));
        Group("fixtures:comparison", () => EngineComparisonFixtures.Write(Path.Combine(directory, "comparison")));
        Console.WriteLine(all.Row("all"));
    }
}
