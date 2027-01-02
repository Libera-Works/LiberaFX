using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #270: what the converter IR passes did to one program (docs/design/vm-speed.md, "Converter IR"). Counts before
/// the passes and after: nodes that run an instruction, CODE words, value words and constant words.
/// </summary>
public sealed record VfxIrReport(bool Optimized, int Nodes, int InstructionsBefore, int InstructionsAfter,
    int CodeWordsBefore, int CodeWordsAfter, int ValueWordsBefore, int ValueWordsAfter, int ConstantWordsBefore,
    int ConstantWordsAfter, int AttributeReadsBefore, int AttributeReadsAfter, int BytesBefore, int BytesAfter,
    int MergedReads = 0, int SharedValues = 0, int RemovedUnused = 0,
    int ConstantMoves = 0, int ConstantMovesGone = 0, int DryInstructionsGone = 0);

/// <summary>What the passes made of one program (<see cref="IrAccount"/>). <paramref name="Nodes"/>: one for each node of the graph, in the order of the package.</summary>
internal sealed record CpuIrTrace(IReadOnlyList<IrNode> Nodes, IrProgram Before, IrProgram After);

/// <summary>#395: what the test of the owner rule sees of each step from a node to its instruction.</summary>
internal interface ICpuIrWatch
{
    /// <summary>A graph became a typed program. <paramref name="compile"/> does the same to other nodes and wires.</summary>
    void Translated(VfxProgram program, IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires,
        Func<IReadOnlyList<GraphNodeSnapshot>, IReadOnlyList<GraphConnectionSnapshot>, VfxProgram> compile);
    /// <summary>A typed program became the bytes of a package.</summary>
    void Encoded(VfxProgram program, CpuIrTrace trace, byte[] bytes);
}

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

    private static readonly AsyncLocal<ICpuIrWatch?> Watching = new();
    /// <summary>For the tests: sees every program that this flow of control compiles.</summary>
    internal static ICpuIrWatch? Watch { get => Watching.Value; set => Watching.Value = value; }

    /// <summary>For the tests: all that each node becomes, before a pass. A wire is only a wire, wherever it comes from.</summary>
    internal IReadOnlyList<(Guid Node, string Work)> WorkOfNodes()
    {
        var ir = Lower(VfxEncodeOptions.Default, fixedNumbers: true);
        string Number(Constant number) => $"{number.Type}/{number.Flags}/{string.Join(",", number.Bits().Select(word => word.ToString("x")))}";
        var given = ir.Program.Instructions.Where(item => item.Operation.HasNumber).ToLookup(item => item.Node);
        return [.. ir.Rows.Select(row => (_typedInstructions[row.Index].NodeId, string.Join(" ",
            [$"kind {row.Kind}", .. given[row.Node].Select(item => $"{(VmOp)item.Operation.Number}:{item.Type}({string.Join(" ", row.Numbers.Select(number => number is null ? "wire" : Number(number)))})"),
                row.TypeRecord < 0 ? "" : Convert.ToHexString(ir.TypeRecords[row.TypeRecord]),
                .. row.Outputs.Select(output => $"-> {output.Type}/{output.Flags} " + (output.Place.Value.Source is Constant number ? Number(number) :
                    output.Place.Value.Is(IrFlags.Lane) ? "word " + output.Place.Value.Words![0] : "at " + output.Place.Lane))])))];
    }

    private void ReportIr(VfxEncodeOptions options, ProgramIr ir, byte[] after)
    {
        ProgramIr Run(bool optimize)
        {
            var made = Lower(options, optimize);
            RunIrPasses(made, options, optimize);
            return made;
        }
        var plain = Run(false);
        var before = options.Optimize ? WriteIr(plain, options) : after;
        var readIds = _customInstructions.Where(item => ReadsAttribute(item.TypeId)).Select(item => item.NodeId).ToHashSet();
        var readsAfter = readIds.Count(id => ir.HasCode(ir.Rows[ir.IndexById[id]]));
        var (instructionsBefore, codeBefore, valuesBefore, constantsBefore) = IrCounts(before);
        var (instructionsAfter, codeAfter, valuesAfter, constantsAfter) = IrCounts(after);
        // A constant move: a Move* table operation whose source is a constant (a Float, Vector or Color node).
        bool ConstantMove(NodeRow row) => row.Kind == 0 && row.Call is { } call && ((VmOp)call.Operation.Number).ToString().StartsWith("Move", StringComparison.Ordinal) && row.Reads is [-1];
        // What the passes would do here if this program were optimized (programs that are not: measurement only).
        var dry = Run(true);
        int Gone(Func<NodeRow, IrFate, bool> which) => ir.Rows.Count(row => row.Call is { } call && ir.Program.Fates.TryGetValue(call.Id, out var fate) && which(row, fate));
        t_irReports?.Invoke(new(options.Optimize, _typedInstructions.Length, instructionsBefore, instructionsAfter,
            codeBefore, codeAfter, valuesBefore, valuesAfter, constantsBefore, constantsAfter, readIds.Count, readsAfter, before.Length, after.Length,
            Gone((row, fate) => fate.Why == IrNodeState.Shared && row.Kind != 0), Gone((row, fate) => fate.Why == IrNodeState.Shared && row.Kind == 0),
            Gone((_, fate) => fate.Why == IrNodeState.Unread),
            plain.Rows.Count(ConstantMove), dry.Rows.Count(row => ConstantMove(row) && !dry.HasCode(row)), plain.Rows.Count(plain.HasCode) - dry.Rows.Count(dry.HasCode)));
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

    /// <summary>
    /// The shared passes (docs/design/effect-ir.md, section 2.3). Words of another value (Break) are always read where they stand. The rest runs only where no
    /// game sets a parameter by node: an equal value is calculated once, the fixed part of a card's own content is a number (#648), and what nobody reads goes. The equal ones come
    /// first: a number that is calculated here makes no two instructions equal that were not.
    /// </summary>
    private static void RunIrPasses(ProgramIr ir, VfxEncodeOptions options, bool optimize)
    {
        var program = ir.Program;
        IrPasses.ReadLanes(program);
        // LIBERAFX_IR_PASSES (measurement only): 0 none, 1 the equal values, 2 or unset all.
        var passes = !optimize ? 0 : int.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_IR_PASSES"), out var limit) ? limit : int.MaxValue;
        if (passes >= 1) IrPasses.ShareEqual(program);
        if (passes < 2) return;
        if (options.Cards is { Count: > 0 } cards)
        {
            foreach (var (node, card) in cards)
                if (ir.IndexById.TryGetValue(node, out var index)) ir.Rows[index].Node.Cards = [card];
            IrPasses.FoldConstants(program, IrCatalogue.Cpu.Constant, item => CoreValues.Cpu(item, ir.TypeRecords), withinCard: true);
        }
        IrPasses.RemoveUnread(program);
    }
}
