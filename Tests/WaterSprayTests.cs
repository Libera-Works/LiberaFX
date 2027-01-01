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
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

/// <summary>#399 Add spray: the right click on a water, what it adds, the waters it refuses, and the MCP tool.</summary>
internal static class WaterSprayTests
{
    public static void Run()
    {
        var plain = SampleOwnerWiring.MoveProviders(ParticleSamples.Create("Fluid3DWater"));
        var water = GpuPointSetSources.ScopeWaters(plain).Single();
        Require(ParticleSamples.SprayProblem(plain, water.Id) is null, "A water of the effect can have spray.");

        var once = ParticleSamples.AddSpray(plain, water.Id, out var drops);
        Check(once, 1);
        Require(once.Nodes.All(node => node.Kind.Value != "GpuParticle"), "The drops are a Particle that runs on the GPU.");
        var card = once.Nodes.Single(node => node.Id == drops);
        Require(card.Name == ParticleSamples.SprayDropsName && card.ChildGraph!.Nodes.Any(node => node.ChildGraph?.Nodes.Any(inner => inner.GroupAsset?.Id == CpuParticleModuleLibrary.EndInWaterId) == true),
            "The drops end by the module End in Water.");
        Require(plain.Nodes.All(node => once.Nodes.Any(other => other.Id == node.Id)), "Nothing of the effect is lost.");
        // Two sprays of one water stand beside each other.
        Check(ParticleSamples.AddSpray(once, water.Id, out _), 2);
        // A name with letters that mean something in the text of a kernel.
        var odd = Renamed(plain, water.Id, "Wasser \"1\": {a}");
        Check(ParticleSamples.AddSpray(odd, water.Id, out _), 1);

        Require(ParticleSamples.SprayProblem(Renamed(plain, water.Id, " "), water.Id) == "Fluid3D.AddSpray.NoName", "A water needs a name.");
        var local = GraphLayers.LocalField(plain)!;
        var twin = plain with { Nodes = [.. plain.Nodes.Select(node => node.Id != local.Id ? node : node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, water with { Id = Guid.NewGuid() }] } })] };
        Require(ParticleSamples.SprayProblem(twin, water.Id) == "Fluid3D.AddSpray.SameName", "Two waters with one name are refused.");
        var definition = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        var grouped = new GraphSnapshot([new(Guid.NewGuid(), definition.Kind, "Group", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: plain)], []);
        Require(ParticleSamples.SprayProblem(grouped, water.Id) == "Fluid3D.AddSpray.InGroup", "A water in a Spawnable Group is refused.");

        VerifyEditor(plain, water.Id);
        Console.WriteLine("Add spray: the cards, a second spray, odd names, the refused waters, the menu, undo and the MCP tool passed.");
    }

    private static void Check(GraphSnapshot graph, int sprays)
    {
        var table = PointSetTable.Extract(RunsOnLowering.Lower(graph));
        Require(table.Sets.Count(set => set is { Events: PointSetTable.SprayEvents, CpuRead: false }) == sprays, $"{sprays} Event Points of the water.");
        var package = SpawnableGroupPackage.Compile(graph);
        Require(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms).Contains("\"perEvent\":30", StringComparison.Ordinal), "The drops are born at the points, on the GPU.");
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
            var item = ((MenuFlyout)card.ContextFlyout!).Items.OfType<MenuItem>().First();
            Require(item is { Name: "AddSpray", IsEnabled: true } && (string?)item.Header == LocalizationService.Shared.Get("Fluid3D.AddSpray"), "A right click on the water offers Add spray.");
            var before = graph.CreateSnapshot();
            item.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            Pump(window);
            Require(!graph.IsLocalFieldOverview && graph.SelectedNodes is [{ Name: ParticleSamples.SprayDropsName }], "The Effect Graph opens with the new particle selected.");
            Check(graph.CreateSnapshot(), 1);
            Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo step takes everything back.");

            Task<string> Tool(string id)
            {
                var task = SprayMcpTools.AddSpray(new ActiveGraphProvider(graph), id);
                while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
                return task;
            }
            var answer = System.Text.Json.JsonDocument.Parse(Tool(water.ToString()).Result).RootElement;
            Require(graph.CreateSnapshot().Nodes.Any(node => node.Id == answer.GetProperty("gpuParticleNodeId").GetGuid()), "The tool names the particle that it made.");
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
