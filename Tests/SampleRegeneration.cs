using System.Text.Json;
using LiberaFx.Conversion;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// Rewrites bundled samples: with sample names, those generated samples are saved again from code; with a folder only, the samples of the Direct Draw renderers.
/// </summary>
internal static class SampleRegeneration
{
    public static void Run(string samples)
    {
        RunParticleSamples(samples, [ParticleSamples.SolarSystemName, ParticleSamples.ShockwaveName, ParticleSamples.SlashName]);
    }

    /// <summary>Saves the named generated samples again from code (a format change, no old-format readers).</summary>
    public static void RunParticleSamples(string samples, IEnumerable<string> names)
    {
        foreach (var name in names)
        {
            var path = Path.Combine(samples, name + ".lfxproj");
            Save(path, KeepIds(ParticleSamples.Create(name), path));
        }
    }

    // Made in code for tests and studies of a look; the editor does not list them.
    private static readonly string[] NotBundled =
    [
        "CpuMetaball", "DirectMetaball", "FieldSdfCrawl", "FieldTethers", "Fluid3DExplosion",
        "Fluid3DFire", "Fluid3DParticles", "Fluid3DSmoke", "Fluid3DSpray", "Fluid3DThickSmoke",
        "Fluid3DWater", "Fluid3DWorldField", "GpuMetaball"
    ];

    /// <summary>Every bundled sample is as its generator makes it today: the same cards, wires and settings. Where a card stands does not count.</summary>
    public static void Compare()
    {
        var folder = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
        static GraphSnapshot Load(byte[] file) => new ProjectFileService().LoadAsync(new MemoryStream(file)).GetAwaiter().GetResult().Graph;
        var bundled = Directory.GetFiles(folder, "*.lfxproj").Select(file => Path.GetFileNameWithoutExtension(file)!).Order(StringComparer.Ordinal).ToArray();
        var wrong = bundled.Except(ParticleSamples.Names).Select(name => name + " has no generator")
            .Concat(ParticleSamples.Names.Except(bundled).Except(NotBundled).Select(name => name + " has no file"))
            .Concat(NotBundled.Where(name => bundled.Contains(name) || !ParticleSamples.Names.Contains(name)).Select(name => name + " does not belong to the list NotBundled")).ToList();
        var different = new List<string>();
        foreach (var name in bundled.Intersect(ParticleSamples.Names))
        {
            var path = Path.Combine(folder, name + ".lfxproj");
            if (!GraphSnapshot.SameModule(Load(Bytes(KeepIds(ParticleSamples.Create(name), path))), Load(File.ReadAllBytes(path)))) different.Add(name);
        }
        if (different.Count > 0)
            wrong.Add($"not as their generators make them: {string.Join(" ", different)}. Write them again: --regenerate-samples Editor/Assets/Samples {string.Join(" ", different)}");
        if (wrong.Count > 0) throw new InvalidOperationException("Bundled samples: " + string.Join("; ", wrong));
        Console.WriteLine($"Bundled samples: {bundled.Length} are as their generators make them.");
    }

    // Random numbers and package bytes come from the ids: a node that the saved sample has too (the same name in the same graph) keeps its id.
    private static GraphSnapshot KeepIds(GraphSnapshot made, string path)
    {
        if (!File.Exists(path)) return made;
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        var ids = new List<(Guid Made, Guid Saved)>();
        var before = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Match(made, before);
        var result = WithIds(made, ids);
        // The cards of a stage are made when the sample is saved, with ids that count them: the name of an old card would stand on another one.
        var kept = Ids(result).ToHashSet();
        return result with
        {
            AssetId = before.AssetId,
            Lines = before.Lines is { } lines ? lines with { Names = lines.Names.Where(line => kept.Contains(line.Key)).ToDictionary() } : null
        };

        static IEnumerable<Guid> Ids(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Ids(child).Prepend(node.Id) : [node.Id]);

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
        foreach (var id in new[] { LiberaFx.Services.Assets.SnowCrystalGraphLibrary.CrystalId, LiberaFx.Services.Assets.SnowCrystalGraphLibrary.LookId })
        {
            var path = Path.Combine(modules, $"{id:N}.lfxgroup");
            File.WriteAllBytes(path, LiberaFx.Services.Assets.GroupAssetLibrary.SerializeAsset(LiberaFx.Services.Assets.SnowCrystalGraphLibrary.Create(id)));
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
        var standard = new LiberaFx.Services.Assets.StandardGroupAssetLibrary();
        foreach (var file in Directory.GetFiles(samples, "*.lfx*").Order())
        {
            var isModule = Path.GetExtension(file) == LiberaFx.Services.Assets.GroupAssetLibrary.FileExtension;
            if (!isModule && Path.GetExtension(file) != ProjectFileService.FileExtension) continue;
            using var stream = new MemoryStream(File.ReadAllBytes(file));
            var graphs = 0;
            if (isModule)
            {
                var asset = LiberaFx.Services.Assets.GroupAssetLibrary.ReadAsset(stream);
                var arranged = Visit(asset.Graph);
                Check(asset.Graph, arranged);
                if (graphs > 0) File.WriteAllBytes(file, LiberaFx.Services.Assets.GroupAssetLibrary.SerializeAsset(asset with { Graph = arranged }));
            }
            else
            {
                var project = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                var arranged = Visit(project.Graph);
                Check(project.Graph, arranged);
                if (project.Conversion?.Result.Changed == true) graphs++; // an old card is saved as today's one
                if (graphs > 0) File.WriteAllBytes(file, ProjectDocumentWriter.Project(arranged, project.History?.Pack(), project.Dependencies, out _));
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
                    var linked = node.GroupAsset is { } link && LiberaFx.Services.Assets.CpuParticleModuleLibrary.TryCreate(link.Id, out _);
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

    private static void Save(string path, GraphSnapshot snapshot)
    {
        File.WriteAllBytes(path, Bytes(snapshot));
        Console.WriteLine("Saved " + path);
    }

    /// <summary>The graph as opening its file would give it: code that still makes an old card gets today's one (#564).</summary>
    internal static GraphSnapshot Today(GraphSnapshot graph)
    {
        graph = ParticleEmission.Migrate(graph);
        if (EarlierForm.Steps(graph) is not { } steps) return graph;
        return steps.Result.Notes.FirstOrDefault(note => note.Kind == ConversionNoteKind.CouldNotConvert) is { } note
            ? throw new InvalidOperationException($"{note.Path}: {note.Text}") : steps.Graph;
    }

    /// <summary>The project file of a sample made in code.</summary>
    internal static byte[] Bytes(GraphSnapshot snapshot)
    {
        snapshot = SnapshotLayout.ArrangeAll(Today(snapshot));
        GraphValidator.Validate(snapshot);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(snapshot);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        return stream.ToArray();
    }
}
