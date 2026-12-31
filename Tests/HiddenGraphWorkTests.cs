using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

/// <summary>#604: what the check of the hidden graphs reads for one edit of a large effect. Counts, not times: they are the same on every computer.</summary>
internal static class HiddenGraphWorkTests
{
    private static readonly string[] Layers = ["Field", "Topology", "Attribute"];

    public static void Run()
    {
        var folder = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
        var largest = Directory.GetFiles(folder, "*.lfxproj").Select(path =>
        {
            using var stream = File.OpenRead(path);
            return (Name: Path.GetFileNameWithoutExtension(path), Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph);
        }).MaxBy(item => Nodes(item.Graph));
        Count("sample " + largest.Name, largest.Graph, copies: 0);
        Count("built, 128 particles with a Connect", null, copies: 128);
    }

    private static int Nodes(GraphSnapshot graph) => graph.Nodes.Sum(node => 1 + (node.ChildGraph is { } child ? Nodes(child) : 0));
    private static int Hidden(GraphSnapshot graph) => graph.Nodes.Sum(node => (GraphLayers.IsHidden(node.Kind) ? 1 : 0) + (node.ChildGraph is { } child ? Hidden(child) : 0));

    private static void Count(string name, GraphSnapshot? document, int copies)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        if (document is not null) graph.RestoreSnapshotForCommand(document);
        foreach (var layer in Layers) Require(graph.EnterLayer(Enum.Parse<GraphLayer>(layer)), layer + " opens.");
        graph.EnterLayer(GraphLayer.Effect);
        var particle = graph.CreateNode(new GraphNodeKind("CpuParticle")).Id;
        graph.AddConnectCard([], particle, GraphLayers.ParticleTopologyKind);
        var card = graph.AddConnectCard([], particle, GraphLayers.ParticleTopologyKind);
        for (var made = 1; made < copies; made *= 2) // every paste doubles them
        {
            var all = graph.CreateSnapshot();
            graph.PasteSnapshot(all with { Nodes = [.. all.Nodes.Where(node => node.Kind.Value == "CpuParticle")], Connections = [] }, made * 300, 0);
        }
        var start = graph.CreateSnapshot();
        var (nodes, hidden) = (Nodes(start), Hidden(start));
        Console.WriteLine($"{name}: {nodes} nodes, {hidden} hidden graphs");

        void Edit(string label, int checks, Action edit)
        {
            var before = Nodes(graph.CreateSnapshot());
            var work = HiddenGraphCheck.Counted = new();
            try { edit(); }
            finally { HiddenGraphCheck.Counted = null; }
            Console.WriteLine($"  {label}: {work.Checks} checks, {work.Read} nodes read, {work.Graphs} graphs with {work.Compared} nodes compared, {work.Bytes:N0} bytes");
            Require(work.Checks == checks, $"{label}: {work.Checks} checks.");
Require(label.Contains("with a Connect") || work.Read <= checks * (start.Nodes.Count + 60), $"{label}: only the levels that the edit changed are read, not all {before} nodes.");
            Require(work.Graphs == 0, $"{label}: what the edit leaves alone is the same object, so nothing is compared.");
        }

        var number = Guid.Empty;
        Edit("Add a node", 1, () => number = graph.CreateNode(GraphNodeKind.Float).Id);
        Edit("A number", 1, () => graph.SetParameter(graph.GetNode(number), "value", JsonSerializer.SerializeToElement(2)));
        Edit("Sort group", 1, () => graph.AddSortGroup(null));
        Edit("Target engine", 1, () => Require(graph.SetTargetEngine("Unreal", false), "The engine changes."));
        Edit("Rename a node", 1, () => graph.RenameNode(graph.GetNode(number), "Two"));
        Edit("Delete a node", 1, () => graph.DeleteNode(graph.GetNode(number)));
        Edit("Attributes of a particle", 1, () => graph.EditParticleAttributes(graph.GetNode(particle), [new("Heat", "Float")]));
        Edit("Move a card in Connect", 1, () => graph.MoveConnectCard([], particle, card, 0));
        Edit("Delete a particle with a Connect", 1, () => graph.DeleteNode(graph.GetNode(particle)));
        Edit("A plan with values (made on a copy first)", 4, () => graph.ApplyPlan(new([new("node", GraphNodeKind.Float, "Planned", 0, 0)
            { Values = new Dictionary<string, JsonElement> { ["value"] = JsonSerializer.SerializeToElement(3) } }], [], GraphLayoutMode.Flow)));
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
