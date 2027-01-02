using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

/// <summary>#399 Add spray and Add foam: the right click on a water, what it adds, the waters it refuses, and the MCP tool.</summary>
internal static class WaterSprayTests
{
    public static void Run()
    {
        var plain = OwnerWiring.MoveProviders(BundledSamples.Open("Fluid3DWater"));
        var water = GpuPointSetSources.ScopeWaters(plain).Single();
        Require(WaterSpray.Problem(plain, water.Id) is null, "A water of the effect can have spray.");

        var once = WaterSpray.Add(plain, water.Id, out var drops);
        Check(once, 1);
        Require(once.Nodes.All(node => node.Kind.Value != "GpuParticle"), "The drops are a Particle that runs on the GPU.");
        var card = once.Nodes.Single(node => node.Id == drops);
        Require(card.Name == "Spray drops" && card.ChildGraph!.Nodes.Any(node => node.ChildGraph?.Nodes.Any(inner => inner.GroupAsset?.Id == StandardModules.EndInWaterId) == true),
            "The drops end by the module End in Water.");
        Require(plain.Nodes.All(node => once.Nodes.Any(other => other.Id == node.Id)), "Nothing of the effect is lost.");
        // Two sprays of one water stand beside each other.
        Check(WaterSpray.Add(once, water.Id, out _), 2);
        // Foam beside the spray: its own points and its own particle, which floats by the module.
        var both = WaterSpray.Add(once, water.Id, out var patches, foam: true);
        Check(both, 1, 1);
        var foam = both.Nodes.Single(node => node.Id == patches);
        Require(foam.Name == WaterSpray.FoamName && foam.ChildGraph!.Nodes.Any(node => node.ChildGraph?.Nodes.Any(inner => inner.GroupAsset?.Id == StandardModules.StayOnWaterId) == true),
            "The foam floats by the module Stay on Water.");
        Check(WaterSpray.Add(Renamed(plain, water.Id, "Wasser \"1\": {a}"), water.Id, out _, foam: true), 0, 1);
        // A name with letters that mean something in the text of a kernel.
        var odd = Renamed(plain, water.Id, "Wasser \"1\": {a}");
        Check(WaterSpray.Add(odd, water.Id, out _), 1);

        Require(WaterSpray.Problem(Renamed(plain, water.Id, " "), water.Id) == "Fluid3D.AddSpray.NoName", "A water needs a name.");
        var local = GraphLayers.LocalField(plain)!;
        var twin = plain with { Nodes = [.. plain.Nodes.Select(node => node.Id != local.Id ? node : node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, water with { Id = Guid.NewGuid() }] } })] };
        Require(WaterSpray.Problem(twin, water.Id) == "Fluid3D.AddSpray.SameName", "Two waters with one name are refused.");
        var definition = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        var grouped = new GraphSnapshot([new(Guid.NewGuid(), definition.Kind, "Group", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: plain)], []);
        Require(WaterSpray.Problem(grouped, water.Id) == "Fluid3D.AddSpray.InGroup", "A water in a Spawnable Group is refused.");

        VerifyEditor(plain, water.Id);
        Console.WriteLine("Add spray: the cards, a second spray, odd names, the refused waters, the menu, undo and the MCP tool passed.");
    }

    private static void Check(GraphSnapshot graph, int sprays, int foams = 0)
    {
        var table = PointSetTable.Extract(RunsOnLowering.Lower(graph));
        foreach (var (foam, count) in new[] { (false, sprays), (true, foams) })
            Require(table.Sets.Count(set => set is { Events: PointSetTable.SprayEvents, CpuRead: false } && set.Spray!.Foam == foam) == count, $"{count} Event Points of the water, foam {foam}.");
        var package = SpawnableGroupPackage.Compile(graph);
        Require(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms).Contains(sprays > 0 ? "\"perEvent\":30" : "\"perEvent\":1", StringComparison.Ordinal), "The drops and the patches are born at the points, on the GPU.");
        Require(FluidSprayTests.Load(SpawnableGroupPackageBinary.Serialize(package)).Length == 0, "Core loads the effect.");
    }

    private static GraphSnapshot Renamed(GraphSnapshot graph, Guid id, string name) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => (node.Id == id ? node with { Name = name } : node) with { ChildGraph = node.ChildGraph is { } child ? Renamed(child, id, name) : null })]
    };

    private static void VerifyEditor(GraphSnapshot document, Guid water)
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(document);
        var window = new Window { Width = 1200, Height = 700, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.ShowLocalFieldOverview();
            Pump(window);
            var view = window.GetLogicalDescendants().OfType<LocalFieldView>().Single();
            var card = view.GetLogicalDescendants().OfType<Border>().Single(item => item.Name == "LocalField_" + water.ToString("N"));
            var items = ((MenuFlyout)card.ContextFlyout!).Items.OfType<MenuItem>().ToArray();
            var item = items.Single(entry => entry.Name == "AddSpray");
            var foam = items.Single(entry => entry.Name == "AddFoam");
            Require(item is { Name: "AddSpray", IsEnabled: true } && (string?)item.Header == LocalizationService.Shared.Get("Fluid3D.AddSpray"), "A right click on the water offers Add spray.");
            var before = graph.CreateSnapshot();
            item.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            Pump(window);
            Require(!graph.IsLocalFieldOverview && graph.SelectedNodes is [{ Name: "Spray drops" }], "The Effect Graph opens with the new particle selected.");
            Check(graph.CreateSnapshot(), 1);
            Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo step takes everything back.");

            foam.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            Pump(window);
            Require(graph.SelectedNodes is [{ Name: WaterSpray.FoamName }], "Add foam selects the new particle.");
            Check(graph.CreateSnapshot(), 0, 1);
            Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo step takes the foam back.");

            Task<string> Tool(string id, bool foam = false)
            {
                var task = SprayMcpTools.AddSpray(new ActiveGraphProvider(graph), id, foam);
                while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
                return task;
            }
            var answer = System.Text.Json.JsonDocument.Parse(Tool(water.ToString()).Result).RootElement;
            Require(graph.CreateSnapshot().Nodes.Any(node => node.Id == answer.GetProperty("gpuParticleNodeId").GetGuid()), "The tool names the particle that it made.");
            Check(graph.CreateSnapshot(), 1);
            Require(Tool(water.ToString(), foam: true).Result.Length > 0, "The tool answers for foam.");
            Check(graph.CreateSnapshot(), 1, 1);
            Require(Tool(Guid.NewGuid().ToString()).Exception?.InnerException?.Message.Contains("not a Fluid 3D with water", StringComparison.Ordinal) == true, "The tool refuses another node.");
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
