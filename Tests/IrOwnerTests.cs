using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2.4): an instruction belongs to one node, and several nodes never become one instruction. For the programs of every
/// bundled sample, on the GPU and in the pictures here, and on the CPU in CpuIrWatch: each node becomes the operators that it becomes alone, no pass changes what an instruction does, and every node is accounted for. IrTests
/// (Converter/Gpu.Tests) has the passes and what the account refuses.
/// </summary>
internal static class IrOwnerTests
{
    public static void Run()
    {
        JoinedOperatorsAreFound();
        JoinedStepsAreFound();
        CpuIrWatch.JoinedNodesAreFound();
        CodeNodesOwnNothing();
        LinesOfAContentOwnThemselves();
        NodesOfTheTrial();
        var samples = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj", SearchOption.AllDirectories);
        var watch = new Watch();
        var cpu = new CpuIrWatch();
        var pictures = new PictureWatch();
        SharedPointNames.Current = BundledSamples.AllSharedNames; // the project of the samples
        // Not on this thread, which is the user interface's: reading a project comes back to it.
        Task.Run(() => Parallel.ForEach(samples.Order(StringComparer.Ordinal), new ParallelOptions { MaxDegreeOfParallelism = 6 }, path =>
        {
            (GpuIr.Watch, PixelIr.Watch) = (watch, pictures);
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
            finally { (GpuIr.Watch, PixelIr.Watch) = (null, null); VfxProgram.Watch = null; }
        })).GetAwaiter().GetResult();
        SharedPointNames.ResetCurrent();
        Require(watch.Faults.Count == 0, $"{watch.Faults.Count} faults:\n  " + string.Join("\n  ", watch.Faults.Distinct().Take(40)));
        Require(watch.Kernels > 500 && watch.Translated > 5000 && watch.Lowered > 25 && samples.Length > 90, "The samples were compiled: " + watch);
        Require(pictures.Faults.Count == 0, $"{pictures.Faults.Count} faults of pictures:\n  " + string.Join("\n  ", pictures.Faults.Distinct().Take(40)));
        Require(pictures.Pictures > 300 && pictures.Lowered > 3000, "The pictures of the samples were compiled: " + pictures);
        Console.WriteLine($"PASS owners of the GPU's instructions: {samples.Length} samples, {watch}");
        Console.WriteLine($"PASS owners of the pictures' steps: {pictures}");
        cpu.Check();
        Console.WriteLine($"PASS owners of the CPU's instructions: {cpu}");
    }

    /// <summary>#612: the text of a Code node is many nodes. Each has its own instructions, and the card has none, on both sides.</summary>
    private static void CodeNodesOwnNothing()
    {
        foreach (var gpu in new[] { false, true })
        {
            var (graph, card, nodes) = CodeTextTests.ForOwners(gpu);
            var seen = new OwnersSeen(new CpuIrWatch(), new Watch());
            (VfxProgram.Watch, GpuIr.Watch) = (seen, seen);
            try { EnginePackageExport.Compile(new GroupCompilationResolver([]).Resolve(graph, "code.lfxproj") with { AssetId = graph.AssetId }, "code"); }
            finally { (VfxProgram.Watch, GpuIr.Watch) = (null, null); }
            Require(seen.Faults.Count == 0, "A Code node: " + string.Join("\n  ", seen.Faults));
            bool Is(string owner, Guid id) => owner.Contains(id.ToString("D"), StringComparison.OrdinalIgnoreCase) || owner.Contains(id.ToString("N"), StringComparison.OrdinalIgnoreCase);
            Require(seen.Owners.Count > 0 && !seen.Owners.Any(owner => Is(owner, card)), "The card of a Code node owns an instruction.");
            // A kernel has names of its own for its nodes (docs/design/code-node.md, section 5). That none is missing there is seen by CodeTextTests, which compares with cards.
            var calculations = graph.Nodes.SelectMany(All).Where(node => nodes.Contains(node.Id) && !GroupBoundarySchema.IsInput(node.Kind) && !GroupBoundarySchema.IsOutput(node.Kind)).ToArray();
            Require(calculations.Length == 12, $"The text has {calculations.Length} calculations.");
            if (!gpu) Require(calculations.All(node => seen.Owners.Any(owner => Is(owner, node.Id))), "A calculation of a Code node has no owner: " + string.Join(", ", calculations.Where(node => !seen.Owners.Any(owner => Is(owner, node.Id))).Select(node => node.Name)));
        }
        static IEnumerable<GraphNodeSnapshot> All(GraphNodeSnapshot node) => (node.ChildGraph?.Nodes ?? []).SelectMany(All).Prepend(node);
    }

    /// <summary>#648: each line of a content has its own instructions, and the table says which card and line that is. The card itself is nobody's owner, unless a line has its id.</summary>
    private static void LinesOfAContentOwnThemselves()
    {
        foreach (var (name, graph, hand) in NodeContentTests.ForOwners())
        {
            var owners = new Dictionary<Guid, NodeContent.Owner>();
            var lines = NodeContentTests.Everything(NodeContent.Expand(graph, owners)).SelectMany(item => item.Nodes).Where(node => owners.ContainsKey(node.Id)).ToArray();
            OwnersSeen Compiled(GraphSnapshot snapshot)
            {
                var watch = new OwnersSeen(new CpuIrWatch(), new Watch());
                (VfxProgram.Watch, GpuIr.Watch) = (watch, watch);
                try { EnginePackageExport.Compile(snapshot, "content"); }
                finally { (VfxProgram.Watch, GpuIr.Watch) = (null, null); }
                Require(watch.Faults.Count == 0, $"Contents in {name}: " + string.Join("\n  ", watch.Faults));
                return watch;
            }
            var (seen, byHand) = (Compiled(graph), Compiled(hand));
            bool Owns(Guid id) => OwnsIn(seen, id);
            static bool OwnsIn(OwnersSeen seen, Guid id) => seen.Owners.Any(owner => owner.Contains(id.ToString("D"), StringComparison.OrdinalIgnoreCase) || owner.Contains(id.ToString("N"), StringComparison.OrdinalIgnoreCase));
            Require(lines.Length > 30 && lines.All(node => owners[node.Id].CardName.Length > 0), $"{name}: {lines.Length} lines.");
            foreach (var card in NodeContentTests.Everything(graph).SelectMany(item => item.Nodes).Where(node => NodeContent.Is(node.Kind) && lines.All(line => line.Id != node.Id)))
                Require(!Owns(card.Id), $"{name}: the card '{card.Name}' owns an instruction.");
            // Some nodes have no instruction of their own in every graph, such as Compose Vector3, which only says where its numbers are. So the same lines have one as by hand.
            var other = lines.Where(node => Owns(node.Id) != OwnsIn(byHand, node.Id)).Select(node => $"{owners[node.Id].CardName}/{owners[node.Id].Line}").ToArray();
            Require(other.Length == 0, $"{name}: not as by hand, where a line has an instruction: {string.Join(", ", other)}");
            // A kernel has names of its own for its nodes, and the card beside them. The nodes by hand, when they get the card, say which cards have an instruction there:
            // one whose lines all become other nodes before, as those of a matrix do, has none.
            if (name.Contains("ContentInGpuParticles", StringComparison.Ordinal))
            {
                var wanted = Compiled(ContentCards.Mark(hand, owners)).InStages;
                var cards = owners.Values.DistinctBy(line => line.Card).ToArray();
                string Names(IEnumerable<Guid> ids) => string.Join(", ", ids.Select(id => cards.FirstOrDefault(line => line.Card == id)?.CardName ?? id.ToString()).Order(StringComparer.Ordinal));
                Require(seen.InStages.SetEquals(wanted), $"{name}: the kernel has instructions of the cards {Names(seen.InStages)}, and by hand of {Names(wanted)}.");
                Require(seen.InStages.Count * 2 > cards.Length, $"{name}: only {seen.InStages.Count} of {cards.Length} cards have an instruction: {Names(seen.InStages)}.");
            }
            var owned = lines.Count(node => Owns(node.Id));
            Require(owned > 20 || name.Contains("Gpu", StringComparison.Ordinal), $"{name}: only {owned} of {lines.Length} lines have an instruction.");
        }
    }

    /// <summary>#648, step 9: no instruction of a node of the trial is without an owner, and its lines are among the owners. In a Spawn or Update kernel the card is named beside the stage.</summary>
    private static void NodesOfTheTrial() => TrialNodeTests.EachGraph((name, graph) =>
    {
        var lines = new Dictionary<Guid, NodeContent.Owner>();
        NodeContent.Expand(graph, lines);
        var watch = new OwnersSeen(new CpuIrWatch(), new Watch());
        (VfxProgram.Watch, GpuIr.Watch) = (watch, watch);
        try { EnginePackageExport.Compile(graph, "trial"); }
        finally { (VfxProgram.Watch, GpuIr.Watch) = (null, null); }
        Require(watch.Faults.Count == 0, $"{name}: " + string.Join("\n  ", watch.Faults));
        foreach (var card in lines.GroupBy(line => line.Value.Card))
            Require(watch.InStages.Contains(card.Key) || card.Any(line => watch.Owners.Any(owner => owner.Contains(line.Key.ToString("D"), StringComparison.OrdinalIgnoreCase) || owner.Contains(line.Key.ToString("N"), StringComparison.OrdinalIgnoreCase))),
                $"{name}: no line of '{card.First().Value.CardName}' owns an instruction, and no instruction of a kernel has the card.");
    });

    /// <summary>The two watches, and the names of all owners. <see cref="InStages"/>: the cards whose lines the instructions of a Spawn or Update kernel are. There the stage is the owner, and the card stands beside it.</summary>
    private sealed class OwnersSeen(CpuIrWatch cpu, Watch gpu) : ICpuIrWatch, IGpuIrWatch
    {
        public HashSet<string> Owners { get; } = new(StringComparer.Ordinal);
        public HashSet<Guid> InStages { get; } = [];
        public IReadOnlyList<string> Faults => [.. cpu.Faults, .. gpu.Faults];
        public void Translated(VfxProgram program, IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires,
            Func<IReadOnlyList<GraphNodeSnapshot>, IReadOnlyList<GraphConnectionSnapshot>, VfxProgram> compile) => cpu.Translated(program, nodes, wires, compile);
        public void Encoded(VfxProgram program, CpuIrTrace trace, byte[] bytes)
        {
            Owners.UnionWith(trace.Nodes.Concat(trace.Before.Instructions.Concat(trace.After.Instructions).Select(item => item.Node)).Select(node => node.ToString()));
            cpu.Encoded(program, trace, bytes);
        }
        void IGpuIrWatch.Translated(IrNode node, IReadOnlyList<GpuNode> kernel, IReadOnlyList<GpuNode> alone) => ((IGpuIrWatch)gpu).Translated(node, kernel, alone);
        void IGpuIrWatch.Lowered(KernelGraph before, KernelGraph after, Func<KernelGraph, KernelGraph> lower) => ((IGpuIrWatch)gpu).Lowered(before, after, lower);
        public void Compiled(GpuIrTrace trace)
        {
            Owners.UnionWith((trace.Graph.Declared ?? []).Concat(trace.After.Instructions.Select(item => item.Node)).Select(node => node.ToString()));
            if (trace.Graph.Stage != KernelStage.Render) InStages.UnionWith(trace.After.Instructions.SelectMany(item => item.Node.Cards).Where(card => card.Length > 0).Select(Guid.Parse));
            gpu.Compiled(trace);
        }
    }

    /// <summary>x * y + z of three nodes, compiled and then joined by a pass, or by the lowering of the Add, or with a step in the packet that no instruction gives.</summary>
    private static void JoinedStepsAreFound()
    {
        PictureNode Node(PictureKind kind, params int[] inputs) => new(Guid.NewGuid(), kind, inputs, new float[12]);
        PictureNode[] nodes = [Node(PictureKind.ParticleColor), Node(PictureKind.LodFade), Node(PictureKind.Multiply, 1, 2), Node(PictureKind.Add, 3, 1), Node(PictureKind.Uv)];
        PictureWatch Watched(Action<SeenPicture> change)
        {
            var (first, watch) = (new Recorder(), new PictureWatch());
            PixelIr.Watch = first;
            try { PixelProgramCompiler.Compile(nodes, 4); }
            finally { PixelIr.Watch = null; }
            var seen = first.Seen!;
            change(seen);
            ((IPixelIrWatch)watch).Compiled(seen.Nodes, seen.Before, seen.After, seen.Steps);
            return watch;
        }
        Require(Watched(_ => { }) is { Faults.Count: 0, Pictures: 1 } right && right.State(IrNodeState.Unread) == 1, "A picture as the converter makes it is accepted.");
        var joined = Watched(seen =>
        {
            var add = seen.After.Instructions.Single(item => item.IsStep && item.Kind == PixelStepKind.Add);
            var product = add.Inputs[0].Value;
            add.Operation = PixelOperations.Of(PixelStepKind.MultiplyAdd);
            add.Inputs = [.. product.Inputs, add.Inputs[1]];
            seen.After.Remove(item => item == product ? new(IrNodeState.Unread) : null);
        });
        Require(joined.Faults.Any(fault => fault.StartsWith(nodes[3].Id.ToString(), StringComparison.Ordinal)), "A pass that joins a Multiply and an Add must be found.");
        var written = Watched(seen => seen.Steps[^1] = seen.Steps[^1] with { Written = seen.Steps[^1].Written with { Kind = PixelStepKind.MultiplyAdd } });
        Require(written.Faults.Count > 0, "A step in the packet that is not its instruction must be found.");
        var forgotten = Watched(seen => seen.Nodes.Add(new("forgotten")));
        Require(forgotten.Faults.Any(fault => fault.StartsWith("forgotten: is lost", StringComparison.Ordinal)), "A node that is forgotten must be found.");
        var lowering = new PictureWatch();
        ((IPixelIrWatch)lowering).Lowered(new("sum"), [PixelStepKind.MultiplyAdd], [PixelStepKind.Add]);
        Require(lowering.Faults.Count == 1, "A lowering that looks at what a node reads must be found.");
    }

    private sealed record SeenPicture(List<IrNode> Nodes, IrProgram Before, IrProgram After, List<(IrInstruction Made, PixelStep Written)> Steps);

    private sealed class Recorder : IPixelIrWatch
    {
        public SeenPicture? Seen { get; private set; }
        public void Lowered(IrNode node, IReadOnlyList<PixelStepKind> here, IReadOnlyList<PixelStepKind> alone) { }
        public void Compiled(IReadOnlyCollection<IrNode> nodes, IrProgram before, IrProgram after, IReadOnlyList<(IrInstruction Made, PixelStep Written)> steps) =>
            Seen = new([.. nodes], before, after, [.. steps]);
    }

    private sealed class PictureWatch : IPixelIrWatch
    {
        private readonly Lock _lock = new();
        private readonly Dictionary<IrNodeState, int> _states = [];
        private int _steps;
        public List<string> Faults { get; } = [];
        public int Pictures { get; private set; }
        public int Lowered { get; private set; }
        public int State(IrNodeState state) => _states.GetValueOrDefault(state);
        public override string ToString() => $"{Pictures} pictures, {_steps} steps, {Lowered} nodes lowered alone; " + string.Join(", ", _states.OrderBy(item => item.Key).Select(item => $"{item.Key} {item.Value}"));

        void IPixelIrWatch.Lowered(IrNode node, IReadOnlyList<PixelStepKind> here, IReadOnlyList<PixelStepKind> alone)
        {
            lock (_lock)
            {
                Lowered++;
                if (!here.SequenceEqual(alone)) Faults.Add($"{node}: becomes [{string.Join(" ", here)}] here and [{string.Join(" ", alone)}] alone");
            }
        }

        void IPixelIrWatch.Compiled(IReadOnlyCollection<IrNode> nodes, IrProgram before, IrProgram after, IReadOnlyList<(IrInstruction Made, PixelStep Written)> steps)
        {
            var faults = IrAccount.Compare(before, after, foldsAcrossCards: true).ToList();
            faults.AddRange(before.Instructions.Concat(after.Instructions).Select(item => (item, Fault: IrCatalogue.Fault(item, inputTypes: false, resultType: false))).Where(pair => pair.Fault is not null)
                .Select(pair => $"{pair.item.Node}: against the catalogue: {pair.Fault}"));
            var there = after.Instructions.ToHashSet();
            foreach (var (made, written) in steps)
                if (!there.Contains(made) || made.Kind != written.Kind || made.Variant != written.Variant || Enumerable.Range(0, 4).Any(input => made.Input(input) is null != (Input(written, input) == PixelProgram.NoInput)))
                    faults.Add($"{made.Node}: its instruction {made.Kind} is written as {written}");
            // One step may stand there twice (it is calculated again when the registers are full), but every instruction does.
            faults.AddRange(PixelIr.Steps(after).Except(steps.Select(step => step.Made)).Select(item => $"{item.Node}: its instruction {item.Kind} is not written"));
            var states = IrAccount.States(nodes, [(before, after)]);
            faults.AddRange(states.Keys.Where(node => !node.FromStep).Except(nodes).Select(node => $"{node}: gives steps, but is no node of the picture"));
            faults.AddRange(nodes.Where(node => !states.ContainsKey(node)).Select(node => $"{node}: is lost: it has no step, and nothing says why"));
            lock (_lock)
            {
                Pictures++;
                _steps += PixelIr.Steps(after).Count();
                foreach (var state in nodes.Where(states.ContainsKey).Select(node => states[node])) _states[state] = _states.GetValueOrDefault(state) + 1;
                Faults.AddRange(faults);
            }
        }

        private static int Input(PixelStep step, int input) => input switch { 0 => step.A, 1 => step.B, 2 => step.C, _ => step.D };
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
        try { _ = new CompiledRegisterKernel(GpuIr.Lower(kernel with { Nodes = [.. kernel.Nodes.Where(node => node.Id is not ("product" or "sum")), Node("sum", GpuOp.Add, "x", "z") with { Owner = kernel.Nodes[4].Owner }] }), GpuParticleRecord.Fixed); }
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
                if (item.Source is GpuNode node && item.Operation.Number != (uint)(node.Op == GpuOp.FCurve ? (GpuOp)GpuInstructionOpcode.CurveLut : node.Op) &&
                    // #523: a further output of a World Field takes its value from the search that its node began.
                    !(node.Op == GpuOp.WorldField && item.Operation.Number == (uint)GpuInstructionOpcode.WorldFieldOutput))
                    faults.Add($"{item.Node}: {node.Op} became instruction {item.Operation.Number}");
            faults.AddRange(trace.Before.Instructions.Concat(trace.After.Instructions).Select(item => (item, Fault: IrCatalogue.Fault(item, inputTypes: true))).Where(pair => pair.Fault is not null)
                .Select(pair => $"{pair.item.Node}: against the catalogue: {pair.Fault}"));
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
