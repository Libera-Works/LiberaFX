using System.Collections.Concurrent;
using System.Globalization;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2.3): what a further pass over Pyxis would take out of the programs of the bundled samples. It counts on copies of the
/// programs as the targets write them and changes nothing. A calculation is an instruction that is no number, no read, no lane and no effect.
/// Usage: <c>--pyxis-count [table.csv]</c>, one line per program in the table.
/// </summary>
internal static class PyxisCount
{
    private sealed record Counted(string Sample, string Target, string Name, int Instructions, int Calculations, int Unread, int Equal, int Neutral, int Fold, int FoldExact, int FoldFixed,
        int Step, int StepRead, int StepStrict, int StepStrictRead, int StepOfDraw, int Wide, int UnreadLanes)
    {
        public static string Head => "sample,target,name," + string.Join(',', Columns);
        public static readonly string[] Columns = ["instructions", "calculations", "unread", "equal", "neutral", "fold", "fold_exact", "fold_if_numbers_fixed",
            "step", "step_read", "step_strict", "step_strict_read", "draw", "calculations_with_lanes", "with_unread_lanes"];
        public int[] Numbers => [Instructions, Calculations, Unread, Equal, Neutral, Fold, FoldExact, FoldFixed, Step, StepRead, StepStrict, StepStrictRead, StepOfDraw, Wide, UnreadLanes];
    }

    // The state of the host or of an event: the catalogue has no flag for them, and no number decides them.
    private static readonly HashSet<IrOp> Host = [IrOp.PhaseTime, IrOp.CurrentPhase, IrOp.BranchTime, IrOp.Curve, IrOp.EnumSelect, IrOp.CallParameter, IrOp.CallSignal, IrOp.Logical];
    // IEEE 754 fixes the bits of these, or they only move bits.
    private static readonly HashSet<IrOp> Exact = [IrOp.Add, IrOp.Subtract, IrOp.Multiply, IrOp.Divide, IrOp.Min, IrOp.Max, IrOp.Abs, IrOp.Floor, IrOp.Ceil, IrOp.Clamp, IrOp.Saturate, IrOp.Sign,
        IrOp.Select, IrOp.Compose, IrOp.GreaterThan, IrOp.LessThan, IrOp.Move, IrOp.Broadcast, IrOp.Resize, IrOp.Mask, IrOp.Int32ToFloat];
    // Another number for each particle, or for each point.
    private static bool OfParticle(string uniform) => uniform is "particleId" or "spawnIndex" || uniform.Contains("birth", StringComparison.OrdinalIgnoreCase) ||
        uniform.StartsWith("topologyInput", StringComparison.Ordinal) || uniform is "ribbonTangent" || uniform.StartsWith("clock", StringComparison.Ordinal);
    // A particle that is born within the step has its own part of it, and its own place on the way of the emitter.
    private static bool OfBirth(string uniform) => uniform is "deltaTime" || uniform.StartsWith("emitter", StringComparison.Ordinal);

    // Which operations a fold would take, by target.
    private static readonly ConcurrentDictionary<(string Target, IrOp Op), int> Folds = new();

    public static void Run(string? table)
    {
        var samples = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj", SearchOption.AllDirectories);
        var all = new ConcurrentBag<Counted>();
        SharedPointNames.Current = ParticleSamples.AllSharedNames; // the project of the samples
        Task.Run(() => Parallel.ForEach(samples, new ParallelOptions { MaxDegreeOfParallelism = 6 }, path =>
        {
            var written = new HashSet<string>(StringComparer.Ordinal);
            IrListing.Listener = program =>
            {
                // The compiler writes one program for several places, and again where it only looks at it.
                if (program.Program.Instructions.Count > 0 && written.Add(program.Target + program.Name + IrText.Write(program.Program, program.Names, node => node.ToString())))
                    all.Add(Count(Path.GetFileNameWithoutExtension(path), program));
            };
            try
            {
                using var stream = File.OpenRead(path);
                var project = ProjectDocumentReader.LoadAsync(stream, withHistory: false).GetAwaiter().GetResult().Graph;
                EnginePackageExport.Compile(new GroupCompilationResolver([]).Resolve(project, path) with
                {
                    ResourceIdentities = project.ResourceIdentities, TargetEngines = project.TargetEngines, SortGroups = project.SortGroups, LodLevels = project.LodLevels, AssetId = project.AssetId
                }, "sample");
            }
            finally { IrListing.Listener = null; }
        })).GetAwaiter().GetResult();
        SharedPointNames.ResetCurrent();

        Console.WriteLine("target," + "programs,samples," + string.Join(',', Counted.Columns));
        foreach (var target in all.GroupBy(item => item.Target).OrderBy(group => group.Key, StringComparer.Ordinal))
            Console.WriteLine($"{target.Key},{target.Count()},{target.Select(item => item.Sample).Distinct().Count()}," +
                string.Join(',', target.Select(item => item.Numbers).Aggregate((sum, next) => [.. sum.Zip(next, (a, b) => a + b)])));
        foreach (var target in Folds.GroupBy(item => item.Key.Target).OrderBy(group => group.Key, StringComparer.Ordinal))
            Console.WriteLine($"fold, {target.Key}: " + string.Join(", ", target.OrderByDescending(item => item.Value).Select(item => $"{item.Key.Op} {item.Value}")));
        if (table is not null)
            File.WriteAllLines(table, [Counted.Head, .. all.OrderBy(item => item.Sample, StringComparer.Ordinal).ThenBy(item => item.Target, StringComparer.Ordinal).ThenBy(item => item.Name, StringComparer.Ordinal)
                .Select(item => $"{item.Sample},{item.Target},{item.Name},{string.Join(',', item.Numbers)}")]);
    }

    private static Counted Count(string sample, IrListed listed)
    {
        var program = listed.Program.Copy();
        IrPasses.ReadLanes(program);
        var items = program.Instructions.ToArray();
        static bool IsCalculation(IrInstruction item) => !item.Is(IrFlags.Constant | IrFlags.Lane | IrFlags.NoValue | IrFlags.HasEffect | IrFlags.ReadsOutside | IrFlags.ReadsParticle) && !Host.Contains(item.Operation.Op);
        var calculations = items.Where(IsCalculation).ToArray();

        var target = listed.Target switch
        {
            // The numbers of a program that a game can set by node are parameters, and no pass runs there.
            "CPU" => items.Any(item => item.Is(IrFlags.Constant)) ? "CPU particles" : items.Any(item => item.Operation.Op == IrOp.Parameter) ? "CPU settable" : "CPU no numbers",
            "GPU" => "GPU " + listed.Name.Split(' ')[0],
            var other => other
        };
        var needed = IrPasses.ReadBy(program, IrFlags.HasEffect);
        // Where no pass runs, the target's outputs are no instructions, so what is unread is not known.
        var unread = target is "CPU settable" or "CPU no numbers" ? 0 : calculations.Count(item => !needed.Contains(item));

        HashSet<IrInstruction> Known(Func<IrInstruction, bool> number)
        {
            var known = new HashSet<IrInstruction>();
            foreach (var item in items)
                if (number(item) || IsCalculation(item) && item.Inputs.Count > 0 && item.Inputs.All(input => known.Contains(input.Value))) known.Add(item);
            return known;
        }
        var folded = Known(item => item.Is(IrFlags.Constant)).Where(IsCalculation).ToArray();
        foreach (var item in folded) Folds.AddOrUpdate((target, item.Operation.Op), 1, (_, count) => count + 1);
        var foldedFixed = Known(item => item.Is(IrFlags.Constant) || item.Operation.Op == IrOp.Parameter).Count(IsCalculation);

        // Once for each step: the calculations that read nothing of the particle, and how many of their values a particle then reads.
        (int Calculations, int Read) Step(Func<string, bool> sameForAll)
        {
            if (listed.Target != "GPU") return default;
            bool Same(IrInstruction item) => item.Operation.Op == IrOp.ReadUniform && item.Uses.Where(use => use.Kind == IrUseKind.Uniform).All(use => sameForAll(use.Name)) && item.Uses.Count == 1;
            var known = Known(item => item.Is(IrFlags.Constant) || Same(item));
            var moves = known.Where(IsCalculation).Except(folded).ToHashSet();
            return (moves.Count, items.Where(item => !moves.Contains(item)).SelectMany(item => item.Inputs).Select(input => input.Value).Where(moves.Contains).Distinct().Count());
        }
        var draw = target.Contains("Render", StringComparison.Ordinal);
        var step = Step(name => !OfParticle(name));
        var strict = Step(name => !OfParticle(name) && !OfBirth(name));

        // The lanes of a result that somebody reads, from the last reader to the first.
        var lanes = new Dictionary<IrInstruction, int>();
        for (var index = items.Length - 1; index >= 0; index--)
        {
            var item = items[index];
            var own = lanes.GetValueOrDefault(item);
            for (var input = 0; input < item.Inputs.Count; input++)
            {
                var (value, lane) = (item.Inputs[input].Value, item.Inputs[input].Lane);
                var width = Lanes(value.Type);
                var mask = lane >= 0 && listed.Target == "GPU" ? 1 << lane // an operand with a lane is one number there
                    : item.Is(IrFlags.LaneByLane) && own != 0 && width == Lanes(item.Type) && lane < 0 ? own
                    : (1 << width) - 1;
                lanes[value] = lanes.GetValueOrDefault(value) | mask;
            }
        }
        var wide = calculations.Where(item => (item.Is(IrFlags.LaneByLane) || item.Operation.Op == IrOp.Compose) && Lanes(item.Type) > 1).ToArray();
        var half = listed.Target == "GPU" ? wide.Count(item => lanes.GetValueOrDefault(item) is not 0 and var mask && int.PopCount(mask) < Lanes(item.Type)) : 0;

        var neutral = calculations.Count(Neutral);
        var before = calculations.Length;
        IrPasses.ShareEqual(program);
        return new(sample, target, listed.Name, items.Length, before, unread, before - program.Instructions.Count(IsCalculation), neutral, folded.Length, folded.Count(item => Exact.Contains(item.Operation.Op)),
            foldedFixed, draw ? 0 : step.Calculations, draw ? 0 : step.Read, draw ? 0 : strict.Calculations, draw ? 0 : strict.Read, draw ? step.Calculations : 0, listed.Target == "GPU" ? wide.Length : 0, half);

        bool Neutral(IrInstruction item)
        {
            if (item.Inputs.Count != 2) return false;
            bool Is(int input, float number) => item.Inputs[input] is var operand && operand.Value.Is(IrFlags.Constant) && Value(listed.Target, operand) is { Length: > 0 } values && values.All(value => value == number);
            bool Same(int input) => Lanes(item.Inputs[input].Value.Type) == Lanes(item.Type);
            return item.Operation.Op switch
            {
                IrOp.Add => Is(0, 0) && Same(1) || Is(1, 0) && Same(0),
                IrOp.Subtract => Is(1, 0) && Same(0),
                IrOp.Multiply => Is(0, 1) && Same(1) || Is(1, 1) && Same(0),
                IrOp.Divide => Is(1, 1) && Same(0),
                _ => false
            };
        }
    }

    // The numbers of a constant that the operand reads. GPU: aux, integer, four floats. CPU: the flags, then the words.
    private static float[] Value(string target, IrOperand operand)
    {
        var first = target switch { "GPU" => 2, "CPU" => 1, _ => 0 };
        var words = operand.Value.Words ?? [];
        var width = Math.Min(Lanes(operand.Value.Type), words.Length - first);
        if (operand.Value.Type is IrType.Int or IrType.UInt) return [.. words.Skip(target == "GPU" ? 1 : first).Take(1).Select(word => (float)unchecked((int)word))];
        return operand.Lane >= 0 && Lanes(operand.Value.Type) > 1 ? [.. words.Skip(first + operand.Lane).Take(1).Select(BitConverter.UInt32BitsToSingle)] : [.. words.Skip(first).Take(Math.Max(width, 0)).Select(BitConverter.UInt32BitsToSingle)];
    }

    private static int Lanes(IrType type) => type switch { IrType.Float2 => 2, IrType.Float3 => 3, IrType.Float4 => 4, _ => 1 };
}
