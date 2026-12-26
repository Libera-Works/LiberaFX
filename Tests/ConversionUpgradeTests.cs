using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

// #564: converting files on disk for good, for the command line and MCP: a folder with every kind of case, and the Undo histories.
internal static class ConversionUpgradeTests
{
    private const int Edits = 320;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Upgrade: " + message);
    }

    private static T Wait<T>(Task<T> task) => ConversionOpeningTests.Wait(task);

    private static void Steps(params IConversionStep[] steps) => FileConversion.Chain = new([], steps);

    private static JsonElement Value(double value) => JsonSerializer.SerializeToElement(value);

    public static void Run()
    {
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-upgrade-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        var before = FileConversion.Chain;
        try
        {
            LostStates();
            Folder(directory);
        }
        finally
        {
            FileConversion.Chain = before;
            Directory.Delete(directory, true);
        }
        Console.WriteLine("Upgrade: a folder, the Undo histories, the kept originals and MCP passed.");
    }

    // A state that cannot be converted must not show the graph of another one.
    private static void LostStates()
    {
        var definition = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        GraphSnapshot State(int value) => new([new(new Guid("30000000-0000-4000-8000-000000000001"), definition.Kind, "Number", 0, 0, definition.PortType, definition.PortCategory, Parameters: [new("value", "float", Value(value))])], []);
        var block = UndoHistoryArchive.Compress([null, State(1), State(2), null, State(4), State(5)]);
        foreach (var index in new[] { 1, 2, 4, 5 })
            Require(block.Read(index).Nodes.Single().Parameters!.Single(item => item.Id == "value").Value.GetInt32() == index, $"state {index} beside a lost one is wrong.");
        foreach (var index in new[] { 0, 3 })
        {
            try { block.Read(index); }
            catch (InvalidDataException) { continue; }
            Require(false, $"the lost state {index} can be read.");
        }
    }

    private static Guid Project(string path, string name, double value, int edits = 0)
    {
        var author = new MainViewModel();
        var graph = author.RequireGraph();
        var node = graph.CreateNode(GraphNodeKind.Float);
        graph.RenameNode(node, name);
        for (var index = 0; index < edits; index++) graph.SetParameter(graph.GetNode(node.Id), "value", Value(1000 + index));
        graph.SetParameter(graph.GetNode(node.Id), "value", Value(value));
        Wait(author.SaveLocalProjectAsync(path, overwrite: true));
        author.DisposeStorageFiles();
        return node.Id;
    }

    private static void Folder(string directory)
    {
        Steps();
        var below = Directory.CreateDirectory(Path.Combine(directory, "below")).FullName;
        var (old, today, sealedPath, newer, module) = (Path.Combine(below, "Old.lfxproj"), Path.Combine(directory, "Today.lfxproj"), Path.Combine(directory, "Sealed.lfxproj"),
            Path.Combine(directory, "Newer.lfxproj"), Path.Combine(below, "Module.lfxgroup"));
        var node = Project(old, "old number", 7, Edits);
        Project(today, "new number", 7);
        Project(sealedPath, "old thirteen", 13);
        File.WriteAllText(newer, "{\"FormatVersion\":99,\"Nodes\":[],\"Connections\":[]}");
        File.WriteAllText(Path.Combine(directory, "Kept.v1.lfxproj~"), "no project");
        var definition = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        File.WriteAllBytes(module, GroupAssetLibrary.SerializeAsset(new GroupAsset(1, Guid.NewGuid(), "Module", 1, false,
            new([new(Guid.NewGuid(), definition.Kind, "old part", 0, 0, definition.PortType, definition.PortCategory, Parameters: [new("value", "float", Value(1))])], []))));
        Dictionary<string, byte[]> Files() => Directory.GetFiles(directory, "*", SearchOption.AllDirectories).ToDictionary(path => path, File.ReadAllBytes);
        var before = Files();

        Steps(new ConversionOpeningTests.NameStep());
        void States(IReadOnlyList<UpgradedFile> files, UpgradeState changed)
        {
            UpgradeState Of(string path) => files.Single(file => file.Path == path).State;
            Require(files.Count == 5 && Of(old) == changed && Of(module) == changed && Of(today) == UpgradeState.Current && Of(newer) == UpgradeState.Failed, "a file has the wrong result: " + string.Join(", ", files.Select(file => $"{Path.GetFileName(file.Path)} {file.State} {file.Error}")));
            Require(files.Single(file => file.Path == sealedPath).HasSealedNodes && files.Single(file => file.Path == newer).Error!.Contains("newer version", StringComparison.Ordinal), "a sealed node or a newer file is not named.");
        }
        var check = Wait(FileUpgrade.RunAsync(directory, write: false));
        States(check, UpgradeState.Converted);
        var history = check.Single(file => file.Path == old);
        Require(history is { HistoryBlocks: > 1, HistorySteps: > Edits, LostSteps: 0, KeptAs: null }, $"the undo steps are not counted: {history}");
        Require(Same(before, Files()), "a check wrote something.");
        var refused = Wait(FileUpgrade.RunAsync(old, write: true, _ => "It is open."));
        Require(refused.Single() is { State: UpgradeState.Failed, Error: "It is open." } && Same(before, Files()), "a file that must not be written was written.");

        // The same call of MCP does the work.
        var main = new MainViewModel();
        var opened = Wait(main.OpenLocalProjectAsync(today));
        var answer = JsonNode.Parse(Wait(Task.Run(() => ProjectFileMcpTools.Upgrade(main, directory, write: true))))!;
        Require((int)answer["files"]! == 5 && (int)answer["current"]! == 1 && (int)answer["written"]! == 3 && (int)answer["historySteps"]! == check.Sum(file => file.HistorySteps), "MCP says something else: " + answer);
        foreach (var path in new[] { old, module, sealedPath })
            Require(File.ReadAllBytes(Path.ChangeExtension(path, ".v1" + Path.GetExtension(path) + "~")).SequenceEqual(before[path]), "the original is not kept: " + path);
        Require(File.ReadAllBytes(today).SequenceEqual(before[today]) && !Files().Keys.Any(path => path.Contains(".tmp", StringComparison.Ordinal)), "a current file was written, or a temporary one is left.");
        Require(Encoding.UTF8.GetString(File.ReadAllBytes(module)).Contains("\n  ", StringComparison.Ordinal), "a module lost its lines.");
        var written = Files();
        States(Wait(FileUpgrade.RunAsync(directory, write: true)), UpgradeState.Current);
        Require(Same(written, Files()), "a second run writes again.");

        // Without the step, every old state is in today's form for good.
        Steps();
        Require(Wait(FileUpgrade.RunAsync(newer, write: false)).Single().State == UpgradeState.Failed, "without a step, a newer file counts as current.");
        var reader = new MainViewModel();
        var workspace = Wait(reader.OpenLocalProjectAsync(old)).Workspace;
        for (var steps = 0; steps < Edits; steps++)
        {
            Require(workspace.History.Undo(), "an undo step is missing.");
            var name = workspace.CreateSnapshot().Nodes.Single(item => item.Id == node).Name;
            Require(name == "new number", $"the undo step {steps} is '{name}'.");
        }
        foreach (var each in new[] { main, reader }) each.DisposeStorageFiles();
        Require(opened.FileKey is not null, "the open project was closed.");

        static bool Same(Dictionary<string, byte[]> left, Dictionary<string, byte[]> right) =>
            left.Count == right.Count && left.All(pair => right.TryGetValue(pair.Key, out var other) && other.AsSpan().SequenceEqual(pair.Value));
    }
}
