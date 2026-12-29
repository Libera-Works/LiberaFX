using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2.4): an instruction belongs to one node, and several nodes never become one instruction. For the programs of every
/// bundled sample, on the GPU here and on the CPU in CpuIrWatch: each node becomes the operators that it becomes alone, no pass changes what an instruction does, and every node is accounted for. IrTests
/// (Converter/Gpu.Tests) has the passes and what the account refuses.
/// </summary>
internal static class IrOwnerTests
{
    public static void Run()
    {
        JoinedOperatorsAreFound();
        CpuIrWatch.JoinedNodesAreFound();
        var samples = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj", SearchOption.AllDirectories);
        var watch = new Watch();
        var cpu = new CpuIrWatch();
        var skipped = 0;
        // Not on this thread, which is the user interface's: reading a project comes back to it.
        Task.Run(() => Parallel.ForEach(samples.Order(StringComparer.Ordinal), new ParallelOptions { MaxDegreeOfParallelism = 6 }, path =>
        {
            GpuIr.Watch = watch;
            VfxProgram.Watch = cpu;
            try
            {
                using var stream = File.OpenRead(path);
                var project = ProjectDocumentReader.LoadAsync(stream, withHistory: false).GetAwaiter().GetResult();
                var graph = new GroupCompilationResolver([]).Resolve(project.Graph, path) with
                {
                    ResourceIdentities = project.Graph.ResourceIdentities, TargetEngines = project.Graph.TargetEngines, SortGroups = project.Graph.SortGroups,
                    LodLevels = project.Graph.LodLevels, AssetId = project.Graph.AssetId
                };
                EnginePackageExport.Compile(graph, "sample");
            }
            // A sample that needs a project's names converts only there (NodePackSampleTests).
            catch (InvalidDataException error) when (error.Message.Contains("is not registered in this project", StringComparison.Ordinal)) { Interlocked.Increment(ref skipped); }
            finally { GpuIr.Watch = null; VfxProgram.Watch = null; }
        })).GetAwaiter().GetResult();
        Require(watch.Faults.Count == 0, $"{watch.Faults.Count} faults:\n  " + string.Join("\n  ", watch.Faults.Distinct().Take(40)));
        Require(watch.Kernels > 500 && watch.Translated > 5000 && watch.Lowered > 50 && samples.Length - skipped > 90, "The samples were compiled: " + watch);
        cpu.Check();
        Console.WriteLine($"PASS owners of the GPU's instructions: {samples.Length - skipped} samples, {watch}\nPASS owners of the CPU's instructions: {cpu}");
    }

    /// <summary>A lowering that takes a Multiply into the Add that reads it, and one that keeps quiet about a node.</summary>
    private static void JoinedOperatorsAreFound()
    {
        var kernel = GpuOwners.Declare(new KernelGraph
        {
            Id = "k", Stage = KernelStage.Update, Writes = [new("w", "Rotation", "sum")],
            Nodes = [Node("x", GpuOp.ReadAttribute) with { Attribute = "Age" }, Node("y", GpuOp.ReadAttribute) with { Attribute = "Lifetime" }, Node("z", GpuOp.ReadAttribute) with { Attribute = "Rotation" },
                Node("product", GpuOp.Mul, "x", "y"), Node("sum", GpuOp.Add, "product", "z")]
        });
        static KernelGraph Join(KernelGraph before)
        {
            var nodes = before.Nodes.ToDictionary(node => node.Id);
            return before with
            {
                Nodes = [.. before.Nodes.Select(node => node.Op == GpuOp.Add && nodes[node.Inputs[0]] is { Op: GpuOp.Mul } product
                    ? Node(node.Id, GpuOp.Lerp, product.Inputs[0], product.Inputs[1], node.Inputs[1]) : node)]
            };
        }
        var watch = new Watch();
        GpuIr.Watch = watch;
        try { GpuOwners.Assign(kernel, Join(kernel), "joins", lower: Join); }
        finally { GpuIr.Watch = null; }
        Require(watch.Faults.Any(fault => fault.StartsWith("k/sum", StringComparison.Ordinal)), "A lowering that joins two nodes must be found.");

        var quiet = new Watch();
        GpuIr.Watch = quiet;
        try { _ = new CompiledRegisterKernel(GpuIr.Lower(kernel with { Nodes = [.. kernel.Nodes.Where(node => node.Id is not ("product" or "sum")), Node("sum", GpuOp.Add, "x", "z") with { Owner = kernel.Nodes[4].Owner }] }), [], ParticleAbi.Attributes); }
        finally { GpuIr.Watch = null; }
        Require(quiet.Faults.Any(fault => fault.StartsWith("k/product: is lost", StringComparison.Ordinal)), "A node that a step forgets must be found: " + string.Join("; ", quiet.Faults));
        static GpuNode Node(string id, GpuOp op, params string[] inputs) => new() { Id = id, Op = op, Type = GpuType.Float, Inputs = [.. inputs] };
    }

    private sealed class Watch : IGpuIrWatch
    {
        private readonly Lock _lock = new();
        private readonly Dictionary<IrNodeState, int> _states = [];
        private int _instructions;
        public List<string> Faults { get; } = [];
        public int Kernels { get; private set; }
        public int Lowered { get; private set; }
        public int Translated { get; private set; }
        public override string ToString() => $"{Kernels} kernels, {_instructions} instructions, {Translated} nodes of Render Graphs and {Lowered} of kernels lowered alone; " +
            string.Join(", ", _states.OrderBy(item => item.Key).Select(item => $"{item.Key} {item.Value}"));

        private static IEnumerable<string> Work(IrNode node, IEnumerable<GpuNode> operators) =>
            operators.Where(made => made.Owner == node || made.AlsoFor?.Contains(node) == true).Select(made => $"{made.Op}:{made.Type}").Order(StringComparer.Ordinal);

        void IGpuIrWatch.Translated(IrNode node, IReadOnlyList<GpuNode> kernel, IReadOnlyList<GpuNode> alone)
        {
            string here = string.Join(" ", Work(node, kernel)), own = string.Join(" ", alone.Select(made => $"{made.Op}:{made.Type}").Order(StringComparer.Ordinal));
            lock (_lock)
            {
                Translated++;
                if (here != own) Faults.Add($"{node}: becomes [{here}] here and [{own}] alone");
            }
        }

        void IGpuIrWatch.Lowered(KernelGraph before, KernelGraph after, Func<KernelGraph, KernelGraph> lower)
        {
            var old = before.Nodes.ToDictionary(node => node.Id);
            IEnumerable<GpuNode> Made(KernelGraph from, KernelGraph to)
            {
                var was = from.Nodes.ToDictionary(node => node.Id);
                return to.Nodes.Where(node => !was.TryGetValue(node.Id, out var same) || same.Op != node.Op);
            }
            var now = after.Nodes.ToDictionary(node => node.Id);
            var changed = before.Nodes.Where(node => node.Owner is not null && (!now.TryGetValue(node.Id, out var stays) || stays.Op != node.Op || !stays.Inputs.SequenceEqual(node.Inputs))).ToArray();
            foreach (var group in changed.GroupBy(node => node.Owner!))
            {
                var alone = new List<string>();
                foreach (var node in group)
                {
                    // Numbers and matrices are what a lowering may look at; any other input is only a value.
                    var inputs = new Dictionary<string, GpuNode>();
                    void Take(string id)
                    {
                        if (id == "" || inputs.ContainsKey(id)) return;
                        var source = old[id];
                        var known = source.Op == GpuOp.Constant || source.Type == GpuType.Matrix;
                        inputs.Add(id, known ? source : new() { Id = id, Op = GpuOp.ReadUniform, Type = source.Type, Uniform = "time", Owner = new("stand-in") });
                        if (known) foreach (var further in source.Inputs) Take(further);
                    }
                    foreach (var id in node.Inputs) Take(id);
                    inputs.Remove(node.Id);
                    var kernel = before with { Nodes = [.. inputs.Values, node], Writes = [] };
                    alone.AddRange(Work(group.Key, Made(kernel, GpuOwnersOf(kernel, lower))));
                }
                var more = Work(group.Key, Made(before, after)).ToList();
                foreach (var made in alone) more.Remove(made);
                lock (_lock)
                {
                    Lowered += group.Count();
                    if (more.Count > 0) Faults.Add($"{group.Key}: also becomes [{string.Join(" ", more)}] here, which it does not alone ([{string.Join(" ", alone)}])");
                }
            }
        }

        // The step for one node, with its owners and without this watch.
        private static KernelGraph GpuOwnersOf(KernelGraph kernel, Func<KernelGraph, KernelGraph> lower)
        {
            var watch = GpuIr.Watch;
            GpuIr.Watch = null;
            try { return GpuOwners.Assign(kernel, lower(kernel), "alone"); }
            finally { GpuIr.Watch = watch; }
        }

        public void Compiled(GpuIrTrace trace)
        {
            var faults = IrAccount.Compare(trace.Before, trace.After).ToList();
            foreach (var item in trace.Before.Instructions)
                if (item.Source is GpuNode node && item.Operation.Number != (uint)(node.Op == GpuOp.FCurve ? (GpuOp)GpuInstructionOpcode.CurveLut : node.Op))
                    faults.Add($"{item.Node}: {node.Op} became instruction {item.Operation.Number}");
            var declared = trace.Graph.Declared ?? [];
            var states = IrAccount.States(declared, [(trace.Before, trace.After)]);
            faults.AddRange(states.Keys.Where(node => !node.FromStep && node.Place == trace.Graph.Id).Except(declared).Select(node => $"{node}: gives instructions, but is no node of the kernel"));
            faults.AddRange(declared.Where(node => !states.ContainsKey(node)).Select(node => $"{node}: is lost: it has no instruction, and nothing says why"));
            lock (_lock)
            {
                Kernels++;
                _instructions += trace.After.Instructions.Count(item => !item.Is(IrFlags.Constant));
                foreach (var state in declared.Where(states.ContainsKey).Select(node => states[node])) _states[state] = _states.GetValueOrDefault(state) + 1;
                Faults.AddRange(faults);
            }
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Owners of the GPU's instructions: " + message);
    }
}
