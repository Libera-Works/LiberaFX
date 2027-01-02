using System.Diagnostics;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #648, step 5c (docs/design/nodes-out-of-the-body.md, section 4.2): in CPU particles and on the GPU the fixed part of a card's own content is a number. Nothing else is: not a card
/// without a content, not a number of another card, nothing in the Effect Graph. The passes alone are in IrTests (Converter/Gpu.Tests).
/// </summary>
internal static class ContentFoldTests
{
    internal sealed class Programs : ICpuIrWatch, IGpuIrWatch
    {
        private readonly Lock _lock = new();
        public List<(IrProgram Before, IrProgram After)> All { get; } = [];
        private void Add(IrProgram before, IrProgram after) { lock (_lock) All.Add((before, after)); }
        public void Translated(VfxProgram program, IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires,
            Func<IReadOnlyList<GraphNodeSnapshot>, IReadOnlyList<GraphConnectionSnapshot>, VfxProgram> compile) { }
        public void Encoded(VfxProgram program, CpuIrTrace trace, byte[] bytes) { lock (_lock) OnCpu += trace.After.Folded.Count; Add(trace.Before, trace.After); }
        public void Lowered(KernelGraph before, KernelGraph after, Func<KernelGraph, KernelGraph> lower) { }
        public void Translated(IrNode node, IReadOnlyList<GpuNode> kernel, IReadOnlyList<GpuNode> alone) { }
        public void Compiled(GpuIrTrace trace) => Add(trace.Before, trace.After);

        public IEnumerable<IrInstruction> Calculations => All.SelectMany(item => item.After.Instructions).Where(item => !item.Is(IrFlags.Constant));
        /// <summary>Of <see cref="Folded"/>, those in programs of the CPU.</summary>
        public int OnCpu { get; private set; }
        public int Folded => All.Sum(item => item.After.Folded.Count);
        /// <summary>Which instruction stands for which other one, in every program.</summary>
        public string Shared => string.Join("|", All.Select(item => string.Join(",", item.After.Fates.Where(fate => fate.Value.Why == IrNodeState.Shared).OrderBy(fate => fate.Key).Select(fate => $"{fate.Key}>{fate.Value.By!.Id}"))));
    }

    internal static Programs Compiled(GraphSnapshot graph)
    {
        var seen = new Programs();
        (VfxProgram.Watch, GpuIr.Watch) = (seen, seen);
        try { EnginePackageExport.Compile(graph, "fold"); }
        finally { (VfxProgram.Watch, GpuIr.Watch) = (null, null); }
        return seen;
    }

    /// <summary>A Render Graph of the CPU has a program of the CPU, whose numbers stay live, and the same as a kernel of the GPU, where the fixed part of a content is a number.</summary>
    internal static bool Folds((string File, string Graph) place) => !place.File.Contains("EffectGraph", StringComparison.Ordinal);

    public static void Run()
    {
        foreach (var place in NodeContentTests.Places)
        {
            OneCardAndTwo(place);
            NoPairMore(place);
        }
        CallsAhead();
        InAGroupOfAKernel();
        NumbersOfAKernel();
        CopiesOfAnEffect();
        WithoutCore();
        Console.WriteLine("PASS the fixed part of a content is a number");
    }

    /// <summary>1 + (3 - 1) * 0.5 in one card. The next card reads it, with fixed numbers of its own; then two cards without a content, with fixed numbers too.</summary>
    private static void OneCardAndTwo((string File, string Graph) place)
    {
        string[] lines =
        [
            "first = ContentTests.Mix(a: 1, b: 3, part: 0.5)",
            "second = ContentTests.Mix(a: first, b: 5, part: 0.5)",
            "three = 1 + 2",
            "nine = three * 3",
            "final = vector3(first, second, nine)"
        ];
        var ids = new[] { "first", "second", "three", "nine" }.ToDictionary(name => name, NodeContentTests.Given);
        var seen = Compiled(NodeContentTests.Host(place, lines, ids));
        int Of(string card) => seen.Calculations.Count(item => item.Node.Cards.Contains(ids[card].ToString("N")));
        if (!Folds(place))
        {
            Require(seen.Folded == 0, $"{place}: its numbers stay live, so nothing becomes a number.");
            return;
        }
        Require(seen.Folded == 3 * seen.All.Count(item => item.After.Folded.Count > 0) && seen.Folded > 0, $"{place}: {seen.Folded} instructions became a number, not the three of the first card in each program.");
        Require(seen.OnCpu == (place.File.Contains("CpuParticles", StringComparison.Ordinal) ? seen.Folded : 0), $"{place}: {seen.OnCpu} of {seen.Folded} numbers are in programs of the CPU.");
        Require(Of("first") == 0, $"{place}: the first card has {Of("first")} instructions, though all of it is fixed.");
        Require(Of("second") > 0 && Of("second") % 3 == 0, $"{place}: the second card reads another one, and has {Of("second")} instructions instead of three.");
        var two = seen.All.Sum(item => item.After.Instructions.Count(made => made.Node.Cards.Count == 0 && !made.Is(IrFlags.Constant) && made.Operation.Op == IrOp.Multiply && made.Inputs is [{ Value: { } sum }, { Value: { } number }] &&
            number.Is(IrFlags.Constant) && sum.Operation.Op == IrOp.Add && sum.Inputs.All(input => input.Value.Is(IrFlags.Constant))));
        Require(two > 0, $"{place}: two cards without a content keep both instructions.");
        // The number itself: 2, in exact bits.
        Require(seen.All.SelectMany(item => item.After.Instructions).Any(item => item.Is(IrFlags.Constant) && item.Node.Cards.Contains(ids["first"].ToString("N")) && item.Words!.Contains(BitConverter.SingleToUInt32Bits(2))), $"{place}: 1 + (3 - 1) * 0.5 is 2.");
    }

    /// <summary>The same equal values are calculated once with the fold and without it.</summary>
    private static void NoPairMore((string File, string Graph) place)
    {
        var cards = NodeContentTests.ForOwners().Single(item => item.Name == $"{place.File}, {place.Graph}").Graph;
        var (with, without) = (Compiled(cards), Compiled(NodeContent.Expand(cards)));
        Require(without.Folded == 0 && with.Folded > 0 == Folds(place), $"{place}: {with.Folded} instructions became a number.");
        Require(with.Shared == without.Shared && with.Shared.Contains('>'), $"{place}: other values are calculated once than without the fold.");
        Require(!Folds(place) || with.Calculations.Count() < without.Calculations.Count(), $"{place}: {with.Calculations.Count()} instructions with the fold, {without.Calculations.Count()} without it.");
    }

    /// <summary>A call of a function that the catalogue lists under "ahead" is calculated too. A random number is not, nor a denormal result, nor a function of a card without a content.</summary>
    private static void CallsAhead()
    {
        var ids = new[] { "first", "second", "large", "alone", "unread" }.ToDictionary(name => name, NodeContentTests.Given);
        foreach (var place in NodeContentTests.Places.Where(place => place.File.Contains("CpuParticles", StringComparison.Ordinal)))
        {
            var seen = Compiled(NodeContentTests.Host(place, ["first = ContentTests.Ahead(a: NUMBER, b: 1)", "second = ContentTests.Ahead(a: NUMBER, b: -100)", "large = ContentTests.Ahead(a: NUMBER, b: 1000)", "alone = max(1, 3)", "unread = sqrt(NUMBER)", "readsFirst = first.root + first.drawn", "firstAndLarge = first + large", "final = vector3(firstAndLarge, second, alone)"], ids));
            string Of(string card) => string.Join(" | ", seen.All.Select(program => string.Join(", ", program.After.Instructions.Where(item => !item.Is(IrFlags.Constant) && item.Node.Cards.Contains(ids[card].ToString("N")))
                .Select(item => item.Operation.Op).Order())).Where(text => text.Length > 0).Distinct());
            Require(Of("first") == "Add, Add, Add, CallParameter, CallParameter", $"{place}: the first card has {Of("first")}, and only its three sums and its two random numbers stay: nobody reads the second one, nor the root.");
            Require(seen.Calculations.Any(item => item.Node.Id == ids["unread"].ToString("D")), $"{place}: a function of the author that nobody reads stays.");
            Require(Of("second") == "Add, Add, Add, CallParameter, CallParameter", $"{place}: the second card has {Of("second")}, and its function with a denormal result stays too.");
            Require(Of("large") == "Add, Add, Add, CallParameter, CallParameter", $"{place}: the third card has {Of("large")}, and its function that is too large stays too: it tells the author.");
            Require(seen.Calculations.Any(item => item.Operation.Op == IrOp.CallParameter && item.Node.Cards.Count == 0 && item.Inputs.Count == 2 && item.Inputs.All(input => input.Value.Is(IrFlags.Constant))), $"{place}: a card without a content keeps its function.");
        }
    }

    /// <summary>A Graph Group in a kernel is translated in a way of its own, and its nodes go into the kernel as text. The card inside is folded as in every other place.</summary>
    private static void InAGroupOfAKernel()
    {
        var mix = NodeContentTests.Node("Mix");
        GraphNodeSnapshot Of(string kind, params (string Id, string Type, object Value)[] values) => ValueLogicTests.Node(kind, values);
        var (input, output, sum) = (Of("GroupInputFloat", ("value", "float", 0.25d)), Of("GroupOutputFloat"), Of("Add"));
        var card = new GraphNodeSnapshot(Guid.NewGuid(), mix.Kind, "first", 0, 0, mix.PortType, mix.PortCategory, Parameters: [.. new[] { ("a", 1d), ("b", 3d), ("part", 0.5) }
            .Select(item => new NodeParameterSnapshot(item.Item1, "float", System.Text.Json.JsonSerializer.SerializeToElement(item.Item2)))]);
        var group = Of("GraphGroup") with { ChildGraph = new([input, output, sum, card], [new(input.Id, sum.Id, "a"), new(card.Id, sum.Id, "b", mix.OutputPorts?[0].Id), new(sum.Id, output.Id, null, GraphNodeDefinition.Find(sum.Kind)!.OutputPorts?[0].Id)]) };
        var seen = Compiled(new([GpuKernelGroupTests.Particle((group, input, output), true)], []));
        var own = seen.All.SelectMany(item => item.After.Instructions).Where(item => item.Node.Cards.Contains(card.Id.ToString("N"))).ToArray();
        Require(own.Length > 0 && own.All(item => item.Is(IrFlags.Constant)) && own.Any(item => item.Words!.Contains(BitConverter.SingleToUInt32Bits(2))) && seen.Folded > 0,
            $"A group in a kernel: {seen.Folded} instructions became a number, and {own.Count(item => !item.Is(IrFlags.Constant))} of {own.Length} of the card are left.");
    }

    /// <summary>A number of a card in a kernel, or in a Render Graph of the CPU, needs a new conversion: a folded one can never be old. In the Effect Graph it goes live, and nothing is folded.</summary>
    private static void NumbersOfAKernel()
    {
        foreach (var place in NodeContentTests.Places)
        {
            var ids = new[] { "first" }.ToDictionary(name => name, NodeContentTests.Given);
            GraphSnapshot With(string part) => NodeContentTests.Host(place, [$"first = ContentTests.Mix(a: 1, b: 3, part: {part})", "final = vector3(first, 1, 2)"], ids);
            var live = LiberaFx.Services.Preview.PackageParameterDelta.TryCreatePayload(With("0.5"), With("0.25"), 1, out _);
            Require(live == !Folds(place), $"{place}: a changed number {(live ? "goes live, though it is folded" : "needs a new conversion")}.");
        }
    }

    /// <summary>Two copies of one effect have cards of other ids. They are still the same effect, or its body would be in the package twice.</summary>
    private static void CopiesOfAnEffect()
    {
        static GraphSnapshot Line(Guid? card) => new([new(Guid.NewGuid(), GraphNodeKind.Float, "line", 0, 0, "Float", GraphPortCategory.Parameter) { ContentCard = card }], []);
        Require(GraphSnapshot.EquivalentIgnoringIds(Line(Guid.NewGuid()), Line(Guid.NewGuid())) && !GraphSnapshot.EquivalentIgnoringIds(Line(Guid.NewGuid()), Line(null)), "The card of a line is an id, and ids do not count.");
    }

    /// <summary>What a conversion gives does not depend on Core's library: the same bytes, or a clear stop that writes nothing.</summary>
    private static void WithoutCore()
    {
        var folder = Directory.CreateTempSubdirectory("liberafx-content-core-").FullName;
        try
        {
            foreach (var (file, graph) in NodeContentTests.Places.Where(Folds).DistinctBy(place => place.File))
            {
                var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
                workspace.InitializeFromSnapshot(NodeContentTests.Host((file, graph), ["half = ContentTests.Mix(a: 1, b: 3, part: 0.5)", "final = vector3(half, 1, 2)"]));
                using var project = new MemoryStream();
                new ProjectFileService().SaveAsync(project, workspace).GetAwaiter().GetResult();
                var input = Directory.CreateDirectory(Path.Combine(folder, file)).FullName;
                File.WriteAllBytes(Path.Combine(input, file + ".lfxproj"), project.ToArray());
                foreach (var core in new[] { true, false })
                {
                    var output = Path.Combine(folder, $"{file}-{core}");
                    var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["batch", input, output, "--nodes", NodeContentTests.Nodes]) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
                    // No other library is taken for one that is named and is not there.
                    if (!core) start.Environment["LIBERAFX_PREVIEW_NATIVE_LIBRARY"] = Path.Combine(folder, "no-such-library");
                    using var process = Process.Start(start)!;
                    var printed = process.StandardOutput.ReadToEndAsync();
                    var errors = process.StandardError.ReadToEnd();
                    process.WaitForExit();
                    var written = Directory.Exists(output) ? Directory.GetFiles(output, "*", SearchOption.AllDirectories).Length : 0;
                    Require(core ? process.ExitCode == 0 && written > 0 : process.ExitCode != 0 && written == 0 && errors.Contains("cannot find its native Core", StringComparison.Ordinal),
                        $"{file} {(core ? "with" : "without")} Core: exit {process.ExitCode}, {written} files: {errors}{printed.Result}");
                }
            }
        }
        finally { Directory.Delete(folder, recursive: true); }
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
