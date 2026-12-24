using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// Freezes past assets (#117 stage 4, docs/design/past-assets.md): copies every bundled sample project and saves the
/// hand-built feature documents (render targets, draw order with a Spawnable scope, bounds, groups and Effect nodes) into Tests/PastAssets,
/// one folder each with asset.json (source, date, commit). An existing folder is never overwritten: a frozen asset
/// stays as it was saved. With a name only that one is frozen (#471). Run --past-assets-update afterwards to record expected.json for the new folders.
/// </summary>
internal static class PastAssetFreeze
{
    private static readonly string[] HandBuilt = ["FeatureRenderTargets", "FeatureDrawOrder", "FeatureBounds", "FeatureScopeDraws", "FeatureScopeLife", "FeatureEffectNodes"];

    public static void Run(string pastAssets, string samples, string commit, string? only = null)
    {
        Directory.CreateDirectory(pastAssets);
        var found = only is null;
        bool Wanted(string name)
        {
            if (only is not null && !string.Equals(only, name, StringComparison.Ordinal)) return false;
            return found = true;
        }
        var today = DateTime.Now.ToString("yyyy-MM-dd");
        foreach (var sample in Directory.GetFiles(samples, "*" + ProjectFileService.FileExtension).Order(StringComparer.Ordinal))
        {
            var name = Path.GetFileNameWithoutExtension(sample);
            if (!Wanted(name) || Folder(pastAssets, name) is not { } folder) continue;
            File.Copy(sample, Path.Combine(folder, name + ProjectFileService.FileExtension));
            Describe(folder, $"Editor/Assets/Samples/{name}{ProjectFileService.FileExtension}", today, commit, "bundled sample",
                SharedNamesOf(File.ReadAllText(sample)));
        }
        if (Wanted("FeatureRenderTargets")) Save(pastAssets, "FeatureRenderTargets", RenderTargetDocument, today, commit,
            "CPU sprite, GPU sprite and Direct Draw renderers drawing into the Distortion render target slot with the distortion-ring material");
        if (Wanted("FeatureDrawOrder")) Save(pastAssets, "FeatureDrawOrder", DrawOrderDocument, today, commit,
            "root Sort Groups and renderer order / group, plus a Spawnable (started by On Start) with its own Sort Groups");
        if (Wanted("FeatureBounds")) Save(pastAssets, "FeatureBounds", BoundsDocument, today, commit,
            "renderer bounds: CPU Fixed box, CPU Auto with padding, GPU Fixed box");
        if (Wanted("FeatureScopeDraws")) Save(pastAssets, "FeatureScopeDraws", ScopeDrawsDocument, today, commit,
            "everything a Spawnable Group can draw, CPU and GPU, in one instance: sprite, model, ribbon, decal, metaball and an Effect node");
        if (Wanted("FeatureScopeLife")) Save(pastAssets, "FeatureScopeLife", asset => ScopeLifeFixture.Graph(asset), today, commit,
            "how groups in groups begin and end: Life Time, On Destroy, Owner Destroy, Destroy routes, Game I/O through groups, an Effect node");
        if (Wanted("FeatureEffectNodes")) Save(pastAssets, "FeatureEffectNodes", asset => EffectNodePlayTests.Parent(asset("CpuPointSetFieldTopology.lfxproj",
                RouteFixtures.PointSetFieldTopology()), EffectNodePlayTests.Places), today, commit,
            "an effect with Attribute, Topology and Field graphs of its own, placed twice by Effect nodes");
        if (!found) throw new ArgumentException($"'{only}' is no bundled sample and no hand-built document.");
    }

    // The registry of shared names belongs to the team's project and not to the effect's file (#471): the names that the effect
    // reads are frozen with it, and the members of a group too.
    private static IReadOnlyList<SharedPointName> SharedNamesOf(string project)
    {
        var read = SharedPointNames.Current.Where(name => project.Contains(name.Id.ToString("D"), StringComparison.OrdinalIgnoreCase) ||
            project.Contains(JsonSerializer.Serialize(name.Name), StringComparison.Ordinal)).ToArray();
        var members = read.SelectMany(name => name.Members ?? []).ToHashSet();
        return [.. SharedPointNames.Current.Where(name => read.Contains(name) || members.Contains(name.Id))];
    }

    /// <summary>#471: one name freezes one asset, and a sample that reads shared names can be played from its folder alone. #497: every hand-built document can be frozen.</summary>
    public static void Verify(string samples, Func<string, IReadOnlyList<string>> problems)
    {
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "past-assets-freeze");
        if (Directory.Exists(folder)) Directory.Delete(folder, recursive: true);
        const string Name = ParticleSamples.SharedChainsName;
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = ParticleSamples.AllSharedNames;
        try { Run(folder, samples, "test", Name); }
        finally { SharedPointNames.Current = saved; }
        var made = Directory.GetDirectories(folder).Select(Path.GetFileName).ToArray();
        if (made is not [Name]) throw new InvalidOperationException("One name freezes one asset, not: " + string.Join(", ", made));
        if (problems(Path.Combine(folder, Name)) is { Count: > 0 } wrong) throw new InvalidOperationException($"{Name}, frozen just now: " + string.Join("; ", wrong));
        foreach (var document in HandBuilt)
        {
            Run(folder, samples, "test", document);
            if (problems(Path.Combine(folder, document)) is { Count: > 0 } faults) throw new InvalidOperationException($"{document}, frozen just now: " + string.Join("; ", faults));
        }
        try { Run(folder, samples, "test", "NoSuchSample"); }
        catch (ArgumentException) { return; }
        throw new InvalidOperationException("A name that is no sample is refused.");
    }

    // The scope-draws fixture without its Signal, which a past asset does not get: On Start spawns the instance.
    private static GraphSnapshot ScopeDrawsDocument(Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect> asset)
    {
        var graph = ScopeDrawsFixture.Graph(asset);
        var signal = graph.Nodes.Single(node => node.Kind.Value == "InputSignal");
        var start = Node(GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "OnStart"), 0, 0);
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == signal.Id ? start : node)],
            Connections = [.. graph.Connections.Where(edge => edge.SourceNodeId != signal.Id || edge.SourcePortId == "then")
                .Select(edge => edge.SourceNodeId == signal.Id ? edge with { SourceNodeId = start.Id } : edge)]
        };
    }

    private static string? Folder(string root, string name)
    {
        var folder = Path.Combine(root, name);
        if (Directory.Exists(folder))
        {
            Console.WriteLine($"{name}: already frozen, left as it is.");
            return null;
        }
        Directory.CreateDirectory(folder);
        return folder;
    }

    private static void Describe(string folder, string source, string date, string commit, string covers,
        IReadOnlyList<SharedPointName>? sharedNames = null)
    {
        var asset = new JsonObject
        {
            ["source"] = source,
            ["frozen"] = date,
            ["commit"] = commit,
            ["covers"] = covers
        };
        if (sharedNames is { Count: > 0 }) asset[PastAssetTests.SharedNames] = JsonNode.Parse(SharedPointNames.Serialize(sharedNames));
        File.WriteAllText(Path.Combine(folder, "asset.json"), asset.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n");
    }

    // An Effect node saves only the link to its effect's file: the files go into the folder "Effects" beside the project.
    private static void Save(string root, string name, Func<Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect>, GraphSnapshot> build,
        string date, string commit, string covers)
    {
        if (Folder(root, name) is not { } folder) return;
        var project = Path.Combine(folder, name + ProjectFileService.FileExtension);
        Write(project, build((file, effect) =>
        {
            var path = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "Effects")).FullName, file);
            Write(path, effect);
            return EffectNodeAssets.Load(path);
        }));
        Describe(folder, "hand-built (Tests/PastAssetFreeze.cs)", date, commit, covers);
    }

    private static void Write(string path, GraphSnapshot graph)
    {
        GraphValidator.Validate(EffectNodeAssets.StripCopies(graph));
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace, path).GetAwaiter().GetResult();
        File.WriteAllBytes(path, stream.ToArray());
    }

    private static void Save(string root, string name, Func<GraphSnapshot> build, string date, string commit, string covers)
    {
        if (Folder(root, name) is not { } folder) return;
        var graph = build();
        GraphValidator.Validate(graph);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        File.WriteAllBytes(Path.Combine(folder, name + ProjectFileService.FileExtension), stream.ToArray());
        Describe(folder, "hand-built (Tests/PastAssetFreeze.cs)", date, commit, covers);
    }

    private static GraphSnapshot Merge(params GraphSnapshot[] graphs)
    {
        var nodes = new List<GraphNodeSnapshot>();
        for (var index = 0; index < graphs.Length; index++)
            nodes.AddRange(graphs[index].Nodes.Select(node => node with { Y = node.Y + index * 600 }));
        return new GraphSnapshot(nodes, graphs.SelectMany(graph => graph.Connections).ToArray()) { AutoDestroyWhenIdle = false };
    }

    private static GraphSnapshot Rename(GraphSnapshot graph, Guid id, string name) =>
        graph with { Nodes = graph.Nodes.Select(node => node.Id == id ? node with { Name = name } : node).ToArray() };

    private static GraphSnapshot RenderTargetDocument()
    {
        RenderTargets.ResetCurrent();
        var cpu = RenderTargetTests.CpuSample(out var system);
        var gpu = RenderTargetTests.GpuSample(out _);
        var direct = RenderTargetTests.DirectSample(out _);
        return Merge(Rename(cpu, system.Id, "Distortion sprites"), gpu, direct);
    }

    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));

    // A CPU particle (default sprite renderer) whose renderers carry the given parameters.
    private static GraphNodeSnapshot Particle(string name, params NodeParameterSnapshot[] parameters)
    {
        RenderTargetTests.CpuSample(out var system, null, material: false);
        GraphSnapshot Visit(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 }
                ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => parameters.All(q => q.Id != p.Id)), .. parameters] }
                : node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup ? node with { ChildGraph = Visit(child) } : node).ToArray()
        };
        return system with { Name = name, ChildGraph = Visit(system.ChildGraph!) };
    }

    private static GraphNodeSnapshot Node(GraphNodeDefinition definition, double x, double y, GraphSnapshot? child = null,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null) =>
        new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child, Parameters: parameters ?? []);

    private static GraphSnapshot DrawOrderDocument()
    {
        RenderTargets.ResetCurrent();
        var chunks = Particle("Chunks", Parameter(DrawOrder.OrderParameterId, "int", 0), Parameter(DrawOrder.GroupParameterId, "string", "Heavy"));
        var debris = Node(GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!, 800, 400, new GraphSnapshot([chunks], []),
            [Parameter(DrawOrder.ScopeGroupsParameterId, "string", DrawOrder.Serialize([new("Heavy", 5), new("Light", 0)]))]) with { Name = "Debris" };
        var start = Node(GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "OnStart"), 400, 400);
        var smoke = Particle("Smoke", Parameter(DrawOrder.OrderParameterId, "int", 0), Parameter(DrawOrder.GroupParameterId, "string", "Water")) with { Y = 0 };
        var sparks = Particle("Sparks", Parameter(DrawOrder.OrderParameterId, "int", 1), Parameter(DrawOrder.GroupParameterId, "string", "Front")) with { Y = 200 };
        return new GraphSnapshot([smoke, sparks, start, debris], [new(start.Id, debris.Id, "spawn", "then")])
        {
            AutoDestroyWhenIdle = false,
            SortGroups = [new("Front", 0), new("Water", 10)]
        };
    }

    private static GraphSnapshot BoundsDocument()
    {
        RenderTargets.ResetCurrent();
        NodeParameterSnapshot[] box =
        [
            Parameter(RendererBounds.ModeParameterId, "string", RendererBounds.Fixed),
            Parameter(RendererBounds.CenterParameterId, "vector3", new double[] { 1, 2, 3 }),
            Parameter(RendererBounds.ExtentParameterId, "vector3", new double[] { 2, 2, 4 }),
            Parameter(RendererBounds.PaddingParameterId, "float", 0.25)
        ];
        var fixedCpu = Particle("Fixed box", box) with { Y = 0 };
        var autoCpu = Particle("Auto padded", Parameter(RendererBounds.PaddingParameterId, "float", 2.0)) with { Y = 300 };
        RenderTargetTests.GpuSample(out var gpuNode, null);
        GraphSnapshot Visit(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 }
                ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => box.All(q => q.Id != p.Id)), .. box] }
                : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray()
        };
        // The GPU particle without its ring material (default sprite), Fixed box on its renderers.
        var bareGpu = gpuNode with { ChildGraph = Visit(gpuNode.ChildGraph!), Y = 600 };
        return new GraphSnapshot([fixedCpu, autoCpu, bareGpu], []) { AutoDestroyWhenIdle = false };
    }
}
