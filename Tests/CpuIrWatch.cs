using System.Buffers.Binary;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2.4), the CPU's part of <see cref="IrOwnerTests"/>: every node of a graph has its own row in the program and becomes what it
/// becomes alone; no pass changes what an instruction does; and the package has exactly the instructions that are left, each at its own node.
/// </summary>
internal sealed class CpuIrWatch : ICpuIrWatch
{
    private readonly Lock _lock = new();
    private readonly HashSet<VfxProgram> _known = new(ReferenceEqualityComparer.Instance);
    private readonly Dictionary<IrNodeState, int> _states = [];
    private int _programs, _instructions, _alone, _standIns, _kept;
    public List<string> Faults { get; } = [];
    public override string ToString() => $"{_programs} programs, {_instructions} instructions, {_alone} nodes translated alone (sources: {_standIns} stand-ins, {_kept} of their own kind); " +
        string.Join(", ", _states.OrderBy(item => item.Key).Select(item => $"{item.Key} {item.Value}"));

    public void Check()
    {
        Require(Faults.Count == 0, $"{Faults.Count} faults:\n  " + string.Join("\n  ", Faults.Distinct().Take(40)));
        Require(_programs > 300 && _instructions > 5000 && _alone > 5000 && _standIns > _kept, "The samples were compiled: " + this);
    }

    public void Translated(VfxProgram program, IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires,
        Func<IReadOnlyList<GraphNodeSnapshot>, IReadOnlyList<GraphConnectionSnapshot>, VfxProgram> compile)
    {
        var work = program.WorkOfNodes().ToDictionary(item => item.Node, item => item.Work);
        var byId = nodes.ToDictionary(node => node.Id);
        var into = wires.ToLookup(wire => wire.TargetNodeId);
        var faults = new List<string>();
        faults.AddRange(work.Keys.Except(byId.Keys).Select(id => $"{id}: is in the program, but no node of the graph"));
        int alone = 0, standIns = 0, kept = 0;
        var watch = VfxProgram.Watch;
        VfxProgram.Watch = null;
        try
        {
            foreach (var node in nodes)
            {
                if (!work.TryGetValue(node.Id, out var here)) { faults.Add($"{node.Kind.Value} {node.Id}: has no place in the program"); continue; }
                // It exists only inside a case of an Enum Select.
                if (node.Kind == GraphEnumBranchSchema.BranchTime.Kind) continue;
                var sources = new Dictionary<Guid, GraphNodeSnapshot>();
                var own = new List<GraphConnectionSnapshot>();
                foreach (var wire in into[node.Id])
                {
                    var source = byId[wire.SourceNodeId];
                    var definition = GraphNodeDefinition.Find(source.Kind);
                    if (definition?.GetOutputPortCategory(wire.SourcePortId) == GraphPortCategory.Signal || source.PortCategory == GraphPortCategory.Signal) continue;
                    // Only the type of a source may matter, so a plain value takes its place. A matrix or an Enum has no plain one: that node stays, without its inputs.
                    if (definition?.GetOutputPortType(wire.SourcePortId) is "Float" or "Bool" or "Int32" or "FloatX2" or "FloatX3" or "FloatX4" or "Color")
                    {
                        var type = definition!.GetOutputPortType(wire.SourcePortId)!;
                        var plain = GraphNodeDefinition.All.First(item => item.TypeName == type);
                        var id = Guid.NewGuid();
                        sources.Add(id, new(id, plain.Kind, "stand-in", 0, 0, type, GraphPortCategory.Parameter));
                        own.Add(wire with { SourceNodeId = id, SourcePortId = plain.OutputPorts?[0].Id });
                        standIns++;
                    }
                    else
                    {
                        sources.TryAdd(source.Id, source);
                        own.Add(wire);
                        kept++;
                    }
                }
                alone++;
                try
                {
                    var single = compile([.. sources.Values, node], own).WorkOfNodes().Single(item => item.Node == node.Id).Work;
                    if (single != here) faults.Add($"{node.Kind.Value} {node.Id}: becomes [{here}] here and [{single}] alone");
                }
                catch (InvalidDataException error) { faults.Add($"{node.Kind.Value} {node.Id}: cannot be translated alone: {error.Message}"); }
            }
        }
        finally { VfxProgram.Watch = watch; }
        lock (_lock)
        {
            _known.Add(program);
            _alone += alone; _standIns += standIns; _kept += kept;
            Faults.AddRange(faults);
        }
    }

    public void Encoded(VfxProgram program, CpuIrTrace trace, byte[] bytes)
    {
        var faults = IrAccount.Compare(trace.Before, trace.After).ToList();
        faults.AddRange(trace.Before.Instructions.Concat(trace.After.Instructions).Select(item => (item, Fault: IrCatalogue.Fault(item, inputTypes: false))).Where(pair => pair.Fault is not null)
            .Select(pair => $"{pair.item.Node}: against the catalogue: {pair.Fault}"));
        var states = IrAccount.States(trace.Nodes, [(trace.Before, trace.After)]);
        faults.AddRange(trace.Nodes.Where(node => !states.ContainsKey(node)).Select(node => $"{node}: is lost: it has no instruction, and nothing says why"));
        // What stands in the IR beside the operations of the VM (places, numbers) has no instruction in the package.
        var left = trace.After.Instructions.Where(item => item.Operation.HasNumber).ToLookup(item => item.Node);
        var starts = new HashSet<uint>();
        for (var index = 0; index < trace.Nodes.Count; index++)
        {
            var own = left[trace.Nodes[index]].ToArray();
            var written = LfxbReader.Instruction(bytes, index);
            if (written is not null && !starts.Add(LfxbReader.Node(bytes, index).Code)) faults.Add($"{trace.Nodes[index]}: shares an instruction with another node in the package");
            if (own.Length > 1 || (uint?)written?.Op != own.SingleOrDefault()?.Operation.Number)
                faults.Add($"{trace.Nodes[index]}: the package has {written?.Op.ToString() ?? "nothing"}, its node [{string.Join(" ", own.Select(item => (VmOp)item.Operation.Number))}]");
        }
        var code = LfxbReader.Block(bytes, "CODE");
        var count = 0;
        for (var at = 0; at < code.Length; at += 4 + 4 * code[at + 3]) count++;
        if (count != starts.Count) faults.Add($"The package has {count} instructions, its nodes {starts.Count}");
        lock (_lock)
        {
            if (!_known.Contains(program)) faults.Add("A program was written that no graph gave");
            _programs++;
            _instructions += count;
            foreach (var state in trace.Nodes.Where(states.ContainsKey).Select(node => states[node])) _states[state] = _states.GetValueOrDefault(state) + 1;
            Faults.AddRange(faults);
        }
    }

    private sealed class Recorder : ICpuIrWatch
    {
        public (VfxProgram Program, IReadOnlyList<GraphNodeSnapshot> Nodes, IReadOnlyList<GraphConnectionSnapshot> Wires,
            Func<IReadOnlyList<GraphNodeSnapshot>, IReadOnlyList<GraphConnectionSnapshot>, VfxProgram> Compile) Graph;
        public (CpuIrTrace Trace, byte[] Bytes) Package;
        public void Translated(VfxProgram program, IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires,
            Func<IReadOnlyList<GraphNodeSnapshot>, IReadOnlyList<GraphConnectionSnapshot>, VfxProgram> compile) => Graph = (program, nodes, wires, compile);
        public void Encoded(VfxProgram program, CpuIrTrace trace, byte[] bytes) => Package = (trace, bytes);
    }

    /// <summary>An Add that takes the Multiply before it: in the program, in a pass, and in the package.</summary>
    public static void JoinedNodesAreFound()
    {
        static GraphNodeSnapshot Node(byte number, string kind) => new(new Guid(number, 0, 0, new byte[8]), new(kind), kind, 0, 0, "Float", GraphPortCategory.Parameter);
        GraphNodeSnapshot time = Node(1, "Time"), value = Node(2, "Float"), product = Node(3, "Multiply"), sum = Node(4, "Add");
        GraphConnectionSnapshot[] wires = [new(time.Id, product.Id, "a"), new(value.Id, product.Id, "b"), new(product.Id, sum.Id, "a"), new(value.Id, sum.Id, "b")];
        var given = new Recorder();
        VfxProgram program;
        VfxProgram.Watch = given;
        try
        {
            program = VfxProgram.Compile(new GraphSnapshot([time, value, product, sum], wires));
            _ = program.ToBinary();
        }
        finally { VfxProgram.Watch = null; }
        var (_, nodes, inside, compile) = given.Graph;
        var (trace, bytes) = given.Package;

        var good = new CpuIrWatch();
        good.Translated(program, nodes, inside, compile);
        good.Encoded(program, trace, bytes);
        Require(good.Faults.Count == 0 && good._programs == 1 && good._alone == 4, "A right program has no faults: " + string.Join("; ", good.Faults));

        // One operation with the Add's name that reads what the Multiply read. The VM has no Multiply-Add, so another one stands for it.
        var joined = compile([time, value, sum with { Kind = new("Subtract") }], [new(time.Id, sum.Id, "a"), new(value.Id, sum.Id, "b")]);
        var inProgram = new CpuIrWatch();
        inProgram.Translated(joined, nodes, inside, compile);
        Require(inProgram.Faults.Any(fault => fault.StartsWith($"Add {sum.Id}: becomes", StringComparison.Ordinal)) &&
            inProgram.Faults.Any(fault => fault.StartsWith($"Multiply {product.Id}: has no place", StringComparison.Ordinal)), "A program that joins two nodes must be found: " + string.Join("; ", inProgram.Faults));

        var changed = trace.Before.Copy();
        IrInstruction Of(GraphNodeSnapshot node) => changed.Instructions.Single(item => item.Node.Id == node.Id.ToString("D") && item.Operation.HasNumber);
        var (add, multiply) = (Of(sum), Of(product));
        add.Operation = VmOperations.Ir[(int)VmOp.SubtractF1];
        add.Inputs = multiply.Inputs;
        changed.Remove(item => item == multiply ? new(IrNodeState.Unread) : null);
        var inPass = new CpuIrWatch();
        inPass._known.Add(program);
        inPass.Encoded(program, trace with { After = changed }, bytes);
        Require(inPass.Faults.Any(fault => fault.StartsWith($"{sum.Id}: instruction", StringComparison.Ordinal) && fault.Contains("does something else", StringComparison.Ordinal)),
            "A pass that joins two nodes must be found: " + string.Join("; ", inPass.Faults));

        var other = (byte[])bytes.Clone();
        var at = LfxbReader.BlockRange(other, "CODE").Start + (int)LfxbReader.Node(other, LfxbReader.IndexOf(other, sum.Id)).Code;
        BinaryPrimitives.WriteUInt16LittleEndian(other.AsSpan(at), (ushort)VmOp.SubtractF1);
        var inPackage = new CpuIrWatch();
        inPackage._known.Add(program);
        inPackage.Encoded(program, trace, other);
        Require(inPackage.Faults is [var only] && only.StartsWith($"{sum.Id}: the package has", StringComparison.Ordinal), "Another instruction in the package must be found: " + string.Join("; ", inPackage.Faults));

        var unknown = new CpuIrWatch();
        unknown.Encoded(program, trace, bytes);
        Require(unknown.Faults is ["A program was written that no graph gave"], "A step after the graph that changes the program must be found.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Owners of the CPU's instructions: " + message);
    }
}
