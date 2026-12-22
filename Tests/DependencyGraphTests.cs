using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Main;

// #203 (docs/design/dependency-graph.md): the project dependency graph. Each effect's own edges (Effect nodes, group
// copies, resources, reads and publishes with their tags), the checks (a read nothing publishes, the wrong category, a
// near-miss name, read loops as information), delete impact, the scan of unopened files with open documents taking
// their place, the package's dependency table (written, read back, absent when empty), the Problems window and MCP.
internal static class DependencyGraphTests
{
    private static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() } };

    public static void Run()
    {
        Collect();
        Checks();
        Pump(Scan());
        Package();
        Editor();
        Console.WriteLine("Dependency graph: edges, checks, impact, scan, package table, Problems and MCP passed.");
    }

    // Wind publishes fields:Weather and fields:Wind (effect tag Weather, node tag Wind) and particles:Embers; Leaves reads fields
    // Weather (hierarchical match) and particles:Ember (a near miss); Smoke reads fluids:Wind (published only
    // as a field) and particles:Leaf, which Leaves publishes; Leaves reads Smoke's particles back (a loop).
    private static GraphSnapshot Wind(Guid id) => Effect(id, ["Weather"],
        [Attractor("Wind")], [Writer("CpuParticle", "Embers")]);

    private static GraphSnapshot Leaves(Guid id, Guid? effectNodeTarget = null, string? effectNodePath = null)
    {
        var nodes = new List<GraphNodeSnapshot>
        {
            Reader("WorldFieldCollectFields", "Weather"), Reader("WorldFieldCollectParticles", "Ember"),
            Reader("WorldFieldCollectParticles", "Smoke"), Writer("CpuParticle", "Leaf")
        };
        if (effectNodeTarget is { } target)
            nodes.Add(EffectNodeSchema.WithLink(Node("SpawnableGroup", "Spark"), new EffectNodeSchema.Link(effectNodePath!, target)));
        return Effect(id, [], [], nodes);
    }

    private static GraphSnapshot Smoke(Guid id) => Effect(id, [],
        [], [Reader("WorldFieldCollectFluids", "Wind"), Reader("WorldFieldCollectParticles", "Leaf"), Writer("CpuParticle", "Smoke")]);

    private static void Collect()
    {
        var wind = EffectDependencies.Collect(Wind(Id(1)), null, "Wind");
        Require(wind.Effect.Key == DependencyKeys.Effect(Id(1)), "An effect is keyed by its asset identity.");
        Require(Has(wind.Edges, DependencyEdgeKind.Publish, "channel:fields:Weather") &&
                Has(wind.Edges, DependencyEdgeKind.Publish, "channel:fields:Wind") &&
                Has(wind.Edges, DependencyEdgeKind.Publish, "channel:particles:Embers") &&
                Has(wind.Edges, DependencyEdgeKind.Publish, "channel:particles:Weather"),
            "A publication carries the effect's tags and the node's.");
        var unsaved = EffectDependencies.Collect(Wind(Guid.Empty) with { AssetId = null }, null, "Draft");
        Require(unsaved.Effect.Key == "effect-unsaved:Draft", "An effect without identity or file is keyed by name.");
        var path = Path.Combine(Path.GetTempPath(), "x", "Wind.lfxproj");
        Require(EffectDependencies.Collect(Wind(Guid.Empty) with { AssetId = null }, path, "Wind").Effect.Key ==
                DependencyKeys.EffectPath(path), "A saved effect without identity is keyed by its file.");

        var leaves = EffectDependencies.Collect(Leaves(Id(2), Id(1), "Wind.lfxproj"), path.Replace("Wind", "Leaves"), "Leaves");
        var read = leaves.Edges.Single(edge => edge.To == "channel:fields:Weather");
        Require(read is { Kind: DependencyEdgeKind.Read, Strength: DependencyStrength.Soft, ExcludeSelf: true } &&
                read.NodeName == "Collect Weather", "A Collect node is a soft read of its tag, excluding its own effect by default.");
        var effect = leaves.Edges.Single(edge => edge.Kind == DependencyEdgeKind.Reference);
        Require(effect.To == DependencyKeys.Effect(Id(1)) && effect.Strength == DependencyStrength.Hard,
            "An Effect node is a hard reference to the effect it plays, by identity.");
        Require(leaves.EffectNodes.Count == 1, "The Effect node is listed.");
    }

    private static void Checks()
    {
        var graph = ProjectDependencyIndex.Build([Doc(Wind(Id(1)), "Wind"), Doc(Leaves(Id(2)), "Leaves"), Doc(Smoke(Id(3)), "Smoke")]);
        var issues = DependencyChecks.Run(graph);
        Require(!issues.Any(issue => issue.Tag == "Weather" && issue.Kind != DependencyIssueKind.Loop),
            "A read of a parent tag is satisfied by a published child tag.");
        Require(issues.Any(issue => issue is { Kind: DependencyIssueKind.DanglingRead, Tag: "Ember" }) &&
                issues.Any(issue => issue is { Kind: DependencyIssueKind.SimilarName, Tag: "Ember", Detail: "Embers" }),
            "A read nothing publishes warns and names a near-miss tag.");
        Require(issues.Any(issue => issue is { Kind: DependencyIssueKind.CategoryMismatch, Tag: "Wind", Detail: "fields" }),
            "A tag published only in another category says so.");
        var loop = issues.Where(issue => issue.Kind == DependencyIssueKind.Loop).ToArray();
        Require(loop.Length == 1 && loop[0].Severity == DependencyIssueSeverity.Info,
            "Leaves and Smoke reading each other is one loop, reported as information.");
        Require(issues.All(issue => issue.Kind == DependencyIssueKind.Loop || issue.Severity == DependencyIssueSeverity.Warning),
            "Every other finding is a warning (nothing stops a build).");

        var readers = DependencyQueries.DependedBy(graph, DependencyKeys.Effect(Id(1)));
        Require(readers.Any(row => row.Edge.Kind == DependencyEdgeKind.Publish && row.Through.Any(vertex => vertex.Key == DependencyKeys.Effect(Id(2)))),
            "Who depends on Wind: Leaves reads what it publishes.");
        var sources = DependencyQueries.DependsOn(graph, DependencyKeys.Effect(Id(2)));
        Require(sources.Single(row => row.Other.Key == "channel:fields:Weather").Through.Single().Key == DependencyKeys.Effect(Id(1)),
            "What Leaves depends on: its Weather read gets Wind's data.");

        // Delete impact: Top plays Leaves, which plays Wind; deleting Wind breaks Leaves and Top.
        var withNodes = ProjectDependencyIndex.Build([Doc(Wind(Id(1)), "Wind"), Doc(Leaves(Id(2), Id(1), "Wind.lfxproj"), "Leaves"),
            Doc(Effect(Id(4), [], [], [EffectNodeSchema.WithLink(Node("SpawnableGroup", "Leaves"),
                new EffectNodeSchema.Link("Leaves.lfxproj", Id(2)))]), "Top")]);
        var impact = withNodes.Impact(DependencyKeys.Effect(Id(1))).Select(vertex => vertex.Key).ToArray();
        Require(impact.SequenceEqual([DependencyKeys.Effect(Id(2)), DependencyKeys.Effect(Id(4))]),
            "Deleting an effect breaks what plays it, directly or through others, nearest first.");
        Require(withNodes.Impact("channel:particles:Embers").Count == 0, "A channel's publisher is not broken by deleting the channel.");
    }

    private static async Task Scan()
    {
        // Files on disk go through the project reader, which checks placement: these effects are valid documents.
        var folder = Folder("scan");
        Write(folder, "Wind.lfxproj", Effect(Id(1), ["Weather"], [Attractor("Wind")], []));
        Write(folder, "Leaves.lfxproj", Effect(Id(2), [], [Reader("WorldFieldCollectFields", "Weather")], []));
        File.WriteAllText(Path.Combine(folder, "Broken.lfxproj"), "{ not json");
        var graph = await ProjectDependencyIndex.ScanAsync([folder], []);
        Require(graph.Find(DependencyKeys.Effect(Id(1))) is not null && graph.Find(DependencyKeys.Effect(Id(2))) is not null &&
                graph.Edges.Any(edge => edge.From == DependencyKeys.Effect(Id(2)) && edge.To == "channel:fields:Weather"),
            "Unopened files in the project folders are read. " + string.Join(" | ", graph.Unread));
        Require(graph.Incomplete && graph.Unread.Single().StartsWith("Broken", StringComparison.Ordinal),
            "A file that cannot be read makes the graph incomplete, by name.");
        // The open Leaves (edited: it no longer reads Weather) replaces its file.
        var edited = Effect(Id(2), [], [], []);
        var open = await ProjectDependencyIndex.ScanAsync([folder], [new(edited, Path.Combine(folder, "Leaves.lfxproj"), "Leaves")]);
        Require(!open.Edges.Any(edge => edge.To == "channel:fields:Weather" && edge.Kind == DependencyEdgeKind.Read),
            "An open document counts as edited, not as saved.");
        var moved = await ProjectDependencyIndex.ScanAsync([folder], [new(edited, null, "Leaves")]);
        Require(moved.Vertices.Count(vertex => vertex.Kind == DependencyVertexKind.Effect && vertex.Id == Id(2)) == 1 &&
                !moved.Edges.Any(edge => edge.To == "channel:fields:Weather" && edge.Kind == DependencyEdgeKind.Read),
            "An open document replaces the file with the same identity even when its path differs.");
        var roots = ProjectDependencyIndex.Roots([Path.Combine(folder, "Leaves.lfxproj"), Path.Combine(folder, "Wind.lfxproj"), null], null);
        Require(roots.SequenceEqual([Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)]), "The project folders are the open effects' folders, once each.");
    }

    private static void Package()
    {
        var folder = Folder("package");
        // An Effect node plays only effects without layer graphs; the parent's own World Field reads Weather.
        var childPath = Write(folder, "Spark.lfxproj", new GraphSnapshot([], []) { AssetId = Id(5) });
        var parentPath = Path.Combine(folder, "Parent.lfxproj");
        var node = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(childPath), parentPath, Id(6), 0, 0);
        var parent = Effect(Id(6), [], [Reader("WorldFieldCollectFields", "Weather")], [node]);
        var dependencies = PackageDependency.From(parent);
        Require(dependencies.Any(item => item is { Kind: PackageDependencyKind.EmbeddedEffect, Strength: DependencyStrength.Hard } &&
                    item.Id == Id(5) && item.Name == "Spark") &&
                dependencies.Any(item => item is { Kind: PackageDependencyKind.Read, Category: DependencyChannelCategory.Fields, Name: "Weather" }),
            "A package lists the effects compiled into it and its reads.");
        var package = SpawnableGroupPackage.Compile(new GroupCompilationResolver([]).Resolve(parent, parentPath));
        Require(package.Dependencies.SequenceEqual(dependencies), "Compiling fills the package's dependency list.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var back = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(back.Dependencies.SequenceEqual(dependencies) && back.AssetId == package.AssetId,
            "The dependency table reads back, and the asset identity still closes the package.");
        var plain = SpawnableGroupPackage.Compile(new GraphSnapshot([], []));
        Require(plain.Dependencies.Count == 0 && (BitConverter.ToUInt32(SpawnableGroupPackageBinary.Serialize(plain), 20) & 16u) == 0,
            "A package without dependencies has no table and no flag (its bytes do not change).");
    }

    private static void Editor()
    {
        var main = new MainViewModel();
        var graph = main.RequireGraph();
        Require(graph.EnterLayer(GraphLayer.Field), "The World Field opens.");
        var reader = graph.CreateNode(new GraphNodeKind("WorldFieldCollectParticles"));
        graph.SetNodeTags(reader.Id, ["Nobody.Publishes"]);
        Pump(main.RefreshDependenciesAsync());
        graph.RefreshTypeDiagnostics();
        Require(graph.TypeProblems.Any(problem => problem.Node.Id == reader.Id && problem.Message.Contains("Nobody.Publishes", StringComparison.Ordinal)),
            "The Problems window shows a read nothing publishes on the reading node.");
        var answer = JsonDocument.Parse(Pump(DependencyMcpTools.Query(main, "checks", refresh: false))).RootElement;
        Require(answer.GetProperty("result").EnumerateArray().Any(item =>
                item.GetProperty("kind").GetString() == "DanglingRead" && item.GetProperty("nodeId").GetGuid() == reader.Id),
            "libera_dependencies lists the check with the reading node.");
        var dependsOn = JsonDocument.Parse(Pump(DependencyMcpTools.Query(main, refresh: false))).RootElement;
        Require(dependsOn.GetProperty("result").EnumerateArray().Any(item =>
                item.GetProperty("edge").GetString() == "read" && item.GetProperty("other").GetProperty("tag").GetString() == "Nobody.Publishes"),
            "libera_dependencies answers what the active effect depends on.");
        SharedNames(main, graph);
        SpriteLibrary(main);
        PointsLibrary(main);
    }

    // #215: libera_library_assets kind=points saves a Point Set Output's source as a library asset (the output reads it
    // back through External Points), lists it with its referencer, makes it local, links it again (soft) and locks it.
    private static void PointsLibrary(MainViewModel main)
    {
        var graph = main.RequireGraph();
        Require(graph.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        graph = main.ActiveGraphProvider.Graph;
        var spline = graph.CreateNode(new GraphNodeKind(PointSetTable.ProceduralSplineKind));
        var output = graph.CreateNode(new GraphNodeKind(PointSetTable.OutputKind));
        graph.SetParameter(output, "name", JsonSerializer.SerializeToElement("Rail"));
        Require(graph.TryConnectNodes(spline, output, out var error, "model", "points"), "The spline feeds the output: " + error);
        var saved = JsonDocument.Parse(Pump(LibraryMcpTools.Assets(main, kind: "points", action: "save", nodeId: output.Id.ToString("D"), name: "Rails"))).RootElement;
        var id = saved.GetProperty("saved").GetProperty("id").GetGuid();
        Require(saved.GetProperty("saved").GetProperty("pointSets")[0].GetString() == "Rails/Rail", "The asset names its Point Sets <Asset>/<Output>.");
        var card = graph.Nodes.Single(node => node.Definition.Kind.Value == PointSetTable.ExternalPointsKind && graph.PointSetLibraryLinkOf(node) is not null);
        Require(graph.PointSetLibraryLinkOf(card)?.Id == id, "save reads the asset back through External Points.");
        var listed = JsonDocument.Parse(Pump(LibraryMcpTools.Assets(main, kind: "points"))).RootElement.GetProperty("assets").EnumerateArray().Single();
        Require(listed.GetProperty("id").GetGuid() == id && listed.GetProperty("referencers").GetArrayLength() == 1,
            "list names the asset and the card that reads it.");
        Pump(LibraryMcpTools.Assets(main, kind: "points", action: "unlink", nodeId: card.Id.ToString("D")));
        Require(!graph.Nodes.Any(node => node.Definition.Kind.Value == PointSetTable.ExternalPointsKind && graph.PointSetLibraryLinkOf(node) is not null),
            "unlink makes the set local.");
        var reader = graph.CreateNode(new GraphNodeKind(PointSetTable.ExternalPointsKind));
        Pump(LibraryMcpTools.Assets(main, kind: "points", action: "link", nodeId: reader.Id.ToString("D"), id: id.ToString("D"), load: "soft"));
        Require(graph.PointSetLibraryLinkOf(graph.GetNode(reader.Id)) is { Soft: true, Output: "Rail" }, "link reads the asset (soft).");
        var locked = JsonDocument.Parse(Pump(LibraryMcpTools.Assets(main, kind: "points", action: "lock", id: id.ToString("D")))).RootElement;
        Require(locked.GetProperty("asset").GetProperty("locked").GetBoolean(), "lock locks the asset.");
    }

    // #227: libera_library_assets saves a Direct Draw sprite's animation as a library asset, lists it with its referencer
    // (the dependency graph's library edge), unlinks and links it again, and locks it.
    private static void SpriteLibrary(MainViewModel main)
    {
        var profiles = main.TeamProfiles;
        var directory = Path.Combine(Path.GetFullPath(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!), "library-" + Guid.NewGuid().ToString("N"));
        Require(profiles.Save(profiles.Active.Id, profiles.Active.Name, directory), "The team profile takes a library directory.");
        var graph = main.RequireGraph();
        Require(graph.EnterLayer(GraphLayer.Effect), "The Effect Graph opens.");
        graph = main.ActiveGraphProvider.Graph;
        var sprite = LiberaFx.Services.Samples.RenderNodeAuthoring.CreateSprite(graph,
            new LiberaFx.Services.Assets.EngineAsset("/Game/Tests/Flap.Flap", "Flap", "texture", "Unreal", 64, 16), 4, 1, 12);
        var saved = JsonDocument.Parse(Pump(LibraryMcpTools.Assets(main, action: "save", nodeId: sprite.Id.ToString("D"), name: "Flap"))).RootElement;
        var id = saved.GetProperty("saved").GetProperty("id").GetGuid();
        Require(LiberaFx.Services.Sprite.ParticleSpriteAuthoring.ReadLink(graph.GetNode(sprite.Id))?.Id == id, "save links the renderer.");
        var listed = JsonDocument.Parse(Pump(LibraryMcpTools.Assets(main))).RootElement.GetProperty("assets").EnumerateArray().Single();
        Require(listed.GetProperty("id").GetGuid() == id && listed.GetProperty("revision").GetInt64() == 1 &&
            listed.GetProperty("referencers").GetArrayLength() == 1, "list names the asset and the renderer that links it.");
        Pump(LibraryMcpTools.Assets(main, action: "unlink", nodeId: sprite.Id.ToString("D")));
        Require(LiberaFx.Services.Sprite.ParticleSpriteAuthoring.ReadLink(graph.GetNode(sprite.Id)) is null, "unlink makes the animation local.");
        Pump(LibraryMcpTools.Assets(main, action: "link", nodeId: sprite.Id.ToString("D"), id: id.ToString("D")));
        Require(LiberaFx.Services.Sprite.ParticleSpriteAuthoring.ReadLink(graph.GetNode(sprite.Id))?.Id == id, "link uses the asset again.");
        var locked = JsonDocument.Parse(Pump(LibraryMcpTools.Assets(main, action: "lock", id: id.ToString("D")))).RootElement;
        Require(locked.GetProperty("asset").GetProperty("locked").GetBoolean(), "lock locks the asset.");
    }

    // #201: libera_shared_point_names adds a registered name, lists its reader (External Points From = Shared name),
    // refuses to remove it while read, and removes it with confirm.
    private static void SharedNames(MainViewModel main, LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel graph)
    {
        var added = JsonDocument.Parse(Pump(SharedPointMcpTools.Names(main, "set", name: "SM_Chandelier_A/Candles", attributes: "Flame:Float"))).RootElement;
        var id = added.GetProperty("saved").GetProperty("id").GetGuid();
        Require(SharedPointNames.Find(id)?.Attributes.Single().Name == "Flame", "The registry holds the new name for the compiler.");
        // #367: a name LIBERA FX converts brings its type, and is refused with another.
        var flying = JsonDocument.Parse(Pump(SharedPointMcpTools.Names(main, "set", name: "Hero/Arrows", attributes: "Velocity"))).RootElement.GetProperty("saved");
        Require(flying.GetProperty("attributes").GetString() == "Velocity:Float3", "Velocity is a Float3.");
        try { Pump(SharedPointMcpTools.Names(main, "set", id: flying.GetProperty("id").GetString(), attributes: "Velocity:Float")); throw new InvalidOperationException("A Float is no velocity."); }
        catch (ModelContextProtocol.McpException ex) { Require(ex.Message.Contains("'Velocity'") && ex.Message.Contains("another name"), ex.Message); }
        Pump(SharedPointMcpTools.Names(main, "remove", id: flying.GetProperty("id").GetString()));
        Require(graph.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        var reader = graph.CreateNode(new GraphNodeKind(PointSetTable.ExternalPointsKind));
        graph.SetParameter(reader, "source", JsonSerializer.SerializeToElement("shared"));
        graph.SetParameter(reader, "shared", JsonSerializer.SerializeToElement(id.ToString("D")));
        graph.SetParameter(reader, "sharedName", JsonSerializer.SerializeToElement("SM_Chandelier_A/Candles"));
        var listed = JsonDocument.Parse(Pump(SharedPointMcpTools.Names(main))).RootElement.GetProperty("names").EnumerateArray().Single();
        Require(listed.GetProperty("readers").EnumerateArray().Any(item => item.GetProperty("nodeId").GetGuid() == reader.Id),
            "The list names the External Points card that reads it.");
        var refused = JsonDocument.Parse(Pump(SharedPointMcpTools.Names(main, "remove", id: id.ToString("D")))).RootElement;
        Require(!refused.GetProperty("removed").GetBoolean() && SharedPointNames.Find(id) is not null, "A read name is not removed without confirm.");
        var removed = JsonDocument.Parse(Pump(SharedPointMcpTools.Names(main, "remove", id: id.ToString("D"), confirm: true))).RootElement;
        Require(removed.GetProperty("removed").GetBoolean() && SharedPointNames.Find(id) is null, "confirm removes it.");
        Pump(main.RefreshDependenciesAsync());
        Require(ProjectDependencyService.Shared.Issues.Any(issue => issue.Kind == DependencyIssueKind.UnregisteredName && issue.Edge.NodeId == reader.Id),
            "The reader of a removed name is an unregistered-name problem.");
        ProjectSettingsFileTool(main);
    }

    // #216: libera_project_settings_file shows the file in use, points the project at another file (the lists are read
    // from it) and goes back to the local default.
    private static void ProjectSettingsFileTool(MainViewModel main)
    {
        var shown = JsonDocument.Parse(Pump(SharedPointMcpTools.SettingsFile(main))).RootElement;
        Require(!shown.GetProperty("shared").GetBoolean() && shown.GetProperty("file").GetString() == main.TeamProfiles.DefaultProjectSettingsPath,
            "Unset, the tool shows the local default file.");
        var other = Path.Combine(Path.GetDirectoryName(main.TeamProfiles.DefaultProjectSettingsPath)!, "mcp-project-settings", Guid.NewGuid().ToString("N"), "team.lfxsettings");
        var set = JsonDocument.Parse(Pump(SharedPointMcpTools.SettingsFile(main, other))).RootElement;
        Require(set.GetProperty("shared").GetBoolean() && set.GetProperty("file").GetString() == other &&
                set.GetProperty("sharedPointNames").GetInt32() == 0 && SharedPointNames.Current.Count == 0,
            "Setting a path reads the lists from the new file.");
        // #300: the owner name and the material parameters live in the same file; a used owner stays.
        Pump(SharedPointMcpTools.SettingsFile(main, owner: "first"));
        var listed = JsonDocument.Parse(Pump(MaterialParameterMcpTools.Parameters(main, "append", "Glow", owner: "studio", lanes: "red, green, blue, strength", defaults: "0, 0.5, 0, 1"))).RootElement;
        var glow = listed.GetProperty("parameters").EnumerateArray().Single();
        Require(glow.GetProperty("fullName").GetString() == "studio.params/Glow" && glow.GetProperty("firstChannel").GetInt32() == 32 &&
                glow.GetProperty("default")[1].GetDouble() == 0.5 && glow.GetProperty("lanes")[3].GetString() == "strength", "Append names the first parameter: " + listed);
        foreach (var refused in new Func<Task<string>>[]
                 {
                     () => SharedPointMcpTools.SettingsFile(main, owner: "other"), () => MaterialParameterMcpTools.Parameters(main, "append", "Glow"),
                     () => MaterialParameterMcpTools.Parameters(main, "append", "Heat", owner: "other"), () => MaterialParameterMcpTools.Parameters(main, "append", "Heat", defaults: "1, x"),
                     () => MaterialParameterMcpTools.Parameters(main, "retire", "Heat"), () => MaterialParameterMcpTools.Parameters(main, "remove", "Glow")
                 })
        {
            try { Pump(refused()); }
            catch (ModelContextProtocol.McpException) { continue; }
            throw new InvalidOperationException("A change the material parameter list does not allow must be refused.");
        }
        var retired = JsonDocument.Parse(Pump(MaterialParameterMcpTools.Parameters(main, "retire", "Glow"))).RootElement;
        Require(retired.GetProperty("parameters")[0].GetProperty("retired").GetBoolean(), "Retire keeps the entry.");
        Require(JsonDocument.Parse(Pump(SharedPointMcpTools.SettingsFile(main))).RootElement.GetProperty("owner").GetString() == "studio", "The settings file tool shows the owner.");
        var reset = JsonDocument.Parse(Pump(SharedPointMcpTools.SettingsFile(main, ""))).RootElement;
        Require(!reset.GetProperty("shared").GetBoolean(), "An empty path goes back to the local default.");
        try { Pump(SharedPointMcpTools.SettingsFile(main, "relative.lfxsettings")); throw new InvalidOperationException("A relative path must be refused."); }
        catch (ModelContextProtocol.McpException) { }
    }

    private static GraphSnapshot Effect(Guid id, IReadOnlyList<string> effectTags, IReadOnlyList<GraphNodeSnapshot> worldField,
        IReadOnlyList<GraphNodeSnapshot> nodes)
    {
        var field = Node(GraphLayers.FieldLayerKind, "World Field") with
        {
            ChildGraph = new GraphSnapshot(worldField, []),
            Parameters = GraphLayers.WithTags(null, effectTags)
        };
        return new GraphSnapshot([field, .. nodes], []) { AssetId = id == Guid.Empty ? null : id };
    }

    private static GraphNodeSnapshot Attractor(string tag) =>
        Node("WorldFieldPublishAttractor", "Publish " + tag) with { Parameters = GraphLayers.WithTags(null, [tag]) };

    private static GraphNodeSnapshot Reader(string kind, string tag) => Node(kind, "Collect " + tag) with
    {
        Parameters = GraphLayers.WithTags([new("fieldName", "string", JsonSerializer.SerializeToElement("Read" + tag.Replace(".", "")))], [tag])
    };

    private static GraphNodeSnapshot Writer(string kind, string tag) => Node(kind, "Write " + tag) with
    {
        Parameters = GraphLayers.WithTags([new(WorldFieldTable.WriteParameter, "bool", JsonSerializer.SerializeToElement(true))], [tag])
    };

    private static GraphNodeSnapshot Node(string kind, string name)
    {
        var definition = GraphNodeDefinition.All.FirstOrDefault(item => item.Kind.Value == kind);
        return new(Guid.NewGuid(), definition?.Kind ?? new GraphNodeKind(kind), name, 0, 0, definition?.PortType ?? "",
            definition?.PortCategory ?? default);
    }

    // The UI thread is this thread: run its queued work until the task ends.
    private static void Pump(Task task)
    {
        var until = DateTime.UtcNow.AddSeconds(30);
        while (!task.IsCompleted && DateTime.UtcNow < until)
        {
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            Thread.Sleep(1);
        }
        Avalonia.Threading.Dispatcher.UIThread.RunJobs();
        task.GetAwaiter().GetResult();
    }

    private static T Pump<T>(Task<T> task)
    {
        Pump((Task)task);
        return task.Result;
    }

    private static DependencyDocument Doc(GraphSnapshot graph, string name) => new(graph, null, name);

    private static bool Has(IEnumerable<DependencyEdge> edges, DependencyEdgeKind kind, string to) =>
        edges.Any(edge => edge.Kind == kind && edge.To == to);

    private static Guid Id(int value) => new($"d2030000-0000-0000-0000-{value:D12}");

    private static string Folder(string name)
    {
        var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 } data ? data : Path.GetTempPath();
        var folder = Path.Combine(root, "dependency-graph-" + name + "-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        return folder;
    }

    private static string Write(string folder, string name, GraphSnapshot graph)
    {
        var path = Path.Combine(folder, name);
        var stateId = Guid.NewGuid();
        var document = new LiberaFxProjectDocument
        {
            Nodes = graph.Nodes.Select(node => new LiberaFxProjectNode(node.Id, node.Name, node.Kind.ToString(), node.X, node.Y,
                node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic, node.GroupOverrides)).ToList(),
            Connections = [],
            AssetId = graph.AssetId,
            History = new(stateId, stateId, Guid.NewGuid(), 1, [new(stateId, null, null, name, "Main", false, graph)])
        };
        File.WriteAllText(path, JsonSerializer.Serialize(document, Options));
        return path;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
