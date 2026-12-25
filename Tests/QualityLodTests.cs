using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #146/#185/#247 quality and LOD of draws (docs/design/quality-lod.md §3.2, §4.1, §5): the hidden "drawLevels" of
// renderer cards and Spawnable Groups, the stored forms, presets baked at compile (the copy when the project lacks
// them), the package's "drawLevels" with shared entries and each renderer's target "levels", the effect's bands in
// every Spawnable scope, the parent rule (QualityLodTests.Rows) and persistence.
public static partial class QualityLodTests
{
    private static readonly Guid PresetId = Guid.Parse("6b1f3c62-5c1e-4b8e-9f3a-2d7c0e4a9b11");

    public static void Run()
    {
        RenderTargets.ResetCurrent();
        var presets = QualityLevels.Presets;
        try
        {
            Parameters();
            Model();
            Package();
            Fade();
            Presets();
            SpawnableScope();
            Stops();
            FeatureLevels();
            Rows();
            Persistence();
            Edits();
            Screen();
            BudgetScreen();
            Mcp();
            SettingsTab();
        }
        finally { QualityLevels.Presets = presets; }
        Console.WriteLine("Quality and LOD: parameters, stored forms, package entries, presets, Spawnable scopes, the parent rule, persistence, edits and the screen passed.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Rejected(Action action, string expected, string label)
    {
        try { action(); }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal)) { return; }
        catch (Exception error) { throw new InvalidOperationException($"{label} must be rejected with '{expected}', got: {error.Message}"); }
        throw new InvalidOperationException($"{label} must be rejected with '{expected}'.");
    }

    private static void Parameters()
    {
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.RendererCards is { Count: > 0 }))
            Require(definition.Parameters.Single(p => p.Id == DrawLevels.RendererParameterId) is { Hidden: true, Type: "string" } levels &&
                levels.DefaultValue.GetString() == "", $"{definition.TypeName} has the hidden drawLevels parameter (\"\" = everywhere).");
        var spawnable = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        Require(spawnable.Parameters.Single(p => p.Id == DrawLevels.RendererParameterId) is { Hidden: true, Type: "string" } &&
            spawnable.Parameters.All(p => p.Id != DrawLevels.ScopeParameterId),
            "A Spawnable Group has the hidden drawLevels parameter (a row of the table) and no LOD bands of its own.");
    }

    private static LodTierBands Tier(Guid? preset, IReadOnlyList<double> bands) => new(preset, bands);

    private static ScopeLodLevels Levels(params LodTierBands[] tiers) =>
        new(DrawLevels.DefaultHysteresis, [.. tiers, .. Enumerable.Repeat(LodTierBands.None, QualityLevels.TierCount - tiers.Length)]);

    private static void Model()
    {
        Require(DrawLevels.SerializeScope(null) == "" && DrawLevels.SerializeScope(ScopeLodLevels.Default) == "" &&
            DrawLevels.ParseScope("") is null, "Default scope settings store nothing.");
        var levels = Levels(LodTierBands.None, LodTierBands.None, Tier(PresetId, [20, 60]));
        var json = DrawLevels.SerializeScope(levels);
        var parsed = DrawLevels.ParseScope(json)!;
        Require(parsed.Tiers[2].Preset == PresetId && parsed.Tiers[2].Bands.SequenceEqual([20.0, 60.0]) && parsed.Hysteresis == 0.1,
            "Scope settings round-trip: " + json);
        Rejected(() => DrawLevels.Validate(levels with { Hysteresis = 0.9 }), "hysteresis", "Hysteresis above 0.5");
        Rejected(() => DrawLevels.Validate(Levels(Tier(null, [30, 10]))), "increasing", "Decreasing bands");
        Rejected(() => DrawLevels.Validate(Levels(Tier(null, Enumerable.Range(1, 65).Select(i => (double)i).ToArray()))), "at most 64", "65 bands");
        Require(DrawLevels.ParseScope(DrawLevels.SerializeScope(Levels(Tier(null, Enumerable.Range(1, 20).Select(i => i * 5.0).ToArray()))))!
            .Tiers[0].Bands.Count == 20, "Twenty bands are fine (no design limit).");
        Rejected(() => DrawLevels.ParseScope("{\"tiers\":[]}"), "5 tiers", "A tier list that is not five long");

        Require(DrawLevels.ParseMembership("").All(tier => tier.All) && DrawLevels.SerializeMembership(DrawLevels.AlwaysEverywhere) == "",
            "An empty membership draws everywhere.");
        var membership = DrawLevels.ParseMembership("[false,false,[1,0,1],true,true]");
        Require(membership[0].IsNever && membership[2].Bands.SequenceEqual([0, 1]) && membership[3].All,
            "Membership: false = never, a band list, true = every distance.");
        Require(DrawLevels.SerializeMembership(membership) == "[false,false,[0,1],true,true]", "Membership serializes canonically.");
        Rejected(() => DrawLevels.ParseMembership("[true,true]"), "5 tiers", "A short membership");
        Rejected(() => DrawLevels.ParseMembership("[true,true,[-1],true,true]"), "band index", "A negative band index");
        Rejected(() => DrawLevels.ParseMembership("[true,true,\"x\",true,true]"), "true, false", "A text entry");
        Require(DrawLevels.Intersect(TierMembership.Always, new TierMembership(false, [1])).Bands.SequenceEqual([1]) &&
            DrawLevels.Intersect(new TierMembership(false, [0, 1]), new TierMembership(false, [1, 2])).Bands.SequenceEqual([1]) &&
            DrawLevels.Intersect(TierMembership.Always, TierMembership.Always).All &&
            DrawLevels.Intersect(TierMembership.Never, TierMembership.Always).IsNever, "Rows meet: every distance only when both draw everywhere.");
    }

    private static GraphNodeSnapshot Particle(string name, string? membership = null)
    {
        RenderTargetTests.CpuSample(out var system, null, material: false);
        GraphSnapshot Visit(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind)
                ? node with { Parameters = Set(node.Parameters, DrawLevels.RendererParameterId, membership) }
                : node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup ? node with { ChildGraph = Visit(child) } : node).ToArray()
        };
        return system with { Name = name, ChildGraph = Visit(system.ChildGraph!) };
    }

    private static IReadOnlyList<NodeParameterSnapshot>? Set(IReadOnlyList<NodeParameterSnapshot>? parameters, string id, string? value) =>
        value is null ? parameters : [.. (parameters ?? []).Where(p => p.Id != id), new(id, "string", JsonSerializer.SerializeToElement(value))];

    private static JsonElement Render(GraphSnapshot graph)
    {
        using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootRenderConfiguration);
        return scene.RootElement.Clone();
    }

    private static JsonElement Target(JsonElement render, Guid system) => render.GetProperty("cpuParticles").EnumerateArray()
        .Single(entry => (entry.TryGetProperty("systemNodeId", out var id) ? id : entry.GetProperty("nodeId")).GetGuid() == system).GetProperty("target");

    private static int? LevelsOf(JsonElement render, Guid system) =>
        Target(render, system).TryGetProperty("levels", out var levels) ? levels.GetInt32() : null;

    private static void Package()
    {
        QualityLevels.Presets = [];
        // A: everywhere. B, B2: High and up (one shared entry). C: High within 20 m, always on Ultra and Cinematic.
        var a = Particle("A");
        var b = Particle("B", "[false,false,true,true,true]");
        var b2 = Particle("B2", "[false,false,true,true,true]");
        var c = Particle("C", "[false,false,[0],true,true]");
        var graph = new GraphSnapshot([a, b, b2, c], [])
        {
            AutoDestroyWhenIdle = false,
            LodLevels = Levels(LodTierBands.None, LodTierBands.None, Tier(null, [20, 60])) with { Hysteresis = 0.2 }
        };
        var render = Render(graph);
        var levels = render.GetProperty(DrawLevelsLowering.Property);
        Require(levels.GetProperty("hysteresis").GetDouble() == 0.2 &&
            levels.GetProperty("tiers").GetRawText() == "[[],[],[20,60],[],[]]" &&
            levels.GetProperty("entries").GetRawText() == "[[false,false,true,true,true],[false,false,[0],true,true]]",
            "The render configuration carries the resolved bands and the distinct entries: " + levels.GetRawText());
        Require(LevelsOf(render, a.Id) is null && LevelsOf(render, b.Id) == 0 && LevelsOf(render, b2.Id) == 0 && LevelsOf(render, c.Id) == 1,
            "Each limited renderer's target names its entry; equal memberships share one; A has none.");
        Require(!levels.TryGetProperty("defaultTier", out _) && !render.TryGetProperty(DrawLevelsLowering.DefaultTierProperty, out _),
            "A project that keeps High as its default tier bakes no default tier.");
        var previousDefault = QualityLevels.CurrentDefaultTier;
        QualityLevels.CurrentDefaultTier = 0;
        try
        {
            var low = Render(graph);
            Require(low.GetProperty(DrawLevelsLowering.Property).GetProperty("defaultTier").GetInt32() == 0 &&
                low.GetProperty(DrawLevelsLowering.DefaultTierProperty).GetInt32() == 0,
                "The project's default tier (Low) is baked into drawLevels (engines' bands) and the root (Core): " + low.GetRawText());
        }
        finally
        {
            QualityLevels.CurrentDefaultTier = previousDefault;
        }

        var plain = Render(new GraphSnapshot([Particle("A"), Particle("B", "[true,true,true,true,true]")], []) { AutoDestroyWhenIdle = false });
        Require(!plain.TryGetProperty(DrawLevelsLowering.Property, out _), "Without limited renderers the scope writes no drawLevels.");

        // A band the tier does not have is dropped at compile (and noted).
        var stale = new GraphSnapshot([Particle("C", "[false,false,[0,3],true,true]")], [])
        {
            AutoDestroyWhenIdle = false,
            LodLevels = Levels(LodTierBands.None, LodTierBands.None, Tier(null, [20, 60]))
        };
        Require(Render(stale).GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetRawText() == "[[false,false,[0],true,true]]",
            "A membership in a removed band is dropped.");
        Require(DrawLevelsLowering.Notes(stale).Single().Contains("band 4", StringComparison.Ordinal),
            "The dropped band is noted: " + string.Join(" | ", DrawLevelsLowering.Notes(stale)));
        Rejected(() => Render(new GraphSnapshot([Particle("X", "[true]")], []) { AutoDestroyWhenIdle = false }), "lists 5 tiers",
            "A broken membership names its renderer");
    }

    private static void Presets()
    {
        var c = Particle("C", "[false,false,[1],true,true]");
        var graph = new GraphSnapshot([c], [])
        {
            AutoDestroyWhenIdle = false,
            LodLevels = Levels(LodTierBands.None, LodTierBands.None, Tier(PresetId, [5, 10]))
        };
        // The project's current preset wins over the saved copy (baked into the package).
        QualityLevels.Presets = [new(PresetId, "Small hit FX", [10, 30, 60])];
        var render = Render(graph);
        Require(render.GetProperty(DrawLevelsLowering.Property).GetProperty("tiers")[2].GetRawText() == "[10,30,60]" &&
            DrawLevelsLowering.Notes(graph).Count == 0, "A preset compiles with its current bands: " + render.GetRawText());
        Require(DrawLevels.Refresh(graph.LodLevels!, QualityLevels.Presets).Tiers[2].Bands.SequenceEqual([10.0, 30.0, 60.0]),
            "Refreshing updates the saved copy.");
        // A changed preset is picked up on the next compile.
        QualityLevels.Presets = [new(PresetId, "Small hit FX", [15, 45])];
        Require(Render(graph).GetProperty(DrawLevelsLowering.Property).GetProperty("tiers")[2].GetRawText() == "[15,45]",
            "The next compile takes the changed preset.");
        // Without the preset the copy is used and noted; band 1 still exists in the copy.
        QualityLevels.Presets = [];
        Require(Render(graph).GetProperty(DrawLevelsLowering.Property).GetProperty("tiers")[2].GetRawText() == "[5,10]" &&
            DrawLevelsLowering.Notes(graph).Single().Contains("saved copy", StringComparison.Ordinal),
            "A missing preset uses the copy with a note.");
    }

    private static GraphNodeSnapshot Node(GraphNodeKind kind, GraphSnapshot? child)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        return new(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child, Parameters: []);
    }

    // The effect: "Smoke" (not on Low) and a Spawnable Group "Debris" holding "Chunks"; LOD bands 100 m on Low, 20 / 60 m
    // on High. A Debris membership (the group row) can be given.
    private static GraphSnapshot Document(out GraphNodeSnapshot debris, out GraphNodeSnapshot chunks, string? debrisLevels = null)
    {
        chunks = Particle("Chunks", "[[0],true,[1],true,true]");
        debris = Node(GraphNodeKind.SpawnableGroup, new GraphSnapshot([chunks], [])) with
        {
            Name = "Debris",
            Parameters = debrisLevels is null ? [] : [new(DrawLevels.RendererParameterId, "string", JsonSerializer.SerializeToElement(debrisLevels))]
        };
        var spawn = Node(GraphNodeKind.InputSignal, null) with
        {
            Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("spawn"))]
        };
        return new GraphSnapshot([spawn, Particle("Smoke", "[false,true,true,true,true]"), debris], [new(spawn.Id, debris.Id, "spawn", "then")])
        {
            AutoDestroyWhenIdle = false,
            LodLevels = Levels(Tier(null, [100]), LodTierBands.None, Tier(null, [20, 60]))
        };
    }

    private static JsonElement ScopeLevels(SpawnableGroupPackage package, Guid? scope)
    {
        using var render = JsonDocument.Parse(scope is { } id ? package.Templates.Single(item => item.ContainerId == id).RenderConfiguration : package.RootRenderConfiguration);
        return render.RootElement.Clone();
    }

    private static void SpawnableScope()
    {
        QualityLevels.Presets = [];
        // Every scope compiles with the effect's bands; each Spawnable instance measures from its own origin (engines).
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Document(out var debris, out var chunks)));
        var levels = ScopeLevels(package, debris.Id).GetProperty(DrawLevelsLowering.Property);
        Require(levels.GetProperty("tiers").GetRawText() == "[[100],[],[20,60],[],[]]" &&
            levels.GetProperty("entries").GetRawText() == "[[[0],true,[1],true,true]]" && LevelsOf(ScopeLevels(package, debris.Id), chunks.Id) == 0,
            "A Spawnable scope writes the effect's bands: " + levels.GetRawText());
        Require(ScopeLevels(package, null).GetProperty(DrawLevelsLowering.Property).GetProperty("tiers").GetRawText() == "[[100],[],[20,60],[],[]]",
            "The root writes the same bands.");

        // The group row is the parent: off on Medium, near only on High; Chunks meets it.
        package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Document(out debris, out _, "[true,false,[0],true,true]")));
        Require(ScopeLevels(package, debris.Id).GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetRawText() ==
            "[[[0],false,false,true,true]]",
            "A card under a group draws only where the group draws: " + ScopeLevels(package, debris.Id).GetRawText());

        // LOD bands a Spawnable Group stored before #247 are not read any more: it uses the effect's.
        var stale = Document(out debris, out _);
        stale = DrawOrderEdits.Apply(stale, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [debris.Id] = [new(DrawLevels.ScopeParameterId, "string", JsonSerializer.SerializeToElement(
                DrawLevels.SerializeScope(Levels(Tier(null, [8]), Tier(null, [8]), Tier(null, [8]), Tier(null, [8]), Tier(null, [8])))))]
        });
        package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(stale));
        Require(ScopeLevels(package, debris.Id).GetProperty(DrawLevelsLowering.Property).GetProperty("tiers").GetRawText() == "[[100],[],[20,60],[],[]]",
            "A Spawnable Group's own lodLevels is ignored.");
        Rejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Document(out _, out _, "not json"))), "Quality and LOD of 'Debris'",
            "A broken group membership");
    }

    private static void Persistence()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var document = Document(out var debris, out _, "[true,false,true,true,true]");
        workspace.InitializeFromSnapshot(document with { LodLevels = Levels(Tier(PresetId, [3, 9])) });
        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
        saved.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult().Graph;
        Require(loaded.LodLevels?.Tiers[0].Preset == PresetId && loaded.LodLevels.Tiers[0].Bands.SequenceEqual([3.0, 9.0]),
            "The effect's LOD bands (preset id and copy) are saved with the document.");
        Require(DrawLevels.Membership(loaded.Nodes.Single(node => node.Id == debris.Id))[1].IsNever,
            "A Spawnable Group's row membership is saved.");
        Require(GraphSnapshot.ContentEquals(loaded, loaded with { LodLevels = DrawLevels.ParseScope(DrawLevels.SerializeScope(loaded.LodLevels)) }) &&
            !GraphSnapshot.ContentEquals(loaded, loaded with { LodLevels = null }), "Content equality compares the LOD bands.");
    }
}
