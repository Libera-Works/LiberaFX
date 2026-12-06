using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #82 W3-1: Ribbon Draw draws a ◆ topology by name; the Topology graph picks
// Effect producers by Source name. Engines see the same package as before.
public static class TopologyLayerTests
{
    public static void Run()
    {
        VerifyLowering();
        VerifyMigration();
        VerifyWorkspace();
        Console.WriteLine("Topology: ◆ names, lowering, errors, migration of wired files, save/load and Add Node passed.");
    }

    private static (GraphSnapshot Graph, GraphNodeSnapshot Draw, GraphNodeSnapshot List) Legacy()
    {
        var draw = Node(RibbonDrawSchema.DrawId, Text("assetPath", "/Game/T_Ribbon"));
        var list = Node(RibbonDrawSchema.ListId) with { Name = "Sword" };
        var position = Node(GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.FloatX3).TypeId.ToString());
        return (new GraphSnapshot([draw, list, position],
            [new(list.Id, draw.Id, TopologyLayer.DrawPort), new(position.Id, list.Id, "position0")]), draw, list);
    }

    private static GraphSnapshot Named(string drawName = "Trail", string sourceName = "Sword", string producerName = "Sword",
        (GraphSnapshot Graph, GraphNodeSnapshot Draw, GraphNodeSnapshot List)? from = null)
    {
        var (legacy, draw, list) = from ?? Legacy();
        var nodes = legacy.Nodes.Select(node =>
            node.Id == draw.Id ? node with { Parameters = [.. node.Parameters!, Text(TopologyLayer.DrawParameter, drawName)] } :
            node.Id == list.Id ? node with { Parameters = [Text(TopologyLayer.ProducerParameter, producerName)] } : node).ToArray();
        var source = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, sourceName));
        var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Trail"));
        var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
        var container = new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
            ChildGraph: new GraphSnapshot([source, output], [new(source.Id, output.Id, TopologyLayer.DrawPort)]));
        return new GraphSnapshot([.. nodes, container], legacy.Connections.Where(edge => edge.TargetPortId != TopologyLayer.DrawPort).ToArray());
    }

    private static void VerifyLowering()
    {
        var original = Legacy();
        var expected = EffectBinary.Compile(original.Graph);
        var named = Named(from: original);
        Require(TopologyLayer.Names(named).SequenceEqual(["Trail"]) && TopologyLayer.Contains(named), "The document lists its ◆ topologies.");
        Require(EffectBinary.Compile(named).AsSpan().SequenceEqual(expected), "A named topology compiles to the same package as the wired draw.");
        var lowered = TopologyLayer.Lower(named);
        Require(ReferenceEquals(TopologyLayer.Lower(GraphLayers.StripLayers(lowered)), GraphLayers.StripLayers(lowered)) ||
                GraphSnapshot.ContentEquals(TopologyLayer.Lower(GraphLayers.StripLayers(lowered)), GraphLayers.StripLayers(lowered)),
            "Lowering twice (a nested compile) changes nothing.");
        Reject(() => EffectBinary.Compile(Named(drawName: "Missing")), "not in this effect's Topology graph");
        Reject(() => EffectBinary.Compile(Named(sourceName: "Shield")), "has that Source name");
        Reject(() => EffectBinary.Compile(Named(sourceName: "")), "needs a Source name");
        var doubled = Named();
        var container = GraphLayers.Find(doubled, GraphLayer.Topology)!;
        var extra = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, "Trail"));
        doubled = doubled with { Nodes = doubled.Nodes.Select(node => node.Id == container.Id
            ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, extra] } } : node).ToArray() };
        Reject(() => EffectBinary.Compile(doubled), "Two Topology Outputs");
        var both = Named();
        var drawId = both.Nodes.Single(node => node.Kind == TopologyLayer.DrawKind).Id;
        var listId = both.Nodes.Single(node => TopologyLayer.IsProducer(node.Kind)).Id;
        Reject(() => EffectBinary.Compile(both with { Connections = [.. both.Connections, new(listId, drawId, TopologyLayer.DrawPort)] }),
            "both names topology");
    }

    private static void VerifyMigration()
    {
        var (legacy, draw, list) = Legacy();
        var migrated = TopologyLayer.Migrate(legacy);
        Require(migrated.Connections.All(edge => edge.TargetPortId != TopologyLayer.DrawPort), "Migration removes the producer → draw wire.");
        Require(TopologyLayer.Text(migrated.Nodes.Single(node => node.Id == draw.Id), TopologyLayer.DrawParameter) == "Sword" &&
                TopologyLayer.Text(migrated.Nodes.Single(node => node.Id == list.Id), TopologyLayer.ProducerParameter) == "Sword",
            "The draw names the topology and the producer gets a Source name from its node name.");
        Require(TopologyLayer.Resolve(migrated).Single() is { Key: "Sword", Value: "Sword" }, "The Topology graph gets Source → Topology Output.");
        Require(GraphSnapshot.ContentEquals(TopologyLayer.Migrate(legacy), migrated), "Migration is deterministic (history states agree).");
        Require(ReferenceEquals(TopologyLayer.Migrate(migrated), migrated), "Migrated documents are left alone.");
        Require(EffectBinary.Compile(migrated).AsSpan().SequenceEqual(EffectBinary.Compile(legacy)), "Migrated files compile to the same package.");

        // A wired file saved by the previous editor (format < 31) opens migrated.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(legacy);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        Require(Format(stream) < TopologyLayer.ProjectFormatVersion, "A wired document without names keeps its older format.");
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(TopologyLayer.Names(loaded.Graph).SequenceEqual(["Sword"]) &&
                loaded.Graph.Connections.All(edge => edge.TargetPortId != TopologyLayer.DrawPort), "Opening an older file migrates it.");
    }

    private static void VerifyWorkspace()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(Named());
        Require(workspace.TopologyNames().SequenceEqual(["Trail"]), "The workspace lists the Topology graph's names.");
        var entry = NodeCatalogViewModel.BuildEntries(workspace, null, null).Single(item => item.Preset?.Kind == NamedNodePreset.Topology);
        Require(entry.Name == "◆ Trail" && entry.KindName == TopologyLayer.DrawKind.Value && entry.CanCreate, "Add Node shows ◆ Trail as a Ribbon Draw.");
        Require(NamedNodePreset.Parse(entry.DragIdentifier[NodeCatalogEntryViewModel.PresetPrefix.Length..]) == entry.Preset, "Drag identifiers round-trip.");
        var created = workspace.CreatePresetNode(entry.Preset!);
        Require(TopologyLayer.Text(workspace.CreateSnapshot().Nodes.Single(node => node.Id == created.Id), TopologyLayer.DrawParameter) == "Trail",
            "◆ Trail places a Ribbon Draw of that topology.");
        Require(!created.VisibleInputPorts.Any(port => port.Id == TopologyLayer.DrawPort), "The internal points port is hidden.");
        try { workspace.CreateTopologyDrawNode("Missing"); throw new InvalidOperationException("An unknown topology was placed."); }
        catch (InvalidOperationException error) when (error.Message.Contains("not in this effect's Topology graph", StringComparison.Ordinal)) { }

        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        Require(Format(stream) == TopologyLayer.ProjectFormatVersion, "Named topologies save as format 31.");
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(GraphSnapshot.ContentEquals(loaded.Graph, workspace.CreateSnapshot()), "Save and load keep the topology names.");
    }

    private static int Format(MemoryStream stream)
    {
        using var document = JsonDocument.Parse(stream.ToArray());
        return document.RootElement.EnumerateObject().First(property => property.Name.Equals("formatVersion", StringComparison.OrdinalIgnoreCase)).Value.GetInt32();
    }

    private static GraphNodeSnapshot Node(string typeId, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeId == Guid.Parse(typeId));
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    private static GraphNodeSnapshot Node(GraphNodeKind kind, params NodeParameterSnapshot[] parameters) =>
        Node(GraphNodeDefinition.Find(kind)!.TypeId.ToString(), parameters);

    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));

    private static void Reject(Action action, string expected)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected a rejection containing '{expected}'.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
