namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #270: what the converter IR passes did to one program (docs/design/vm-speed.md, "Converter IR"). Counts before
/// the passes and after: nodes that run an instruction, CODE words, value words and constant words.
/// </summary>
public sealed record VfxIrReport(bool Optimized, int Nodes, int InstructionsBefore, int InstructionsAfter,
    int CodeWordsBefore, int CodeWordsAfter, int ValueWordsBefore, int ValueWordsAfter, int ConstantWordsBefore,
    int ConstantWordsAfter, int AttributeReadsBefore, int AttributeReadsAfter, int BytesBefore, int BytesAfter,
    int MergedReads = 0, int SharedValues = 0, int RemovedUnused = 0, int UnusedMayFail = 0,
    int ConstantMoves = 0, int ConstantMovesGone = 0, int DryInstructionsGone = 0,
    int BatchColumns = 0, int BatchColumnsReused = 0);

public sealed partial class VfxProgram
{
    [ThreadStatic] private static Action<VfxIrReport>? t_irReports;

    /// <summary>#270: reports every program this thread encodes until the result is disposed (measurement tools).</summary>
    public static IDisposable CollectIrReports(Action<VfxIrReport> sink)
    {
        var previous = t_irReports;
        t_irReports = sink;
        return new IrReportScope(previous);
    }

    private sealed class IrReportScope(Action<VfxIrReport>? previous) : IDisposable
    {
        public void Dispose() => t_irReports = previous;
    }

    // The particle attribute reads (Position .. Custom Attribute, particle operations 0x10..0x19): within one
    // evaluation every read of an attribute sees the same particle state, because Signal commands (the writes) run
    // after every value (LbCpuParticleBatchPlan.h).
    private static readonly HashSet<Guid> IrAttributeReadTypes =
        Enumerable.Range(0x10, 10).Select(CpuType).ToHashSet();

    private void ReportIr(VfxEncodeOptions options, ProgramIr ir, byte[] after)
    {
        var before = options.Optimize ? WriteIr(BuildIr(), options) : after;
        var readIds = _customInstructions.Where(item => IrAttributeReadTypes.Contains(item.TypeId)).Select(item => item.NodeId).ToHashSet();
        var reads = readIds.Count;
        var readsAfter = readIds.Count(id => ir.Plans[ir.IndexById[id]].Kind == 2);
        var (instructionsBefore, codeBefore, valuesBefore, constantsBefore) = IrCounts(before);
        var (instructionsAfter, codeAfter, valuesAfter, constantsAfter) = IrCounts(after);
        // A constant move: a Move* table operation whose source is a constant (a Float, Vector or Color node).
        static bool ConstantMove(Plan plan) => plan.Kind == 0 && plan.HasCode && plan.Op.ToString().StartsWith("Move", StringComparison.Ordinal) &&
            plan.Sources.Count == 1 && plan.Sources[0].Constant >= 0;
        var plain = BuildIr();
        var moves = plain.Plans.Count(ConstantMove);
        // What the passes would do here if this program were optimized (programs that are not: measurement only).
        var dry = BuildIr();
        RunIrPasses(dry, options);
        var movesGone = Enumerable.Range(0, plain.Plans.Length).Count(index => ConstantMove(plain.Plans[index]) && !dry.Plans[index].HasCode);
        var dryGone = plain.Plans.Count(plan => plan.HasCode) - dry.Plans.Count(plan => plan.HasCode);
        t_irReports?.Invoke(new(options.Optimize, _typedInstructions.Length, instructionsBefore, instructionsAfter,
            codeBefore, codeAfter, valuesBefore, valuesAfter, constantsBefore, constantsAfter, reads,
            readsAfter, before.Length, after.Length, ir.MergedReads, ir.SharedValues, ir.RemovedUnused, ir.UnusedMayFail,
            moves, movesGone, dryGone, IrColumns(ir, reuse: false), IrColumns(ir, reuse: true)));
    }

    // Estimate of the CPU particle batch plan's columns (LbCpuParticleBatch.cpp decodeBatch): every result block of a
    // node with code gets fresh columns, and every distinct constant source its own. With reuse, a block's columns are
    // free again after its last reader; a Signal node's inputs (commands) are read after every value, so they stay.
    private static int IrColumns(ProgramIr ir, bool reuse)
    {
        var plans = ir.Plans;
        var owners = new int[plans.Length][];
        var lastUse = Enumerable.Repeat(-1, plans.Length).ToArray();
        var constants = new HashSet<string>();
        var constantColumns = 0;
        int Owner(Operand operand) => operand.Constant >= 0 || operand.Node < 0 ? -1 : owners[operand.Node][operand.Port];
        for (var index = 0; index < plans.Length; index++)
        {
            var plan = plans[index];
            foreach (var source in plan.Sources)
            {
                if (source.Constant >= 0)
                {
                    if (!plan.HasCode) continue;
                    var constant = plan.Constants[source.Constant];
                    var key = string.Join(",", constant.Values.Select(BitConverter.DoubleToInt64Bits)) + "|" + (int)constant.Type;
                    if (constant.Pmap || constants.Add(key)) constantColumns += VmOperations.TypeWords[(int)constant.Type];
                    continue;
                }
                var owner = Owner(source);
                if (owner >= 0) lastUse[owner] = plan.Kind == 3 ? int.MaxValue : Math.Max(lastUse[owner], index);
            }
            owners[index] = plan.Outputs.Select(output => output.AliasConstant >= 0 ? -1 :
                output.AliasOperand >= 0 ? Owner(plan.Sources[output.AliasOperand]) : index).ToArray();
        }
        var live = 0;
        var peak = 0;
        var frees = new List<int>[plans.Length];
        for (var index = 0; index < plans.Length; index++)
        {
            foreach (var freed in frees[index] ?? []) live -= plans[freed].ResultWords;
            var plan = plans[index];
            if (!plan.HasCode || plan.ResultWords == 0) continue;
            live += plan.ResultWords;
            peak = Math.Max(peak, live);
            if (reuse && lastUse[index] >= index && lastUse[index] < plans.Length - 1)
                (frees[lastUse[index] + 1] ??= []).Add(index);
            else if (reuse && lastUse[index] < 0) (frees[Math.Min(index + 1, plans.Length - 1)] ??= []).Add(index);
        }
        return peak + constantColumns;
    }

    // Instructions (SMAP records with code), CODE words, value words and constant words of an LFXB stream.
    private static (int Instructions, int CodeWords, int ValueWords, int ConstantWords) IrCounts(byte[] bytes)
    {
        var nodes = (int)System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8));
        var values = (int)System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(12));
        var constants = (int)System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(16));
        var offset = HeaderSize;
        int Block() => (int)System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(offset + 4));
        offset += 8 + Block(); // NODE
        var smap = offset + 8;
        var instructions = 0;
        for (var node = 0; node < nodes; node++)
            if (System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(smap + node * 16)) != NoOffset)
                instructions++;
        offset += 8 + Block(); // SMAP
        return (instructions, Block() / 4, values, constants);
    }

    // Passes in the order of the design: each works on the data flow, never on node patterns.
    private void RunIrPasses(ProgramIr ir, VfxEncodeOptions options)
    {
        // LIBERAFX_IR_PASSES (measurement only): how many passes run, in order; 0 runs none. Unset runs all.
        var passes = int.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_IR_PASSES"), out var limit) ? limit : int.MaxValue;
        var pinned = IrPinnedNodes(ir, options);
        if (passes >= 1) MergeRepeatedReads(ir, pinned);
        if (passes >= 2)
        {
            ShareCommonValues(ir, pinned);
            RemoveUnusedResults(ir, pinned);
        }
    }

    // Nodes whose own value must stay where it is: named by the caller (bound inputs, Game I/O) or by the metadata
    // tails (enum branches, Game I/O, logical events).
    private bool[] IrPinnedNodes(ProgramIr ir, VfxEncodeOptions options)
    {
        var pinned = new bool[ir.Plans.Length];
        foreach (var id in options.PinnedNodes ?? new HashSet<Guid>())
            if (ir.IndexById.TryGetValue(id, out var index)) pinned[index] = true;
        foreach (var index in MetadataNodes(ir.IndexById)) pinned[index] = true;
        return pinned;
    }

    /// <summary>
    /// Pass 1: a read of a particle attribute (or of the evaluation time) that an earlier node already made, with the
    /// same inputs and the same branch guard, becomes an alias of that value. Its node id stays (no index moves), its instruction and its
    /// parameter records go.
    /// </summary>
    private void MergeRepeatedReads(ProgramIr ir, bool[] pinned)
    {
        var plans = ir.Plans;
        var customById = _customInstructions.ToDictionary(item => item.NodeId);
        var first = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < plans.Length; index++)
        {
            var plan = plans[index];
            if (pinned[index] || plan.Outputs.Count == 0) continue;
            string key;
            // The evaluation time (a particle stage's: the particle's age) is one value per evaluation.
            if (plan.Kind == 11) key = "time|" + IrSourcesKey(plans, plan, index);
            else if (plan.Kind == 2 && customById.TryGetValue(_typedInstructions[index].NodeId, out var custom) &&
                     IrAttributeReadTypes.Contains(custom.TypeId))
                key = "t" + plan.TypeRecord + "|" + IrSourcesKey(plans, plan, index);
            else continue;
            if (!first.TryGetValue(key, out var source))
            {
                first.Add(key, index);
                continue;
            }
            IrAlias(plan, source);
            ir.MergedReads++;
        }
    }

    /// <summary>
    /// Pass 2a: a table operation whose operation, branch guard and sources equal an earlier one's becomes an alias of
    /// it. Sources compare after looking through aliases, so a value read through a Break or a merged read counts as
    /// the value itself; constants compare by type, flags and value. Table operations are pure: the same inputs give
    /// the same bits, and an error would already have stopped evaluation at the earlier node.
    /// </summary>
    private void ShareCommonValues(ProgramIr ir, bool[] pinned)
    {
        var plans = ir.Plans;
        var first = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < plans.Length; index++)
        {
            var plan = plans[index];
            if (plan.Kind != 0 || !plan.HasCode || pinned[index]) continue;
            var key = "op" + (int)plan.Op + "|" + IrSourcesKey(plans, plan, index);
            if (!first.TryGetValue(key, out var source))
            {
                first.Add(key, index);
                continue;
            }
            IrAlias(plan, source);
            ir.SharedValues++;
        }
    }

    // A node's plan becomes an alias of every output of `source` (same types and flags, one operand per port).
    private static void IrAlias(Plan plan, int source)
    {
        var outputs = plan.Outputs.ToArray();
        plan.Kind = 1;
        plan.Op = VmOp.None;
        plan.ResultWords = 0;
        plan.TypeRecord = -1;
        plan.Sources.Clear();
        plan.Constants.Clear();
        plan.Outputs.Clear();
        for (var port = 0; port < outputs.Length; port++)
        {
            plan.Sources.Add(new() { Node = source, Port = port });
            plan.Outputs.Add(new() { Type = outputs[port].Type, Flags = outputs[port].Flags, AliasOperand = port });
        }
    }

    // The branch guard and every source, a node value seen through aliases or a constant by type, flags and value.
    private string IrSourcesKey(Plan[] plans, Plan plan, int index)
    {
        var key = new System.Text.StringBuilder();
        key.Append(_typedInstructions[index].BranchGuardId);
        foreach (var source in plan.Sources)
        {
            if (source.Constant >= 0)
            {
                var constant = plan.Constants[source.Constant];
                key.Append("|c").Append((int)constant.Type).Append(',').Append(constant.Flags);
                foreach (var value in constant.Values) key.Append(',').Append(BitConverter.DoubleToInt64Bits(value));
                continue;
            }
            var (node, port, lane) = (source.Node, source.Port, source.Lane);
            // An alias port is its operand plus Field words (VfxProgram.WriteIr resolves it the same way).
            while (plans[node].Kind == 1 && plans[node].Outputs[port] is { AliasOperand: >= 0 } alias &&
                   plans[node].Sources[alias.AliasOperand] is { Constant: < 0 } operand)
                (node, port, lane) = (operand.Node, operand.Port, operand.Lane + lane + alias.Field);
            key.Append("|n").Append(node).Append(',').Append(port).Append(',').Append(lane);
        }
        return key.ToString();
    }

    // Table operations that only move words (copies, widening, narrowing, masks, matrix rows and axes, Int32 to
    // Float): their result is finite whenever their inputs are, so they cannot stop evaluation with an error.
    private static bool IrCannotFail(VmOp op)
    {
        var name = op.ToString();
        return name.StartsWith("Move", StringComparison.Ordinal) || name.StartsWith("Broadcast", StringComparison.Ordinal) ||
            name.StartsWith("Extend", StringComparison.Ordinal) || name.StartsWith("Truncate", StringComparison.Ordinal) ||
            name.StartsWith("Mask", StringComparison.Ordinal) || name.StartsWith("MatrixRows", StringComparison.Ordinal) ||
            name.StartsWith("MatrixAxes", StringComparison.Ordinal) || name.StartsWith("ToMatrix", StringComparison.Ordinal) ||
            name.StartsWith("Select", StringComparison.Ordinal) ||
            op == VmOp.Int32ToFloat;
    }

    /// <summary>
    /// Pass 2b: a table operation whose value nothing reads (no node, no pinned port, no metadata) and that cannot stop
    /// evaluation with an error gives up its instruction: its ports read a zero constant instead, which no one reads.
    /// An unread operation that could fail stays, so a program errors exactly where it did before.
    /// </summary>
    private static void RemoveUnusedResults(ProgramIr ir, bool[] pinned)
    {
        var plans = ir.Plans;
        var needed = new bool[plans.Length];
        for (var index = plans.Length - 1; index >= 0; index--)
        {
            var plan = plans[index];
            var removable = plan.Kind is 0 or 1 && !pinned[index];
            if (!needed[index] && removable)
            {
                if (plan.Kind == 0 && plan.HasCode)
                {
                    if (IrCannotFail(plan.Op))
                    {
                        var outputs = plan.Outputs.Select(output => (output.Type, output.Flags)).ToArray();
                        plan.Op = VmOp.None;
                        plan.Kind = 1;
                        plan.ResultWords = 0;
                        plan.Sources.Clear();
                        plan.Constants.Clear();
                        plan.Outputs.Clear();
                        foreach (var (type, flags) in outputs)
                        {
                            plan.Constants.Add(new() { Type = type, Values = new double[VmOperations.TypeWords[(int)type]] });
                            plan.Outputs.Add(new() { Type = type, Flags = flags, AliasConstant = plan.Constants.Count - 1 });
                        }
                        ir.RemovedUnused++;
                        continue;
                    }
                    ir.UnusedMayFail++;
                }
                else continue; // an unread alias costs nothing and keeps its sources unread
            }
            foreach (var source in plan.Sources.Where(source => source.Constant < 0)) needed[source.Node] = true;
        }
    }
}
