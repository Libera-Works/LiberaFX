using System.Text;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #391 a row can be off at a Feature Level (docs/design/target-renderers.md §12): the hidden "offAtFeatureLevels", its edits with the
// parent rule, the package ("offAt" of entries, Stop rows and procedural resources, the levels of the engine's renderers, the header
// flag), what is no longer missing in a renderer, the columns of the page and MCP.
public static partial class QualityLodTests
{
    private const string Reduced = "Unity/builtin", Minimal = "Godot/compatibility", Full = "Godot/forwardPlus";

    private static void FeatureLevels()
    {
        QualityLevels.Presets = [];
        var before = TargetRenderers.Current;
        try
        {
            FeatureLevelForms();
            FeatureLevelPackage();
            FeatureLevelResources();
            FeatureLevelJudgement();
            FluidRows();
            FeatureLevelPage();
        }
        finally { TargetRenderers.Current = before; }
    }

    private static void FeatureLevelForms()
    {
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.RendererCards is { Count: > 0 } || item.Kind == GraphNodeKind.SpawnableGroup))
            Require(definition.Parameters.Single(p => p.Id == DrawLevels.OffAtParameterId) is { Hidden: true, Type: "string" } levels && levels.DefaultValue.GetString() == "",
                $"{definition.TypeName} has the hidden offAtFeatureLevels parameter (\"\" = off at none).");

        var root = Document(out var debris, out var chunks);
        GraphNodeSnapshot Node(GraphSnapshot graph, Guid id) => DrawOrderEdits.Find(graph, id)!;
        var off = DrawLevelsEdits.SetFeatureLevelOn(root, debris.Id, 1, false);
        Require(DrawOrder.Text(Node(off, debris.Id).Parameters, DrawLevels.OffAtParameterId) == "[1]" && DrawLevels.OffAt(Node(off, debris.Id)) == 1,
            "The row keeps the levels it is off at, and no renderer.");
        Require(ReferenceEquals(DrawLevelsEdits.SetFeatureLevelOn(root, debris.Id, 1, true), root), "An edit that changes nothing gives the same graph.");
        Rejected(() => DrawLevelsEdits.SetFeatureLevelOn(off, chunks.Id, 1, false), "'Debris' above 'Chunks' is off at Feature Level 1", "A row under an off row");
        off = DrawLevelsEdits.SetFeatureLevelOn(off, chunks.Id, 3, false);
        Require(DrawLevelsTree.Walk(DrawLevelsTree.Build(off)).Single(place => place.Row.Node.Id == chunks.Id).EffectiveOffAt == 5, "A row is off at its own levels and those above it.");
        off = DrawLevelsEdits.SetFeatureLevelOn(off, debris.Id, 1, true);
        Require(DrawOrder.Text(Node(off, debris.Id).Parameters, DrawLevels.OffAtParameterId) == "", "On everywhere stores nothing.");
        Rejected(() => { try { DrawLevelsEdits.SetFeatureLevelOn(root, debris.Id, 4, false); } catch (ArgumentOutOfRangeException error) { throw new InvalidDataException(error.Message); } },
            "1 (minimal), 2 (reduced) or 3 (full)", "Feature Level 4");
        foreach (var wrong in new[] { "[0]", "[4]", "1", "[\"1\"]", "null", "[1.5]" })
            Rejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(With(root, debris.Id, wrong))), "1 (minimal), 2 (reduced) or 3 (full)", "offAtFeatureLevels " + wrong);
    }

    private static GraphSnapshot With(GraphSnapshot graph, Guid id, string levels) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Id == id ? node with { Parameters = Set(node.Parameters, DrawLevels.OffAtParameterId, levels) } : node)]
    };

    private static void FeatureLevelPackage()
    {
        TargetRenderers.Current = [];
        var graph = Document(out var debris, out var chunks);
        var plain = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        Require(!plain.UsesFeatureLevels && ReferenceEquals(plain, plain.WithRendererLevels("Godot")) && plain.For("Godot").TargetEngine == "Godot" &&
            !Encoding.UTF8.GetString(plain.For("Godot").RootRenderConfiguration).Contains("eatureLevels", StringComparison.Ordinal) &&
            !Encoding.UTF8.GetString(SpawnableGroupPackageBinary.Serialize(plain)).Contains("offAt", StringComparison.Ordinal), "A package without a row that is off has nothing new.");

        // Smoke is off at 1, its second renderer would not be; Debris at 2 with Stop, and Chunks in it at 1.
        var smoke = graph.Nodes.Single(node => node.Name == "Smoke");
        graph = DrawLevelsEdits.SetFeatureLevelOn(graph, smoke.Id, 1, false);
        graph = DrawLevelsEdits.SetStop(DrawLevelsEdits.SetFeatureLevelOn(graph, debris.Id, 2, false), debris.Id, true);
        graph = DrawLevelsEdits.SetFeatureLevelOn(graph, chunks.Id, 1, false);
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        string OffAt(Guid? scope) => ScopeLevels(package, scope).GetProperty(DrawLevelsLowering.Property).GetProperty(DrawLevelsLowering.OffAtProperty).GetRawText();
        Require(package.UsesFeatureLevels && OffAt(null) == "[1]" && OffAt(debris.Id) == "[3]", $"Each entry has its levels, with those of the rows above: {OffAt(null)} {OffAt(debris.Id)}");
        var stops = ScopeLevels(package, null).GetProperty(DrawLevelsLowering.StopsProperty).GetRawText();
        Require(stops == $"[{{\"kind\":\"spawnable\",\"container\":\"{debris.Id:D}\",\"tiers\":0,\"offAt\":2}}]", "A Stop row stops at its levels: " + stops);

        // Equal tiers with other levels are another entry. A draw that is limited by a level alone has an entry too.
        var (a, b, c) = (Particle("A"), Particle("B"), Particle("C"));
        var three = With(With(new GraphSnapshot([a, b, c], []) { AutoDestroyWhenIdle = false }, a.Id, "[1]"), b.Id, "[2,1]");
        var render = Render(three);
        Require(LevelsOf(render, a.Id) == 0 && LevelsOf(render, b.Id) == 1 && LevelsOf(render, c.Id) is null &&
            render.GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetRawText() == "[[true,true,true,true,true],[true,true,true,true,true]]" &&
            render.GetProperty(DrawLevelsLowering.Property).GetProperty(DrawLevelsLowering.OffAtProperty).GetRawText() == "[1,3]", "One entry for each set of levels: " + render.GetRawText());

        // The levels of the renderers are the engine's, with the project's changes, checked or not.
        Require(!ScopeLevels(package, null).TryGetProperty(DrawLevelsLowering.RendererLevelsProperty, out _), "Without an engine there is no renderer to name.");
        string Levels(string engine) => ScopeLevels(package.For(engine), null).TryGetProperty(DrawLevelsLowering.RendererLevelsProperty, out var levels) ? levels.GetRawText() : "";
        Require(Levels("Godot") == "{\"forwardPlus\":3,\"mobile\":2,\"compatibility\":1}" && Levels("Unity") == "{\"urp\":3,\"builtin\":2}" && Levels("NoSuchEngine") == "",
            $"The package knows its engine's renderers: {Levels("Godot")} {Levels("Unity")}");
        TargetRenderers.Current = [new(Minimal, 2)];
        Require(Levels("Godot") == "{\"forwardPlus\":3,\"mobile\":2,\"compatibility\":2}", "The project's own level counts: " + Levels("Godot"));

        var read = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package.For("Godot")));
        Require(read.UsesFeatureLevels && read.TargetEngine == "Godot" && !SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(plain)).UsesFeatureLevels,
            "The header says it, so an older runtime refuses the package.");
        // A change of the check alone is a new package for the preview, not a changed value.
        Require(!LiberaFx.Services.Preview.PackageParameterDelta.TryCreatePayload(three, With(three, a.Id, "[2]"), 1, out _), "A check is sent as a program.");
    }

    // A material is off where everything that draws it is off.
    private static void FeatureLevelResources()
    {
        var root = RenderTargetTests.CpuSample(out var system, null);
        var ring = root.Nodes.Single(node => node.Id != system.Id);
        var card = DrawLevelsEdits.Entries(root, null).Single().Renderer;
        int? OffAt(GraphSnapshot graph)
        {
            var found = Render(graph).GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("nodeId").GetGuid() == ring.Id);
            return found.TryGetProperty(DrawLevelsLowering.OffAtProperty, out var mask) ? mask.GetInt32() : null;
        }
        Require(OffAt(root) is null && OffAt(DrawLevelsEdits.SetFeatureLevelOn(root, card.Id, 1, false)) == 1 && OffAt(DrawLevelsEdits.SetFeatureLevelOn(root, system.Id, 2, false)) == 2,
            "The material of the only draw goes with it.");

        // A texture, a material that reads it, two draws of the material, and a GPU draw of the texture.
        const string texture = "11111111-1111-1111-1111-111111111111", material = "22222222-2222-2222-2222-222222222222", unused = "33333333-3333-3333-3333-333333333333";
        static string Draw(string material, int entry) => $$$"""{"proceduralMaterial":"{{{material}}}","target":{"levels":{{{entry}}}}}""";
        string Scene(params string[] draws) => $$"""
            {"cpuParticles":[{{string.Join(',', draws)}}],"drawLevels":{"offAt":[1,3,0]},"proceduralResources":[{"nodeId":"{{texture}}"},{"nodeId":"{{material}}","textures":[{"producerNodeId":"{{texture}}"}]},{"nodeId":"{{unused}}"}]}
            """;
        int?[] Masks(string scene, string gpu = "")
        {
            using var parsed = JsonDocument.Parse(ProceduralLevels.AddTo(Encoding.UTF8.GetBytes(scene), Encoding.UTF8.GetBytes(gpu)));
            return [.. parsed.RootElement.GetProperty("proceduralResources").EnumerateArray().Select(item => item.TryGetProperty("offAt", out var mask) ? mask.GetInt32() : (int?)null)];
        }
        Require(Masks(Scene(Draw(material, 1))).SequenceEqual([3, 3, null]), "A texture goes with its material; one that nothing names stays.");
        Require(Masks(Scene(Draw(material, 1), Draw(material, 0))).SequenceEqual([1, 1, null]), "Two draws: only where both are off.");
        Require(Masks(Scene(Draw(material, 1), Draw(material, 2))).SequenceEqual([null, null, null]), "One draw that is always on keeps both.");
        Require(Masks(Scene(Draw(material, 1)), $$$"""{"programs":[{"renderers":[{"proceduralTexture":"{{{texture}}}","target":{"levels":0}}]}]}""").SequenceEqual([1, 3, null]), "A GPU draw counts.");
        Require(Masks(Scene(Draw(material, 1)), $$"""{"programs":[{"resource":"{{texture}}"}]}""").SequenceEqual([null, 3, null]), "What is no draw keeps the texture.");
    }

    private static void FeatureLevelJudgement()
    {
        TargetRenderers.Current = [new(Minimal), new(Reduced), new(Full)];
        var judge = new RendererJudge(RendererJudge.For(EngineTargets.All)!.Renderers);
        string Missing(GraphSnapshot graph) => string.Join(' ', judge.In(judge.Inside(graph, RendererNeedsScope.Of(graph)).Missing).Select(renderer => renderer.Id));
        var gpu = RenderTargetTests.GpuSample(out var particle, null);
        Require(Missing(gpu) == Minimal, "GPU particles are missing in the minimal renderer: " + Missing(gpu));
        Require(Missing(With(gpu, particle.Id, "[1]")) == "" && Missing(With(gpu, particle.Id, "[2]")) == Minimal, "Off at its level it is handled, with everything inside it.");
        var group = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.SpawnableGroup);
        var outer = new GraphNodeSnapshot(Guid.NewGuid(), group.Kind, "Group", 0, 0, group.PortType, group.PortCategory, ChildGraph: gpu);
        var inside = new GraphSnapshot([outer], []);
        Require(Missing(inside) == Minimal && Missing(With(inside, outer.Id, "[1]")) == "" && Missing(inside) == Minimal, "The same graph below another row has its own answer.");

        // A texture with a wire moves, and the minimal renderer has none that moves. It is judged by the draws that show it.
        GraphNodeSnapshot Node(string typeName) => GraphNodeDefinition.All.Single(item => item.TypeName == typeName) is var definition
            ? new(Guid.NewGuid(), definition.Kind, typeName, 0, 0, definition.PortType, definition.PortCategory) : null!;
        var root = RenderTargetTests.CpuSample(out var system, null);
        var ring = root.Nodes.Single(node => node.Id != system.Id);
        var (texture, value, second) = (Node("ProceduralTexture"), Node("Time"), system with { Id = Guid.NewGuid() });
        var pin = root.Connections.Single().TargetPortId;
        var shared = root with
        {
            Nodes = [ring, system, second, texture, value],
            Connections = [.. root.Connections, new(ring.Id, second.Id, pin, "value"), new(texture.Id, ring.Id, "texture0", "value"), new(value.Id, texture.Id, "input", "value")]
        };
        Require(Missing(shared) == Minimal, "a moving texture is missing: " + Missing(shared));
        var one = With(shared, system.Id, "[1]");
        Require(Missing(one) == Minimal && FeatureLevelUse.StillUsedBy(texture, one, 1).Single().Id == second.Id &&
            FeatureLevelUse.StillUsedBy(texture, one, 2).Count == 0 && FeatureLevelUse.StillUsedBy(texture, shared, 1).Count == 0, "While one draw shows it, it is missing; the draw has a name.");
        Require(NotDrawnState.Of(judge, texture, one, RendererNeedsScope.Of(one))!.Text.Contains(LocalizationService.Shared.Get("NotDrawn.StillUsed", 1, second.Name), StringComparison.Ordinal),
            "The Inspector says which row still uses it.");
        Require(Missing(With(one, second.Id, "[1]")) == "", "With both draws off it is handled.");
    }

    // A fluid is on or off per tier and Feature Level. Off is stopped, and what shows its texture is off with it.
    private static void FluidRows()
    {
        TargetRenderers.Current = [new(Minimal), new(Reduced), new(Full)];
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var (fluids, producer) = LocalFieldTestGraphs.AddFluid(workspace);
        var drawn = workspace.CreateDirectRibbonNode([new("assetPath", "string", JsonSerializer.SerializeToElement("/Game/LiberaTests/UnusedTexture.UnusedTexture"))], out var ribbon);
        Require(workspace.TryConnectNodes(workspace.CreateNode(new("RibbonPointList")), drawn, out _, targetPortId: RibbonRendererSchema.PointsPin(ribbon)), "The ribbon needs points.");
        GpuParticleEditorService.Apply(fluids, producer.Id, [new() { Action = "fluid-consumer-bind", GeneratedConsumer = new(ribbon, "assetPath") }], requireValid: true);
        var graph = workspace.CreateSnapshot();
        var rows = DrawLevelsTree.Build(graph);
        Require(rows.Single(row => row.Node.Id == producer.Id) is { Kind: DrawLevelsRowKind.Fluid, TiersOnly: true, Children.Count: 0 } row && !DrawLevels.CanStop(row.Node), "A fluid has a row, without Hide or Stop.");
        Rejected(() => { try { DrawLevelsEdits.SetMembership(graph, producer.Id, 0, new TierMembership(false, [0])); } catch (InvalidOperationException error) { throw new InvalidDataException(error.Message); } },
            "has no LOD", "A fluid in one LOD band");
        Require(FluidUse.Of(graph) is var shown && shown.Count == 1 && shown[ribbon].Single() == producer.Id, "The ribbon shows the fluid.");

        var plain = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        Require(!ScopeLevels(plain, null).TryGetProperty(DrawLevelsLowering.StopsProperty, out _) && !ScopeLevels(plain, null).TryGetProperty(DrawLevelsLowering.Property, out _), "A fluid that is on everywhere writes nothing.");
        var off = DrawLevelsEdits.SetFeatureLevelOn(DrawLevelsEdits.SetTierOn(graph, producer.Id, 0, false), producer.Id, 1, false);
        var render = ScopeLevels(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(off)), null);
        Require(render.GetProperty(DrawLevelsLowering.StopsProperty).GetRawText() == $"[{{\"kind\":\"gpu\",\"system\":\"{producer.Id:D}\",\"tiers\":1,\"offAt\":1}}]",
            "The package stops the fluid: " + render.GetProperty(DrawLevelsLowering.StopsProperty).GetRawText());
        Require(render.GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetRawText() == "[[false,true,true,true,true]]" &&
            render.GetProperty(DrawLevelsLowering.Property).GetProperty(DrawLevelsLowering.OffAtProperty).GetRawText() == "[1]", "The ribbon is off with its fluid: " + render.GetRawText());

        var judge = new RendererJudge(RendererJudge.For(EngineTargets.All)!.Renderers);
        string Missing(GraphSnapshot judged) => string.Join(' ', judge.In(judge.Inside(judged, RendererNeedsScope.Of(judged)).Missing).Select(renderer => renderer.Id));
        Require(Missing(graph) == Minimal && Missing(off) == "", $"The minimal renderer has no fluids, and the fluid is off there: '{Missing(graph)}' '{Missing(off)}'");
        Require(QualityFade.Of(off, 1).Contains(producer.Id) && !QualityFade.Of(off, 2).Contains(producer.Id), "The fluid fades at the quality where it is off.");

        var fluid = LocalFieldTestGraphs.Find(graph, producer.Id);
        // Through an Engine Material on the pin of the particle, beyond a Reroute.
        var root = RenderTargetTests.CpuSample(out var system, null);
        var card = DrawLevelsEdits.Entries(root, null).Single().Renderer;
        var material = root.Nodes.Single(node => node.Id != system.Id);
        var state = GpuParticleEditorService.ReadState(fluid) with { GeneratedConsumers = [new(material.Id, "texture0")] };
        Require(FluidUse.Of(root with { Nodes = [.. root.Nodes, GpuParticleEditorService.WithState(fluid, state)] })[card.Id].Single() == producer.Id, "The card shows the fluid of its material.");
    }

    private static void FeatureLevelPage()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(Document(out var debris, out var chunks));
        IReadOnlyList<int> Columns() => [.. graph.FeatureLevelColumns(graph.QualityLodRows()).Select(column => column.Level)];
        TargetRenderers.Current = [];
        Require(Columns().Count == 0, "No renderer is checked: no column.");
        TargetRenderers.Current = [new(Full), new("Unity/urp")];
        Require(Columns().Count == 0, "One level needs no column.");
        TargetRenderers.Current = [new(Full), new(Minimal), new(Reduced)];
        Require(Columns().SequenceEqual([1, 2, 3]), "A column for each level: " + string.Join(',', Columns()));

        var window = new Window { Width = 1400, Height = 900, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.StartAtRootOverview();
            Pump(window);
            window.GetLogicalDescendants().OfType<EffectOverviewView>().Single().GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "EditQualityLod")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            var view = window.GetLogicalDescendants().OfType<QualityLodView>().Single();
            CheckBox Check(Guid id, int level) => view.GetLogicalDescendants().OfType<CheckBox>().Single(box => box.Name == $"FeatureLevel_{id:N}_{level}");
            var heading = view.GetLogicalDescendants().OfType<TextBlock>().Single(block => block.Name == "FeatureLevel_1");
            Require(heading.Text == "Feature Level 1" && ToolTip.GetTip(heading) is string tip && tip.Contains("Godot Compatibility", StringComparison.Ordinal), "The heading names the renderers: " + ToolTip.GetTip(heading));
            Check(debris.Id, 1).IsChecked = false;
            Pump(window);
            Require(DrawLevels.OffAt(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!) == 1 && !Check(chunks.Id, 1).IsEnabled && Check(chunks.Id, 2).IsEnabled,
                "Unchecking a group stores the level and greys the rows below it there.");
            // The setting stays visible when no checked renderer has the level any more.
            TargetRenderers.Current = [new(Full)];
            Require(Columns().SequenceEqual([1]), "A level that a row is off at keeps its column.");
            Require(history.Undo() && Columns().Count == 0, "The check is one undo step.");
        }
        finally { window.Close(); }

        TargetRenderers.Current = [new(Full), new(Minimal)];
        var provider = new ActiveGraphProvider(graph);
        string Call(string action, string membership, int level)
        {
            var call = QualityLodMcpTools.QualityLod(provider, action, nodeId: debris.Id.ToString(), membership: membership, featureLevel: level);
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            return call.GetAwaiter().GetResult();
        }
        var answer = Call("featureLevel", "off", 1);
        Require(answer.Contains("\"offAtFeatureLevels\":[1]", StringComparison.Ordinal) && answer.Contains("{\"level\":1,\"renderers\":[\"Godot/compatibility\"]}", StringComparison.Ordinal), "MCP switches a row off and lists the levels: " + answer);
        answer = Call("featureLevel", "on", 1);
        Require(DrawLevels.OffAt(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!) == 0 && !answer.Contains("\"offAtFeatureLevels\":[1]", StringComparison.Ordinal), "MCP switches it on again: " + answer);
        var refused = false;
        try { Call("featureLevel", "off", 4); }
        catch (ModelContextProtocol.McpException error) { refused = error.Message.Contains("1 (minimal)", StringComparison.Ordinal); }
        Require(refused, "MCP refuses Feature Level 4.");
    }
}
