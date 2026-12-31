using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Language;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>#562: --kernel-conversion [part of a file name] [folder for the converted files]. Every tracked GPU particle, with its kernels
/// and with the graphs that the conversion makes of them: the same particles must have the same values.</summary>
internal static partial class KernelConversionTests
{
    private const int Steps = 150, Particles = 5;

    public static void Run(string? only, string? folder)
    {
        var root = GodotPackagePreviewTests.FindRepositoryRoot();
        var files = new[] { "Editor/Assets/Samples", "Tests/PastAssets", "Samples", "Plugins/Godot/Tests", "Tools/FinishedGame" }
            .SelectMany(place => Directory.EnumerateFiles(Path.Combine(root, place), "*.lfxproj", SearchOption.AllDirectories)).Order(StringComparer.Ordinal);
        int same = 0, refused = 0, different = 0;
        foreach (var file in files)
        {
            var name = Path.GetRelativePath(root, file).Replace('\\', '/');
            if (only is not null && !name.Contains(only, StringComparison.OrdinalIgnoreCase)) continue;
            var old = AsSaved(file);
            var (made, result) = With(new([], [new GpuKernelsToNodesStep()]), () => EarlierForm.Steps(old)!.Value);
            if (!result.Changed && result.Notes.Count == 0) continue;
            foreach (var note in result.Notes.Where(note => note.Kind == ConversionNoteKind.CouldNotConvert)) { refused++; Console.WriteLine($"{note.Kind}\t{name}\t{note.Path}\t{note.Text}"); }
            if (folder is not null) File.WriteAllText(Path.Combine(folder, Path.GetFileName(file)), EffectPrinter.Print(made).Write());
            if (result.Notes.Any(note => note.Kind == ConversionNoteKind.CouldNotConvert)) continue;
            foreach (var note in result.Notes.Where(note => note.Kind == ConversionNoteKind.Changed))
            {
                string verdict;
                try { verdict = Compare(old, made, note.NodeId); }
                catch (Exception error) when (error is not OutOfMemoryException)
                {
                    verdict = "ERROR " + (error is GpuValidationException check ? string.Join("; ", check.Diagnostics.Take(2).Select(item => item.Code + ": " + item.Message))
                        : $"{error.GetType().Name}: {error.Message}").ReplaceLineEndings(" ");
                }
                if (verdict.StartsWith("same", StringComparison.Ordinal)) same++; else different++;
                Console.WriteLine($"{verdict}\t{name}\t{note.Path}");
            }
        }
        if (only is null) { AsksAboutLifetime(root); EveryOperator(); }
        Console.WriteLine($"Kernels as graphs: {same} the same, {different} not, {refused} refused.");
        if (different > 0) throw new InvalidOperationException("The conversion of kernels changes particles.");
    }

    /// <summary>A Spawn kernel without a Lifetime may mean 1 or 2 seconds, so the conversion writes none and asks.</summary>
    private static void AsksAboutLifetime(string root)
    {
        var graph = AsSaved(Path.Combine(root, "Tests/PastAssets/GpuPointSetBand/GpuPointSetBand.lfxproj"));
        graph = graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Kind.Value != "GpuParticle" ? node : node with
            {
                Parameters = [.. node.Parameters!.Select(item =>
                {
                    if (item.Id != "gpuState") return item;
                    var state = JsonNode.Parse(item.Value.GetRawText())!;
                    var writes = state["program"]!["kernels"]!.AsArray().First(kernel => (string?)kernel!["id"] == "spawn")!["writes"]!.AsArray();
                    writes.Remove(writes.First(write => (string?)write!["attribute"] == "Lifetime"));
                    return item with { Value = System.Text.Json.JsonSerializer.SerializeToElement(state) };
                })]
            })]
        };
        var (made, result) = With(new([], [new GpuKernelsToNodesStep()]), () => EarlierForm.Steps(graph)!.Value);
        static bool WritesLife(GraphSnapshot level) => level.Connections.Any(wire => wire.TargetPortId == "life") || level.Nodes.Any(node => node.ChildGraph is { } child && WritesLife(child));
        if (result.Notes.Count(note => note.Kind == ConversionNoteKind.PleaseCheck && note.Text.Contains("Lifetime", StringComparison.Ordinal)) != 1 || WritesLife(made))
            throw new InvalidOperationException("The conversion must ask about a missing Lifetime and write none.");
    }

    /// <summary>The graph as the file has it: opening a file runs the steps (#564), and here they are what is tested.</summary>
    private static GraphSnapshot AsSaved(string file)
    {
        using var asSaved = new EarlierFiles();
        using var stream = File.OpenRead(file);
        return Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph;
    }

    private static T With<T>(ConversionChain chain, Func<T> work)
    {
        var usual = FileConversion.Chain;
        FileConversion.Chain = chain;
        try { return work(); }
        finally { FileConversion.Chain = usual; }
    }

    private static GraphNodeSnapshot? Find(GraphSnapshot graph, Guid id) =>
        graph.Nodes.FirstOrDefault(node => node.Id == id) ?? graph.Nodes.Select(node => node.ChildGraph is { } child ? Find(child, id) : null).FirstOrDefault(node => node is not null);

    private static bool Wired(GraphSnapshot graph, Guid id) => graph.Connections.Any(wire => wire.TargetNodeId == id && wire.TargetPortId == "emitterMatrix") ||
        graph.Nodes.Any(node => node.ChildGraph is { } child && Wired(child, id));

    /// <summary>Today's card as the compiler makes a GPU particle of it.</summary>
    private static GpuProgram Lowered(GraphSnapshot made, Guid id) => GpuParticleEditorService.ReadState(Find(
        RunsOnLowering.Lower(VariableLowering.Lower(GroupExposedItems.Materialize(FixedChoiceLowering.Lower(GpuKernelGroups.Expand(ConstraintMatrixLowering.Lower(made)))))), id)!).Program;

    private static string Compare(GraphSnapshot old, GraphSnapshot made, Guid id)
    {
        var before = GpuParticleEditorService.ReadState(Find(GpuKernelGroups.PrepareStages(GpuKernelGroups.Expand(old)), id)!).Program;
        // A wire on the matrix of the emitter turned what the Spawn wrote (GpuProgramDelivery).
        if (Wired(old, id)) before = before with { TransformEmitterShape = true };
        var after = Lowered(made, id);
        if (after.Capacity != before.Capacity || (after.Seed ?? 1) != (before.Seed ?? 1)) return "DIFFERS in its capacity or its seed";
        GpuProgram one = GpuCompiler.Lower(before), two = GpuCompiler.Lower(after);
        var worst = 0d;
        var where = "";
        var shown = false;
        for (var particle = 1ul; particle <= Particles; particle++)
        {
            StageTrialTests.Twin Twin(GpuProgram program) => new(program, before.Seed ?? 1, particle, particle - 1, 0.5, [1, 2, 3], true);
            var (first, second) = (Twin(one), Twin(two));
            for (var step = 0; step < Steps && (first.Alive || second.Alive); step++)
            {
                if (first.Alive != second.Alive) return $"DIFFERS at step {step}: only the {(first.Alive ? "kernel" : "graph")}'s particle {particle} lives";
                foreach (var (attribute, words) in first.State)
                {
                    if (attribute.StartsWith("__", StringComparison.Ordinal)) continue;
                    double Apart(uint[] other) => words.Zip(other).Max(pair => pair.First == pair.Second ? 0 : attribute == "Seed" ? 1
                        : Math.Abs((double)BitConverter.UInt32BitsToSingle(pair.First) - BitConverter.UInt32BitsToSingle(pair.Second)) / Math.Max(1, Math.Abs(BitConverter.UInt32BitsToSingle(pair.First))));
                    // An attribute of the author has a number of its own in the new form, one for each lane.
                    var apart = second.State.TryGetValue(attribute, out var value) ? Apart(value) : words.Where(word => word != 0).Select(word => second.State
                        .Where(item => item.Key == "Location" || item.Key.StartsWith("Custom", StringComparison.Ordinal)).SelectMany(item => item.Value)
                        .Select(other => Math.Abs((double)BitConverter.UInt32BitsToSingle(word) - BitConverter.UInt32BitsToSingle(other)) / Math.Max(1, Math.Abs(BitConverter.UInt32BitsToSingle(word))))
                        .DefaultIfEmpty(9).Min()).DefaultIfEmpty(0).Max();
                    if (!(apart <= worst)) (worst, where) = (apart, $"{attribute} of particle {particle} at step {step}");
                }
                if (worst > 1e-5 && !shown && Environment.GetEnvironmentVariable("LFX_SHOW") is not null)
                {
                    shown = true;
                    foreach (var (twin, label) in new[] { (first, "kernel"), (second, "graph") })
                        foreach (var (attribute, words) in twin.State)
                            Console.WriteLine($"{label} STATE particle {particle} step {step} {attribute} {string.Join(' ', words.Select(BitConverter.UInt32BitsToSingle))}");
                }
                // Each step starts from the same values, so that a last bit does not grow through a noise over the steps.
                foreach (var (attribute, words) in first.State)
                    if (second.State.ContainsKey(attribute) && !attribute.StartsWith("Custom", StringComparison.Ordinal)) second.State[attribute] = [.. words];
                first.Update(0.5 + (step + 1) / 60d, 1 / 60d);
                second.Update(0.5 + (step + 1) / 60d, 1 / 60d);
            }
        }
        if (worst > 1e-5 && Environment.GetEnvironmentVariable("LFX_SHOW") is not null)
            foreach (var program in new[] { one, two })
                foreach (var node in program.Kernels.SelectMany(kernel => kernel.Nodes))
                    Console.WriteLine($"{(program == one ? "kernel" : "graph")} {node.Id} {node.Op} {node.Type} ({string.Join(' ', node.Inputs)}) [{string.Join(' ', node.Value)}] {node.Resource} {node.ComponentIndex} {node.Uniform} {node.Attribute}");
        return worst <= 1e-4 ? $"same ({worst:0.0e0})" : $"DIFFERS by {worst:0.0e0}: {where}";
    }
}
