using System.Buffers.Binary;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

public static class CustomNodeCompilationTests
{
    public static void Run()
    {
        var exampleDirectory = FindExampleDirectory();
        var definitions = GraphNodeDefinition.LoadDirectory(exampleDirectory, out var warnings);
        Require(warnings.Count == 0 && definitions.Count == 2, "Custom node example definitions must validate.");

        var options = new JsonSerializerOptions
        {
            PropertyNameCaseInsensitive = true,
            Converters = { new JsonStringEnumConverter() }
        };
        var scaleGraph = JsonSerializer.Deserialize<GraphSnapshot>(
            File.ReadAllText(Path.Combine(exampleDirectory, "..", "Graphs", "CustomScaleGraph.json")), options)!;
        var scaleProgram = VfxProgram.Compile(scaleGraph);
        var scaleBytes = scaleProgram.ToBinary();
        Require(BinaryPrimitives.ReadUInt16LittleEndian(scaleBytes.AsSpan(4)) == LiberaFx.Models.FormatVersions.VfxProgram,
            "A project custom node must compile to custom-kernel bytecode.");
        Require(scaleProgram.CustomInstructions.Count == 1 &&
                scaleProgram.CustomInstructions[0].Inputs.Length == 2 &&
                scaleProgram.CustomInstructions[0].Inputs.All(input => input.SourceIndex >= 0),
            "Typed custom inputs must compile to indexed dependencies.");
        // #398: the C++ of a project's node is in the game only. The load check of an export does not take that for a fault.
        var scalePackage = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(scaleGraph));
        Require(LiberaFx.Services.Native.PackageLoadCheck.Load(scalePackage) is 12 && LiberaFx.Services.Native.PackageLoadCheck.Refusal(scalePackage) is null,
            "A package with a node that only the game has is not refused.");

        var signalGraph = JsonSerializer.Deserialize<GraphSnapshot>(
            File.ReadAllText(Path.Combine(exampleDirectory, "..", "Graphs", "CustomSignalGraph.json")), options)!;
        var signalProgram = VfxProgram.Compile(signalGraph);
        var route = signalProgram.CustomInstructions.First(item =>
            item.TypeId == Guid.Parse("c3de3377-59ae-4a2d-8991-7f38e5d82112"));
        Require(route.BranchCount == 2 &&
                route.Inputs.Length == 1 && route.Inputs[0].SourceIndex >= 0 &&
                route.BranchTargets.Any(target => target >= 0),
            "Signal nodes must preserve parameter inputs and indexed branches.");
        var profiles = new TeamProfilesService(Path.Combine(AppDataDirectory.Root, "custom-node-compiler-profiles.json"));
        Require(profiles.Save(profiles.Active.Id, "Custom compiler fixtures", "", exampleDirectory), profiles.Status);
        using var catalog = new NodeDefinitionCatalog(profiles);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var scalar = workspace.CreateNode(GraphNodeKind.Float);
        var routeDefinition = definitions.Single(definition => definition.Runtime?.Execution == "signal");
        var firstRoute = workspace.CreateNode(routeDefinition.Kind);
        var secondRoute = workspace.CreateNode(routeDefinition.Kind);
        var sequence = workspace.CreateNode(GraphNodeKind.Sequence);
        Require(workspace.TryConnectNodes(scalar, firstRoute, out _, "amount"),
            "The editor must accept parameter input on a signal node.");
        Require(workspace.TryConnectNodes(firstRoute, sequence, out _, "signal", "next") &&
                workspace.TryConnectNodes(sequence, secondRoute, out _, "enter", "then_0"),
            "The editor must connect actual signal pins, not the node's other input categories.");
        Require(!workspace.TryConnectNodes(firstRoute, secondRoute, out _, "amount", "done"),
            "The editor must reject signal-to-parameter pin connections.");
        var thirdRoute = workspace.CreateNode(routeDefinition.Kind);
        var fourthRoute = workspace.CreateNode(routeDefinition.Kind);
        Require(!workspace.TryConnectNodes(firstRoute, thirdRoute, out _, "enter", "next") &&
                workspace.TryConnectNodes(sequence, thirdRoute, out _, "enter", "then_1") &&
                workspace.TryConnectNodes(firstRoute, fourthRoute, out _, "enter", "done"),
            "Each custom Signal output must accept its own ordered targets.");
        var fanout = VfxProgram.Compile(workspace.CreateSnapshot());
        var fanoutRoute = fanout.CustomInstructions.Single(item => item.NodeId == firstRoute.Id);
        var sequenceRoute = fanout.CustomInstructions.Single(item => item.NodeId == sequence.Id);
        var next = routeDefinition.OutputPorts!.Where(port => port.Category == GraphPortCategory.Signal)
            .ToList().FindIndex(port => port.Id == "next");
        var done = routeDefinition.OutputPorts!.Where(port => port.Category == GraphPortCategory.Signal)
            .ToList().FindIndex(port => port.Id == "done");
        Require(next >= 0 && done >= 0 &&
                fanout.TypedInstructions[fanoutRoute.BranchTargets[next]].NodeId == sequence.Id &&
                fanoutRoute.BranchAdditionalTargets[next].Length == 0 &&
                fanout.TypedInstructions[sequenceRoute.BranchTargets[0]].NodeId == secondRoute.Id &&
                fanout.TypedInstructions[sequenceRoute.BranchAdditionalTargets[0].Single()].NodeId == thirdRoute.Id &&
                fanout.TypedInstructions[fanoutRoute.BranchTargets[done]].NodeId == fourthRoute.Id &&
                fanoutRoute.BranchAdditionalTargets[done].Length == 0,
            "Custom Signal fan-out must retain target order separately for each output.");
        GameCode(workspace, firstRoute.Id, scalar.Id, scaleGraph);
    }

    // #328: the editor has no C++ of the game. The node says so, without a red frame, and so do its owner and a measurement.
    private static void GameCode(GraphWorkspaceViewModel workspace, Guid route, Guid number, GraphSnapshot scale)
    {
        GraphNodeViewModel Shown(Guid id) => workspace.Nodes.Single(node => node.Id == id);
        Require(Shown(route) is { RunsGameCode: true, HasCardNote: true, HasDiagnostics: false }, $"A C++ node is marked: '{Shown(route).DiagnosticText}'.");
        Require(Shown(number) is { RunsGameCode: false, HasCardNote: false }, "LIBERA FX's own nodes are not marked.");
        var custom = scale.Nodes.First(node => GraphNodeDefinition.Find(node.Kind)!.Name == "Custom Scale");
        var group = FinishFixtures.Node("SpawnableGroup") with { ChildGraph = scale };
        var outer = FinishFixtures.Node("SpawnableGroup") with { ChildGraph = new([group], []) };
        var notes = GraphWorkspaceViewModel.GameCodeNotes(new([outer, FinishFixtures.Node("OnStart")], []), NodePlace.Effect).ToArray();
        Require(notes.Length == 1 && notes[0].NodeId == outer.Id && !notes[0].Itself && notes[0].Note.Contains(custom.Name, StringComparison.Ordinal),
            "The owner of a graph with a C++ node, at any depth, names the node.");
        var refused = Refused(scale);
        Require(refused.NeedsGameCode && !refused.Message.Contains("result", StringComparison.Ordinal), "A measurement says what is missing: " + refused.Message);
        Require(LiberaFx.ViewModels.Main.MainViewModel.DescribePlayError(refused) == LocalizationService.Shared.Get("Editor.GameCode.CannotPlay") &&
            LiberaFx.ViewModels.Main.MainViewModel.DescribePlayError(new NativeHostException(2)).Contains("result 2", StringComparison.Ordinal), "Other results keep their number.");

        static NativeHostException Refused(GraphSnapshot graph)
        {
            try { EffectLengthMeasurement.Measure(graph, PreviewNativeLibrary.ResolveLibraryPath(), 60); }
            catch (NativeHostException error) { return error; }
            throw new InvalidOperationException("The editor cannot play a C++ node of the game.");
        }
    }

    internal static string FindExampleDirectory()
    {
        var packaged = Path.Combine(AppContext.BaseDirectory, "Core", "examples", "CustomNodes");
        if (File.Exists(Path.Combine(packaged, "CustomScale.json"))) return packaged;
        for (DirectoryInfo? directory = new(Environment.CurrentDirectory);
             directory is not null; directory = directory.Parent)
        {
            var candidate = Path.Combine(directory.FullName, "Core", "examples", "CustomNodes");
            if (File.Exists(Path.Combine(candidate, "CustomScale.json"))) return candidate;
        }
        throw new DirectoryNotFoundException("Core/examples/CustomNodes was not found from the working directory.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
