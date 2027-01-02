using System.Text.Json;
using LiberaFx.Conversion;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

/// <summary>
/// Checks and arranges the files of the samples and of the standard modules.
/// </summary>
internal static class SampleFiles
{
    /// <summary>
    /// The project file is the only source of a sample, a template and a graph of a test. So each is, byte for byte, what the editor saves
    /// when it is opened and saved again: whoever changes one in the editor changes only what they meant.
    /// With a folder, the files of that folder are saved so.
    /// </summary>
    public static void Check(string? folder = null)
    {
        var assets = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
        var folders = folder is null ? [assets, Path.Combine(assets, "Unlisted"), Path.Combine(assets, "Templates"), Path.Combine(AppContext.BaseDirectory, "Fixtures", "Graphs")] : new[] { folder };
        var (count, other) = (0, new List<string>());
        foreach (var path in folders.SelectMany(from => Directory.GetFiles(from, "*" + ProjectFileService.FileExtension)).Order(StringComparer.Ordinal))
        {
            var file = File.ReadAllBytes(path);
            var project = ProjectDocumentReader.LoadAsync(new MemoryStream(file)).GetAwaiter().GetResult();
            GraphValidator.ValidateDocument(project.Graph);
            UnknownNodes.RequireNone(project.Graph); // a line that cannot be read is saved as it is, so the bytes do not show it
            var saved = ProjectDocumentWriter.Project(project.Graph, project.History?.Pack(), project.Dependencies, out _);
            count++;
            if (saved.AsSpan().SequenceEqual(file)) continue;
            other.Add(Path.GetFileNameWithoutExtension(path));
            if (folder is not null) File.WriteAllBytes(path, saved);
        }
        foreach (var from in folder is null ? [LiberaFx.Services.Assets.StandardGroupAssetLibrary.DefaultDirectory] : folders)
            foreach (var path in Directory.GetFiles(from, "*" + LiberaFx.Services.Assets.GroupAssetLibrary.FileExtension).Order(StringComparer.Ordinal))
            {
                var file = File.ReadAllBytes(path);
                var saved = LiberaFx.Services.Assets.GroupAssetLibrary.SerializeAsset(LiberaFx.Services.Assets.GroupAssetLibrary.ReadAsset(new MemoryStream(file)));
                count++;
                UnknownNodes.RequireNone(LiberaFx.Services.Assets.GroupAssetLibrary.ReadAsset(new MemoryStream(file)).Graph);
                if (saved.AsSpan().SequenceEqual(file)) continue;
                other.Add(Path.GetFileName(path));
                if (folder is not null) File.WriteAllBytes(path, saved);
            }
        if (folder is null && other.Count > 0)
            throw new InvalidOperationException($"Not as the editor saves them: {string.Join(" ", other)}. Save them so: --save-samples <their folder in the repository>");
        Console.WriteLine($"{count} files of samples, templates, tests and standard modules" + (folder is null ? " are as the editor saves them." : $", {other.Count} saved again: {string.Join(" ", other)}"));
    }

    // Also in the names of pins and in the targets of exposed values.
    private static GraphSnapshot WithIds(GraphSnapshot graph, IEnumerable<(Guid From, Guid To)> ids)
    {
        var text = new System.Text.StringBuilder(JsonSerializer.Serialize(graph, Options));
        foreach (var (from, to) in ids) text.Replace(from.ToString("D"), to.ToString("D")).Replace(from.ToString("N"), to.ToString("N"));
        return JsonSerializer.Deserialize<GraphSnapshot>(text.ToString(), Options)!;
    }

    private static readonly JsonSerializerOptions Options = new() { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } };

    // A copy of a locked module that was arranged or divided into blocks since gets the module's arrangement of today; its ids stay.
    private static GraphSnapshot? ArrangedModule(GraphNodeSnapshot node, LiberaFx.Services.Assets.StandardGroupAssetLibrary standard)
    {
        if (node is not { GroupAsset: { Locked: true } link, ChildGraph: { } copy } || standard.LoadAll(out _).FirstOrDefault(asset => asset.Id == link.Id) is not { } asset ||
            asset.Revision != link.Revision || GraphSnapshot.EquivalentIgnoringIds(asset.Graph, copy) || !GraphSnapshot.SameModule(asset.Graph, copy)) return null;
        var ids = GraphSnapshot.WithoutArrangement(asset.Graph).Nodes.Zip(GraphSnapshot.WithoutArrangement(copy).Nodes)
            .Select(pair => (pair.First.Id, pair.Second.Id)).ToList();
        ids.AddRange(asset.Graph.Nodes.Where(item => ids.All(pair => pair.Item1 != item.Id))
            .Select(item => (item.Id, new Guid(System.Security.Cryptography.SHA256.HashData([.. node.Id.ToByteArray(), .. item.Id.ToByteArray()]).AsSpan(0, 16)))).ToArray());
        return WithIds(asset.Graph, ids);
    }

    /// <summary>
    /// Arranges the graphs of the samples or modules in a folder (#358, <see cref="SnapshotLayout.ArrangeAll"/>), and gives the copies of
    /// standard modules the module's blocks and places. Ids and settings stay.
    /// </summary>
    public static void Relayout(string samples)
    {
        var standard = new LiberaFx.Services.Assets.StandardGroupAssetLibrary();
        foreach (var file in Directory.GetFiles(samples, "*.lfx*").Order())
        {
            var isModule = Path.GetExtension(file) == LiberaFx.Services.Assets.GroupAssetLibrary.FileExtension;
            if (!isModule && Path.GetExtension(file) != ProjectFileService.FileExtension) continue;
            var written = File.ReadAllBytes(file);
            using var stream = new MemoryStream(written);
            var graphs = 0;
            if (isModule)
            {
                var asset = LiberaFx.Services.Assets.GroupAssetLibrary.ReadAsset(stream);
                var arranged = Visit(asset.Graph);
                Check(asset.Graph, arranged);
                if (graphs > 0) Write(LiberaFx.Services.Assets.GroupAssetLibrary.SerializeAsset(asset with { Graph = arranged }));
            }
            else
            {
                var project = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                var arranged = Visit(project.Graph);
                Check(project.Graph, arranged);
                if (project.Conversion?.Result.Changed == true) graphs++; // an old card is saved as today's one
                if (graphs > 0) Write(ProjectDocumentWriter.Project(arranged, project.History?.Pack(), project.Dependencies, out _));
            }
            // A graph written as code has no places in its file: its cards are placed at every reading, and nothing is to be saved.
            void Write(byte[] bytes)
            {
                if (bytes.AsSpan().SequenceEqual(written)) graphs = 0;
                else File.WriteAllBytes(file, bytes);
            }
            void Check(GraphSnapshot before, GraphSnapshot after)
            {
                if (!GraphSnapshot.SameModule(before, after)) throw new InvalidOperationException($"{Path.GetFileName(file)} was not written: more than the arrangement would change.");
            }
            if (graphs > 0) Console.WriteLine($"{Path.GetFileNameWithoutExtension(file)}: {graphs} graphs");

            GraphSnapshot Visit(GraphSnapshot graph)
            {
                var nodes = graph.Nodes.Select(node =>
                {
                    if (ArrangedModule(node, standard) is { } module)
                    {
                        node = node with { ChildGraph = node.ChildGraph! with { Nodes = module.Nodes, Connections = module.Connections } };
                        graphs++;
                    }
                    // A copy of a standard module has the places that the module has.
                    var linked = node.GroupAsset is { } link && standard.Metadata(link.Id) is not null;
                    return node.ChildGraph is { } child && !linked ? node with { ChildGraph = Visit(child) } : node;
                }).ToArray();
                var wires = graph.Connections.ToArray();
                var placed = SnapshotLayout.Arrange(nodes, wires, Frames(nodes, wires));
                // A frame fits its cards.
                if (placed.Zip(nodes).Any(pair => pair.First.X != pair.Second.X || pair.First.Y != pair.Second.Y || !Sizes(pair.First).SequenceEqual(Sizes(pair.Second)))) graphs++;
                return graph with { Nodes = placed };
            }
            static IEnumerable<string> Sizes(GraphNodeSnapshot node) => node.Kind != GraphNodeKind.Comment ? []
                : (node.Parameters ?? []).Where(item => item.Id is "width" or "height").Select(item => item.Id + item.Value.GetRawText());
        }
    }

    /// <summary>The frames, also of cards that have grown out of their frame since the file was written: their corner is still in it.</summary>
    private static Dictionary<Guid, Guid> Frames(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] wires)
    {
        var frames = SnapshotLayout.Frames(nodes, wires).ToDictionary(pair => pair.Key, pair => pair.Value);
        double Size(GraphNodeSnapshot frame, string id) => frame.Parameters!.Single(value => value.Id == id).Value.GetDouble();
        foreach (var frame in nodes.Where(node => frames.ContainsValue(node.Id)).ToArray())
            foreach (var card in nodes.Where(node => node.Kind != GraphNodeKind.Comment && !frames.ContainsKey(node.Id)))
                if (card.X >= frame.X && card.Y >= frame.Y && card.X < frame.X + Size(frame, "width") && card.Y < frame.Y + Size(frame, "height"))
                    frames[card.Id] = frame.Id;
        return frames;
    }
}
