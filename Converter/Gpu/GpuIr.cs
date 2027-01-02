using System.Numerics;
using LiberaFx.Converter.Ir;
using NamedOffsets = System.Collections.Generic.IReadOnlyDictionary<string, (int Word, LiberaFx.Converter.Gpu.GpuType Type)>;

namespace LiberaFx.Converter.Gpu;

/// <summary>A kernel as instructions, without those that nobody reads.</summary>
/// <param name="Graph">The kernel with only the nodes that still have an instruction.</param>
/// <param name="Before">For the account of the tests: the instructions before any pass. Null when nobody watches.</param>
internal sealed record GpuIrKernel(KernelGraph Graph, IrProgram Program, IrProgram? Before);

/// <summary>What the passes made of one kernel (<see cref="IrAccount"/>).</summary>
internal sealed record GpuIrTrace(KernelGraph Graph, IrProgram Before, IrProgram After);

/// <summary>#395: what the test of the owner rule sees of each step from a node to its instructions.</summary>
internal interface IGpuIrWatch
{
    /// <summary>A step replaced or changed nodes of a kernel; <paramref name="lower"/> does the same to another one.</summary>
    void Lowered(KernelGraph before, KernelGraph after, Func<KernelGraph, KernelGraph> lower);
    /// <summary>A node of a Render Graph became operators: those of the whole kernel so far, and its own when it is translated alone.</summary>
    void Translated(IrNode node, IReadOnlyList<GpuNode> kernel, IReadOnlyList<GpuNode> alone);
    void Compiled(GpuIrTrace trace);
}

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2): the GPU's kernels in the shared instruction IR. A lowered node is one instruction, a write another one. The words of
/// an instruction are bound after the unread ones are gone, because the tables that they name hold only what is read.
/// </summary>
internal static class GpuIr
{
    private static readonly AsyncLocal<IGpuIrWatch?> Watching = new();
    /// <summary>For the tests: sees every kernel that this flow of control compiles.</summary>
    public static IGpuIrWatch? Watch { get => Watching.Value; set => Watching.Value = value; }

    /// <summary>#648: an operation with known inputs, in exact bits, or null where drivers may differ. Core has it, which this library does not know: whoever names cards
    /// (<see cref="IrNode.Cards"/>) sets it.</summary>
    internal static Func<IrInstruction, uint[]?>? Calculate { get; set; }

    /// <summary>The fixed part of a card's own content is a number. A kernel without such a card stays as it is.</summary>
    public static void FoldContents(IrProgram program)
    {
        if (program.Instructions.All(item => item.Node.Cards.Count == 0)) return;
        IrPasses.FoldConstants(program, Operation(GpuInstructionOpcode.Constant), Calculate ?? throw new InvalidOperationException("A kernel names the card of a content, but nothing here can calculate for the GPU."), withinCard: true);
        IrPasses.RemoveUnread(program);
    }

    public static IrOperation Operation(GpuInstructionOpcode opcode) =>
        // An operator of a project is only its result.
        (uint)opcode < GpuBuiltInPack.Instructions.Length ? GpuBuiltInPack.Instructions[(uint)opcode] : new(IrOp.None, (uint)opcode, IrFlags.None);

    public static IrType TypeOf(GpuType type) => GpuBuiltInPack.Types[(int)type];
    /// <summary>The number of a type in a packet.</summary>
    public static GpuType TypeOf(IrType type) => Array.IndexOf(GpuBuiltInPack.Types, type) is >= 0 and var number ? (GpuType)number : throw new InvalidOperationException($"The GPU has no {type}.");

    public static GpuIrKernel Lower(KernelGraph kernel)
    {
        var filled = GpuCompiler.MaterializeUnconnectedDefaults(kernel);
        var program = new IrProgram();
        var values = new Dictionary<string, IrInstruction>(StringComparer.Ordinal);
        foreach (var node in GpuCompiler.Topological(filled.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal)))
        {
            if (values.ContainsKey(node.Id)) continue; // it stands behind the search of its World Field
            if (node.Op == GpuOp.Reroute)
            {
                values.Add(node.Id, values[node.Inputs[0]]);
                if (node.Owner is { } passes) passes.Lowered ??= IrNodeState.Place;
                continue;
            }
            var (opcode, type) = GpuNodePacks.Table.Instruction(node.Op)?.Instruction ?? ((GpuInstructionOpcode)(uint)node.Op, node.Type);
            var item = Add(node, opcode, type, node.Inputs.Select(input => new IrOperand(values[input])));
            // #523: one search for each node. Its other outputs stand right behind, because they take theirs from what that search left.
            if (node is { Op: GpuOp.WorldField, Search: { } search })
                foreach (var output in filled.Nodes.Where(other => other.Op == GpuOp.WorldField && other.Id != node.Id && other.Search == search && other.Resource == node.Resource &&
                             other.Inputs.SequenceEqual(node.Inputs, StringComparer.Ordinal)))
                    Add(output, GpuInstructionOpcode.WorldFieldOutput, output.Type, [new(item)]);
        }

        IrInstruction Add(GpuNode node, GpuInstructionOpcode opcode, GpuType type, IEnumerable<IrOperand> inputs)
        {
            var item = program.Add(Operation(opcode), TypeOf(type), inputs, node.Owner ?? new(node.Id, kernel.Id), node, uses: [.. Uses(node, kernel.Stage)]);
            values.Add(node.Id, item);
            foreach (var other in node.AlsoFor ?? []) program.AddTwin(item, other);
            return item;
        }
        var types = filled.Nodes.ToDictionary(node => node.Id, node => node.Type, StringComparer.Ordinal);
        foreach (var write in filled.Writes)
            program.Add(Operation(GpuInstructionOpcode.WriteAttribute), TypeOf(types[write.Value]), [new(values[write.Value])], write.Owner ?? new(write.Id, kernel.Id), write, uses: Uses(write, kernel.Stage, TypeOf(types[write.Value])));

        var before = Watch is null ? null : program.Copy();
        IrPasses.ShareTwins(program);
        IrPasses.RemoveUnread(program);
        var read = program.Instructions.Select(item => item.Source).OfType<GpuNode>().Select(node => node.Id).ToHashSet(StringComparer.Ordinal);
        return new(kernel with { Nodes = kernel.Nodes.Where(node => read.Contains(node.Id)).ToList() }, program, before);
    }

    /// <summary>What a kernel uses by its operators, before it is lowered and any pass ran.</summary>
    public static IrHead Head(KernelGraph kernel) =>
        new([.. kernel.Nodes.SelectMany(node => Uses(node, kernel.Stage)), .. kernel.Writes.SelectMany(write => Uses(write, kernel.Stage, IrType.None))]);

    private static IrUse[] Uses(AttributeWrite write, KernelStage stage, IrType type) =>
        stage == KernelStage.Render ? [] : [new(IrUseKind.WritesAttribute, write.Attribute, type)]; // an output of a Render Graph is no attribute

    private static IEnumerable<IrUse> Uses(GpuNode node, KernelStage stage)
    {
        switch (node.Op)
        {
            case GpuOp.ReadAttribute: yield return new(IrUseKind.ReadsAttribute, node.Attribute!, TypeOf(node.Type)); break;
            case GpuOp.ReadAttributeById:
                yield return new(IrUseKind.ReadsOthers);
                yield return new(IrUseKind.ReadsAttributeOfOthers, node.Attribute!, TypeOf(node.Type));
                break;
            case GpuOp.ReadParticleFound: yield return new(IrUseKind.ReadsOthers); break;
            case GpuOp.ReadUniform when node.Uniform is { } uniform:
                yield return new(IrUseKind.Uniform, uniform, TypeOf(node.Type));
                if (uniform == GpuBirthNumber.Uniform && stage != KernelStage.Spawn) yield return new(IrUseKind.ReadsAttribute, GpuBirthNumber.Attribute); // #562: Spawn stored it
                break;
            case GpuOp.WorldField: yield return new(IrUseKind.WorldField, node.Resource!); break;
            case GpuOp.PointSetSample or GpuOp.PointSetCount: yield return new(IrUseKind.PointSet, node.Resource!); break;
            case GpuOp.PointSetRead when node.Resource is { } column: yield return new(IrUseKind.PointSetAttribute, column); break;
            case GpuOp.EmitEvent: yield return new(IrUseKind.Event, node.Resource?.Trim() ?? ""); break;
            case GpuOp.SceneDepth or GpuOp.SceneCollide: yield return new(IrUseKind.Texture, GpuSceneDepth.SlotId); break;
        }
    }

    /// <summary>Fills the words of the instructions: aux, integer and the four floats of the immediate, all as bits.</summary>
    public static void Bind(GpuIrKernel kernel, GpuEncoding encoding, NamedOffsets named, GpuRememberedAttributes? remembered = null)
    {
        var before = kernel.Before?.Instructions.ToDictionary(item => item.Id);
        foreach (var item in kernel.Program.Instructions)
        {
            var words = item.Source switch
            {
                AttributeWrite write => new((uint)WriteSlot(write.Attribute, kernel.Graph.Stage, named)),
                GpuNode node when GpuNodePacks.Table.Instruction(node.Op) is { } handler => handler.Encode(node, encoding),
                GpuNode { Op: GpuOp.ReadAttributeById or GpuOp.ReadParticleFound } node => new(
                    node.Op == GpuOp.ReadParticleFound ? 0 : AttributeSlot(node.Attribute!, named),
                    (node.Op == GpuOp.ReadParticleFound ? 0 : (uint)remembered![node.Attribute!]) | AttributeSlot(GpuBirthNumber.Attribute, named) << 16), // #562
                GpuNode node => Words(node, kernel.Graph.Stage, named),
                _ => throw new InvalidOperationException("An instruction without its node.")
            };
            uint[] bits = [words.Aux, words.Integer, .. new[] { words.Immediate.X, words.Immediate.Y, words.Immediate.Z, words.Immediate.W }.Select(BitConverter.SingleToUInt32Bits)];
            item.Bind(bits);
            before?[item.Id].Bind([.. bits]);
        }
    }

    // Render kernels never write particles: "output:N" is the float offset in the per-particle render output row.
    private static uint WriteSlot(string name, KernelStage stage, NamedOffsets named) =>
        stage == KernelStage.Render ? GpuRenderKernel.OutputOffset(name) : AttributeSlot(name, named);

    private static uint AttributeSlot(string name, NamedOffsets named) => Enum.TryParse<GpuAttributeSlot>(name, out var slot) ? (uint)slot
        : GpuParticleLayout.NamedSlot + (uint)named[name].Word;

    private static GpuInstructionWords Words(GpuNode node, KernelStage stage, NamedOffsets named) => node.Op switch
    {
        GpuOp.ReadAttribute => new(AttributeSlot(node.Attribute!, named)),
        GpuOp.ReadUniform => new(UniformSlot(node.Uniform, stage),
            node.Uniform == GpuBirthNumber.Uniform && stage != KernelStage.Spawn ? AttributeSlot(GpuBirthNumber.Attribute, named) : 0),
        GpuOp.Component => new((uint)node.ComponentIndex!.Value),
        GpuOp.Constant when GpuOperationRegistry.Float(node.Type) => new(Immediate: new(Number(node, 0), Number(node, 1), Number(node, 2), Number(node, 3))),
        GpuOp.Constant => new(Integer: node.Type == GpuType.Int ? unchecked((uint)(int)node.Value[0]) : (uint)node.Value[0]),
        _ => default
    };

    private static float Number(GpuNode node, int lane) => lane < node.Value.Count ? (float)node.Value[lane] : 0;

    private static uint UniformSlot(string? uniform, KernelStage stage) => uniform switch
    {
        "deltaTime" => (uint)GpuUniformSlot.DeltaTime, "time" => (uint)GpuUniformSlot.Time, "emitterPosition" => (uint)GpuUniformSlot.EmitterPosition,
        "emitterRow0" => 3, "emitterRow1" => 4, "emitterRow2" => 5, "emitterRow3" => 6,
        "emitterDeltaRow0" => 7, "emitterDeltaRow1" => 8, "emitterDeltaRow2" => 9, "emitterDeltaRow3" => 10,
        "emitterDeltaPosition" => 11, "particleId" => 12,
        // #212 Spawn Index (Spawn/Update; slot 13 is ViewRow0 only in render kernels).
        "spawnIndex" when stage != KernelStage.Render => (uint)GpuUniformSlot.SpawnIndex,
        GpuBirthNumber.Uniform when stage != KernelStage.Render => (uint)GpuUniformSlot.BirthNumber,
        GpuBirthNumber.Uniform => (uint)GpuUniformSlot.RenderBirthNumber,
        GpuBirthNumber.WholeUniform when stage == KernelStage.Spawn => (uint)GpuUniformSlot.WholeBirthNumber,
        // #109: Spawn/Update read it from the gpu-particle constants, render kernels from the render-graph constants.
        "qualityTier" => (uint)GpuUniformSlot.QualityTier,
        GpuFinishUniforms.Finishing => (uint)GpuUniformSlot.IsFinishing,
        GpuFinishUniforms.Time => (uint)GpuUniformSlot.TimeSinceFinish,
        GpuFinishUniforms.Progress => (uint)GpuUniformSlot.FinishProgress,
        "viewRow0" or "viewRow1" or "viewRow2" or "viewRow3" when stage == KernelStage.Render => 13u + (uint)(uniform[^1] - '0'),
        "drawRow0" or "drawRow1" or "drawRow2" or "drawRow3" when stage == KernelStage.Render => 17u + (uint)(uniform[^1] - '0'),
        "sizeScale" when stage == KernelStage.Render => 21u,
        { Length: 6 } when uniform.StartsWith("clock", StringComparison.Ordinal) && uniform[5] is >= '0' and <= '4' && stage == KernelStage.Render =>
            (uint)GpuUniformSlot.Clock0 + uniform[5] - '0', // #562
        "viewProjection" when stage == KernelStage.Render => (uint)GpuUniformSlot.ViewProjection,
        GpuRenderKernel.RibbonTangentUniform when stage == KernelStage.Render => (uint)GpuUniformSlot.RibbonTangent,
        "discontinuity" when stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityHappened,
        "discontinuityKind" when stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityKind,
        "discontinuityDistance" when stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityDistance,
        "discontinuityOffset" when stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityOffset,
        "discontinuityDeltaRow0" or "discontinuityDeltaRow1" or "discontinuityDeltaRow2" or "discontinuityDeltaRow3"
            when stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityDeltaRow0 + (uint)(uniform[^1] - '0'),
        // Custom Topology inputs (index, count, nearest point, ...), computed per point by the topology kernel.
        _ when stage == KernelStage.Render && GpuRenderKernel.TopologyInput(uniform) is { } topologyInput => (uint)GpuUniformSlot.TopologyInput0 + topologyInput,
        _ => throw new InvalidOperationException($"No instruction reads the uniform '{uniform}' in this kernel.")
    };

    /// <summary>The words of a GPU instruction by name.</summary>
    extension(IrInstruction item)
    {
        public GpuInstructionOpcode Opcode => (GpuInstructionOpcode)item.Operation.Number;
        public GpuType ValueType => TypeOf(item.Type);
        /// <summary>An attribute or uniform slot, a table's index, a lane.</summary>
        public uint Aux => item.Words![0];
        public uint Integer => item.Words![1];
        /// <summary>The bits of the four floats.</summary>
        public ReadOnlySpan<uint> ImmediateBits => item.Words.AsSpan(2, 4);
        public Vector4 Immediate => new(BitConverter.UInt32BitsToSingle(item.Words![2]), BitConverter.UInt32BitsToSingle(item.Words[3]),
            BitConverter.UInt32BitsToSingle(item.Words[4]), BitConverter.UInt32BitsToSingle(item.Words[5]));
    }
}
