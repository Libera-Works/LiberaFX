using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// Rewrites bundled samples: with sample names, those generated samples are saved again from code; with a folder only, the samples for the Direct Draw renderers: the generated ones are saved again from code;
/// AfterimageGate (hand authored) has each old Model Draw turned into an Engine Model drawn by a Direct Draw
/// placed by a Transform (the old position / rotation / scale).
/// </summary>
internal static class SampleRegeneration
{
    public static void Run(string samples)
    {
        Save(Path.Combine(samples, "SolarSystem.lfxproj"), SolarSystemSample.Create());
        foreach (var name in new[] { "Beam", "Shockwave", "Slash" })
            Save(Path.Combine(samples, $"Procedural{name}.lfxproj"), ProceduralSamples.Create(name));
        var gate = Path.Combine(samples, "AfterimageGate.lfxproj");
        var document = JsonNode.Parse(File.ReadAllText(gate))!;
        var state = document["History"]!["Entries"]!.AsArray()
            .Single(entry => (string)entry!["Id"]! == (string)document["History"]!["CurrentNodeId"]!)!["State"]!;
        var oldIds = new HashSet<Guid>();
        void Rename(JsonNode graph)
        {
            foreach (var node in graph["Nodes"]!.AsArray())
            {
                if ((string)node!["Kind"]! == "ModelDraw")
                {
                    node["Kind"] = GraphNodeDefinition.All.Single(item => item.TypeName == "EngineModel").Kind.Value;
                    node["PortType"] = "Model";
                    oldIds.Add(Guid.Parse((string)node["Id"]!));
                }
                if (node["ChildGraph"] is JsonObject child) Rename(child);
            }
        }
        Rename(state);
        var snapshot = state.Deserialize<GraphSnapshot>(new JsonSerializerOptions { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } })!;
        Save(gate, Migrate(snapshot, oldIds) with { AutoDestroyWhenIdle = snapshot.AutoDestroyWhenIdle });
    }

    /// <summary>Saves the named generated samples again from code (a format change, no old-format readers).</summary>
    public static void RunParticleSamples(string samples, IEnumerable<string> names)
    {
        foreach (var name in names)
        {
            var path = Path.Combine(samples, name + ".lfxproj");
            Save(path, KeepIds(name == "SolarSystem" ? SolarSystemSample.Create() : ParticleSamples.Create(name), path));
        }
    }

    // Random numbers and package bytes come from the ids: a node that the saved sample has too (the same name in the same graph) keeps its id.
    private static GraphSnapshot KeepIds(GraphSnapshot made, string path)
    {
        if (!File.Exists(path)) return made;
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        var ids = new List<(Guid Made, Guid Saved)>();
        var before = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Match(made, before);
        return WithIds(made, ids) with { AssetId = before.AssetId };

        void Match(GraphSnapshot graph, GraphSnapshot saved)
        {
            var left = saved.Nodes.ToList();
            foreach (var node in graph.Nodes)
            {
                if (left.FirstOrDefault(item => item.Name == node.Name) is not { } same) continue;
                left.Remove(same);
                ids.Add((node.Id, same.Id));
                if (node.ChildGraph is { } child && same.ChildGraph is { } old) Match(child, old);
            }
        }
    }

    // Also in the names of pins and in the targets of exposed values.
    private static GraphSnapshot WithIds(GraphSnapshot graph, IEnumerable<(Guid From, Guid To)> ids)
    {
        var text = new System.Text.StringBuilder(JsonSerializer.Serialize(graph, Options));
        foreach (var (from, to) in ids) text.Replace(from.ToString("D"), to.ToString("D")).Replace(from.ToString("N"), to.ToString("N"));
        return JsonSerializer.Deserialize<GraphSnapshot>(text.ToString(), Options)!;
    }

    private static readonly JsonSerializerOptions Options = new() { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } };

    /// <summary>Writes the module files that are made in code (<see cref="LiberaFx.Services.Assets.BillboardGraphLibrary"/>) again.</summary>
    public static void RunModules(string modules)
    {
        foreach (var (number, kind) in new[] { (1, "WorldLookAt"), (2, "SphericalBillboard"), (3, "TreeBillboard") })
        {
            var id = Guid.Parse($"b17b0000-0000-4000-8000-{number:D12}");
            var path = Path.Combine(modules, $"{id:N}.lfxgroup");
            var saved = new LiberaFx.Services.Assets.StandardGroupAssetLibrary().Load(id);
            File.WriteAllBytes(path, LiberaFx.Services.Assets.GroupAssetLibrary.SerializeAsset(saved with { Graph = LiberaFx.Services.Assets.BillboardGraphLibrary.Create(kind) }));
            Console.WriteLine("Saved " + path);
        }
    }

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
        var (options, standard) = (Options, new LiberaFx.Services.Assets.StandardGroupAssetLibrary());
        foreach (var file in Directory.GetFiles(samples, "*.lfx*").Order())
        {
            var document = JsonNode.Parse(File.ReadAllText(file))!;
            var graphs = 0;
            Visit(document);
            if (graphs == 0) continue;
            File.WriteAllText(file, document.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
            Console.WriteLine($"{Path.GetFileNameWithoutExtension(file)}: {graphs} graphs");

            void Visit(JsonNode? json)
            {
                if (json is JsonArray array) { foreach (var item in array) Visit(item); return; }
                if (json is not JsonObject value) return;
                if (value["GroupAsset"] is JsonObject && value["ChildGraph"] is JsonObject copy &&
                    ArrangedModule(value.Deserialize<GraphNodeSnapshot>(options)!, standard) is { } module)
                {
                    var arranged = JsonSerializer.SerializeToNode(module, options)!;
                    foreach (var part in new[] { "Nodes", "Connections" }) copy[part] = arranged[part]!.DeepClone();
                    graphs++;
                }
                foreach (var item in value.ToArray()) Visit(item.Value);
                if (value["Nodes"] is not JsonArray nodes || value["Connections"] is not JsonArray edges) return;
                var (before, wires) = (nodes.Deserialize<GraphNodeSnapshot[]>(options)!, edges.Deserialize<GraphConnectionSnapshot[]>(options)!);
                var placed = SnapshotLayout.Arrange(before, wires, SnapshotLayout.Frames(before, wires));
                if (placed.Zip(before).All(pair => pair.First.X == pair.Second.X && pair.First.Y == pair.Second.Y)) return;
                for (var i = 0; i < placed.Length; i++) { nodes[i]!["X"] = (long)placed[i].X; nodes[i]!["Y"] = (long)placed[i].Y; }
                graphs++;
            }
        }
    }

    private static GraphSnapshot Migrate(GraphSnapshot graph, HashSet<Guid> oldIds)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var original in graph.Nodes)
        {
            var node = original.ChildGraph is { } child ? original with { ChildGraph = Migrate(child, oldIds) } : original;
            if (!oldIds.Contains(node.Id)) { nodes.Add(node); continue; }
            string[] placement = ["position", "rotation", "scale"];
            var transform = DirectDrawAuthoring.Node("Transform", node.Name + " placement", node.X, node.Y + 160,
                (node.Parameters ?? []).Where(p => placement.Contains(p.Id)).ToArray());
            var direct = DirectDrawAuthoring.Node(DirectDrawSchema.KindName, node.Name, node.X + 320, node.Y,
                child: DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
            nodes.Add(node with { Parameters = (node.Parameters ?? []).Where(p => !placement.Contains(p.Id) && p.Id != "tint").ToArray() });
            nodes.Add(transform);
            nodes.Add(direct);
            edges = edges.Where(edge => !(edge.TargetNodeId == node.Id && edge.TargetPortId == "tint"))
                .Select(edge => edge.TargetNodeId == node.Id && placement.Contains(edge.TargetPortId)
                    ? edge with { TargetNodeId = transform.Id }
                    : edge.TargetNodeId == node.Id && edge.TargetPortId == "proceduralMaterial"
                        ? edge with { TargetNodeId = direct.Id, TargetPortId = materialPin }
                        : edge).ToList();
            edges.Add(new(node.Id, direct.Id, modelPin, "value"));
            edges.Add(new(transform.Id, direct.Id, "drawMatrix", "value"));
        }
        return graph with { Nodes = nodes, Connections = edges };
    }

    private static void Save(string path, GraphSnapshot snapshot)
    {
        File.WriteAllBytes(path, Bytes(snapshot));
        Console.WriteLine("Saved " + path);
    }

    /// <summary>The project file of a sample made in code.</summary>
    internal static byte[] Bytes(GraphSnapshot snapshot)
    {
        snapshot = SnapshotLayout.ArrangeAll(snapshot);
        GraphValidator.Validate(snapshot);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(snapshot);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        return stream.ToArray();
    }
}
