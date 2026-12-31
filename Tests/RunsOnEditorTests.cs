using System.Text;
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using static ValueLogicTests;

namespace LiberaFx.Tests;

/// <summary>#562 (docs/design/cpu-gpu-parity.md §4): what an author sees of "Runs on". --runs-on-editor</summary>
internal static class RunsOnEditorTests
{
    private static readonly JsonElement Cpu = JsonSerializer.SerializeToElement(RunsOnSetting.Cpu), Gpu = JsonSerializer.SerializeToElement(RunsOnSetting.Gpu);

    public static void Run()
    {
        Texts();
        ThereAndBack();
        Sentences();
        Lists();
        Hints();
        Console.WriteLine("Runs on in the editor: the switch and back, sentences, pins, lists and MCP passed.");
    }

    // The sentence of a compile error is the English text of the editor.
    private static void Texts()
    {
        foreach (var (key, text) in RunsOnProblems.Texts)
            Require(LocalizationService.Shared.GetEnglishOrDefault("RunsOn.Why." + key, "") == text, $"RunsOn.Why.{key} says something else in the editor.");
    }

    /// <summary>Every Particle card of every sample goes to the GPU and back: the same file, one undo step each, and quick on the largest one.</summary>
    private static void ThereAndBack()
    {
        var folder = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Editor", "Assets", "Samples");
        var (slowest, slowestName, cards) = (0.0, "", 0);
        foreach (var file in Directory.EnumerateFiles(folder, "*.lfxproj").Order(StringComparer.Ordinal))
        {
            GraphSnapshot loaded;
            using (var stream = File.OpenRead(file)) loaded = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph;
            if (!RunsOnTests.Cards(loaded).Any()) continue;
            var name = Path.GetFileNameWithoutExtension(file);
            var history = new UndoRedoManager();
            var graph = new GraphWorkspaceViewModel(history);
            graph.InitializeFromSnapshot(loaded);
            var before = graph.CreateSnapshot();
            var bytes = Saved(before);
            foreach (var id in graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.BaseDefinition.Kind) && !RunsOnSetting.OnGpu(node.Parameters, node.Name)).Select(node => node.Id).ToArray())
            {
                var card = graph.GetNode(id)!;
                cards++;
                var pins = (card.VisibleInputPorts.Select(port => port.Id).ToArray(), card.VisibleOutputPorts.Select(port => port.Id).ToArray());
                graph.SetParameter(card, RunsOnSetting.ParameterId, Gpu);
                var there = graph.CreateSnapshot();
                Require(!GraphSnapshot.ContentEquals(before, there) && there.Connections.SequenceEqual(before.Connections), $"{name}/{card.Name}: the switch changes one number and no wire.");
                var watch = Stopwatch.StartNew();
                RunsOnProblems.All(there);
                if (watch.Elapsed.TotalMilliseconds is var time && time > slowest && cards > 1) (slowest, slowestName) = (time, name + "/" + card.Name);
                history.Undo();
                Require(Same(Saved(graph.CreateSnapshot()), bytes), $"{name}/{card.Name}: Undo is one step back. {Difference(Saved(graph.CreateSnapshot()), bytes)}");
                history.Redo();
                card = graph.GetNode(id)!; // Undo and Redo make the cards again
                graph.SetParameter(card, RunsOnSetting.ParameterId, Cpu);
                Require(Same(Saved(graph.CreateSnapshot()), bytes), $"{name}/{card.Name}: back on the CPU the file is another one. {Difference(Saved(graph.CreateSnapshot()), bytes)}");
                Require(card.VisibleInputPorts.Select(port => port.Id).SequenceEqual(pins.Item1) && card.VisibleOutputPorts.Select(port => port.Id).SequenceEqual(pins.Item2),
                    $"{name}/{card.Name}: back on the CPU the pins are as they were.");
                Require(card.NotDrawn?.OnGpu is null, $"{name}/{card.Name}: back on the CPU nothing is grey.");
            }
        }
        Console.WriteLine($"{cards} cards went to the GPU and back. What does not run is found in {slowest:0.0} ms at most ({slowestName}).");
    }

    private static byte[] Saved(GraphSnapshot graph)
    {
        var fresh = new GraphWorkspaceViewModel(new UndoRedoManager());
        fresh.InitializeFromSnapshot(graph);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, fresh).GetAwaiter().GetResult();
        // The history of a new document has new ids each time; what is compared is the effect.
        var file = JsonNode.Parse(stream.ToArray())!.AsObject();
        file.Remove("history"); file.Remove("assetId"); // a file without one gets a new one
        return Encoding.UTF8.GetBytes(file.ToJsonString());
    }

    private static string Difference(byte[] now, byte[] before)
    {
        var at = now.AsSpan().CommonPrefixLength(before);
        string Around(byte[] file) => Encoding.UTF8.GetString(file.AsSpan(Math.Max(0, Math.Min(at, file.Length) - 80)..Math.Min(file.Length, at + 80)));
        return $"Now: {Around(now)} Before: {Around(before)}";
    }

    private static bool Same(byte[] a, byte[] b) => a.AsSpan().SequenceEqual(b);

    private static GraphNodeSnapshot Stage(GraphNodeSnapshot card, string name) => card.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == name);

    /// <summary>A value, a Signal and a second renderer that do not run on the GPU: the card, the nodes, the Problems list and MCP say the same.</summary>
    private static void Sentences()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var card = graph.CreateNode(new("CpuParticle")).Id;
        graph.RenameNode(graph.GetNode(card), "Sparks");
        var update = Stage(graph.CreateSnapshot().Nodes.Single(node => node.Id == card), "CpuParticleUpdate").Id;
        graph.EnterScopeGraph([card, update]);
        var wind = graph.CreateNode(new("CpuParticleOutputFloat"), 0, 500);
        graph.RenameNode(wind, "Wind strength");
        var start = graph.CreateNode(new("CpuParticleInputSignal"), 0, 600);
        var windId = wind.Id;
        graph.EnterScopeGraph([]);
        var signalPin = CpuParticleSchema.PortId(start.Id);
        Require(graph.GetNode(card).VisibleInputPorts.Any(port => port.Id == signalPin), "On the CPU the Signal pin is there.");

        var answer = JsonNode.Parse(ChatRun(LiberaFxMcpTools.SetParameter(new ActiveGraphProvider(graph), card.ToString(), RunsOnSetting.ParameterId, Gpu)))!;
        var told = answer["notRunning"]!.AsArray();
        Require(told.Count == 2 && told.Any(item => (string?)item!["reason"] == "'Wind strength' does not run on the GPU: it gives a value to the Effect Graph." && !(bool)item["effectStillPlays"]!) &&
            told.Any(item => (string?)item!["nodeId"] == start.Id.ToString("D") && (bool)item["effectStillPlays"]!), $"MCP says what does not run: {told.ToJsonString()}");
        var sparks = graph.GetNode(card);
        Require(sparks is { HasOnGpuText: true, HasNotDrawnMark: true, IsNotDrawn: false, NotDrawn.Count: 2 } && sparks.OnGpuText.Contains("Wind strength", StringComparison.Ordinal),
            $"The card says the first sentence and how many there are: '{sparks.OnGpuText}'.");
        Require(!sparks.VisibleInputPorts.Any(port => port.Id == signalPin), "On the GPU a Signal pin without a wire is not shown.");
        Require(!sparks.InlineParameters.Any(item => item.Id == "queueCapacity") && sparks.Definition.Parameters.First(item => !item.Hidden).Id == RunsOnSetting.ParameterId,
            "Runs on is the first setting, and the queue of the CPU is not shown.");
        Require(graph.TypeProblems.Count(problem => problem.Node == sparks) == 2, "The Problems list has both.");
        graph.TypeProblems.First(problem => problem.Message.Contains("Wind strength", StringComparison.Ordinal)).SelectCommand.Execute(null);
        Require(graph.SelectedNode?.Id == windId && graph.GetNode(windId) is { IsNotDrawn: true, HasDiagnostics: true } && graph.GetNode(windId).DiagnosticToolTip!.Contains("Wind strength", StringComparison.Ordinal),
            "A click goes to the node, which is grey, with the sentence and an error.");
        Require(graph.GetNode(start.Id) is { IsNotDrawn: true, HasDiagnostics: false }, "A Signal is grey and no error.");
        try { Converter.Cpu.SpawnableGroupPackage.Compile(graph.DocumentSnapshot()); throw new Exception("A missing value is an error."); }
        catch (InvalidDataException error)
        {
            Require(error.Message.Contains("'Wind strength' does not run on the GPU: it gives a value to the Effect Graph.", StringComparison.Ordinal), $"The compiler says the same: {error.Message}");
        }
        graph.DeleteNode(graph.GetNode(windId));
        Converter.Cpu.SpawnableGroupPackage.Compile(graph.DocumentSnapshot());
    }

    /// <summary>What the editor says of the end of an effect, of its lengths and of what is read back is the same for an old GPU particle and for the card made of it.</summary>
    private static void Hints()
    {
        var (effects, said) = (0, 0);
        var problems = new List<string>();
        foreach (var file in Directory.EnumerateFiles(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "PastAssets"), "*.lfxproj", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            GraphSnapshot old;
            using (new EarlierFiles())
            using (var stream = File.OpenRead(file)) old = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph;
            if (EarlierForm.Steps(old) is not { Result: { Changed: true } result, Graph: var today } || result.Notes.Any(note => note.Kind == LiberaFx.Conversion.ConversionNoteKind.CouldNotConvert)) continue;
            effects++;
            foreach (var (what, look) in new (string, Func<GraphSnapshot, string>)[]
            {
                ("lifetime", graph => Services.Gpu.GpuRootLifetime.InEditor(graph) is { } life ? $"{life.Seconds:0.####} {string.Join(' ', life.Unbounded.Select(program => program.Name))}" : "none"),
                ("goes on", graph => string.Join(' ', IdleEndHints.GoesOn(graph).Select(item => $"{item.Node.Name}:{item.Cause}"))),
                ("end", graph => string.Join(' ', IdleEndHints.Of(graph))),
                ("counts", graph => RootFlow.Build(graph).Effect.ToString()),
                ("points", graph => string.Join(' ', (GraphLayers.Find(graph, GraphLayer.Attribute)?.ChildGraph?.Nodes ?? []).Select(node => $"{node.Name}:{Services.Gpu.GpuPointSetSources.Lag(graph, node)}"))),
                ("fields", graph => string.Join(' ', new[] { GraphLayers.Find(graph, GraphLayer.Field), GraphLayers.LocalField(graph) }.SelectMany(layer => layer?.ChildGraph?.Nodes ?? [])
                    .Select(node => $"{node.Name}:{Services.Gpu.GpuFieldReadback.Sources(graph, node).Count}:{Services.Gpu.GpuParticleFieldBinding.Lag(graph, node)}")))
            })
            {
                var (before, now) = (look(old), look(today));
                said += before.Length;
                if (before != now) problems.Add($"{Path.GetFileNameWithoutExtension(file)}, {what}: '{before}' is '{now}' now");
            }
        }
        Require(effects > 10 && said > 0 && problems.Count == 0, $"{effects} effects; the editor says something else of a converted one:\n" + string.Join('\n', problems));
        Console.WriteLine($"The hints of {effects} effects are the same for the old GPU particle and for the card.");
    }

    private static string ChatRun(Task<string> task)
    {
        while (!task.IsCompleted) Avalonia.Threading.Dispatcher.UIThread.RunJobs();
        return task.GetAwaiter().GetResult();
    }

    /// <summary>The lists of a card on the GPU leave out what does not run there; the exact name finds it, grey and with the reason.</summary>
    private static void Lists()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var card = graph.CreateNode(new("CpuParticle")).Id;
        var update = Stage(graph.CreateSnapshot().Nodes.Single(node => node.Id == card), "CpuParticleUpdate").Id;
        IReadOnlySet<GraphNodeKind> Offered()
        {
            graph.EnterScopeGraph([card, update]);
            var kinds = graph.CreatableNodeKinds();
            return kinds.ToHashSet();
        }
        var onCpu = Offered();
        graph.EnterScopeGraph([]);
        graph.SetParameter(graph.GetNode(card), RunsOnSetting.ParameterId, Gpu);
        var onGpu = Offered();
        Require(onGpu.IsSubsetOf(onCpu) && onGpu.Contains(new("CpuParticleSetPosition")) && onGpu.Contains(new("Multiply")) && onGpu.Contains(new("CpuParticleInputFloat")) && !onGpu.Contains(new("CpuParticleOutputFloat")),
            $"The GPU offers {onGpu.Count} of {onCpu.Count} nodes; not on the CPU: {string.Join(' ', onGpu.Except(onCpu))}");
        var definition = GraphNodeDefinition.Find(new("CpuParticleOutputFloat"))!;
        var found = NodeCatalogViewModel.NamedButNotHere(graph, definition.Name, GraphNodeDefinition.Core, null);
        Require(found is [{ CanCreate: false } entry] && entry.UnavailableText!.Contains(definition.Name, StringComparison.Ordinal), $"The exact name finds the node with its reason: {found.Count}.");
        Console.WriteLine($"Nodes in the Update of a card: {onCpu.Count} on the CPU, {onGpu.Count} on the GPU.");
    }
}
