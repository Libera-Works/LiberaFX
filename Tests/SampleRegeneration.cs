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
            Save(Path.Combine(samples, name + ".lfxproj"), ParticleSamples.Create(name));
    }

    /// <summary>
    /// Arranges the graphs of the samples or modules in a folder (#358, <see cref="SnapshotLayout.ArrangeAll"/>). Only X and Y change;
    /// ids and settings stay.
    /// </summary>
    public static void Relayout(string samples)
    {
        var options = new JsonSerializerOptions { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } };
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
        snapshot = SnapshotLayout.ArrangeAll(snapshot);
        GraphValidator.Validate(snapshot);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(snapshot);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        File.WriteAllBytes(path, stream.ToArray());
        Console.WriteLine("Saved " + path);
    }
}
