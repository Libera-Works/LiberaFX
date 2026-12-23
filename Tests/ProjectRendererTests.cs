using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #302 a project's own renderer (docs/design/project-renderers.md, sections 3 and 4): the node JSON field "renderer", what the
/// converter puts in the package for a CPU particle and a Direct Draw, and every error, each naming the card.
/// </summary>
public static class ProjectRendererTests
{
    private const string Owner = "tests";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    /// <summary>The card "Rings": a Decal Renderer's outputs, so both can stand in one place, and a parameter of each kind.</summary>
    private static JsonObject Definition(string kind, string typeId, string? renderer) => new()
    {
        ["schemaVersion"] = 1, ["typeId"] = typeId, ["namespace"] = "LiberaFxTests", ["kind"] = kind, ["name"] = kind, ["group"] = "Rendering",
        ["portType"] = "Float", ["portCategory"] = "Parameter", ["renderer"] = renderer, ["rendererTarget"] = "Cpu",
        ["rendererCards"] = JsonNode.Parse("""{ "cpuParticle": { "name": "Rings" }, "directDraw": { "name": "Direct Rings" } }"""),
        ["inputPorts"] = JsonNode.Parse("""[{ "id": "material", "name": "Material", "portType": "Material", "category": "Parameter" }]"""),
        ["outputPorts"] = new JsonArray(),
        ["parameters"] = JsonNode.Parse("""
            [{ "id": "sortMode", "name": "Sort mode", "type": "string", "defaultValue": "None" },
             { "id": "rings", "name": "Rings", "type": "int", "defaultValue": 3 },
             { "id": "tint", "name": "Tint", "type": "color", "defaultValue": [1, 0.5, 0.25, 1] },
             { "id": "filled", "name": "Filled", "type": "bool", "defaultValue": true },
             { "id": "label", "name": "Label", "type": "string", "defaultValue": "A" }]
            """),
        ["renderGraph"] = JsonNode.Parse("""
            { "outputs": [
              { "id": "position", "name": "Position", "portType": "FloatX3", "space": "Position", "default": { "particle": "position" } },
              { "id": "xAxis", "name": "X Axis", "portType": "FloatX3", "space": "Direction", "default": { "value": [1, 0, 0] } },
              { "id": "yAxis", "name": "Y Axis", "portType": "FloatX3", "space": "Direction", "default": { "value": [0, 1, 0] } },
              { "id": "zAxis", "name": "Z Axis", "portType": "FloatX3", "space": "Direction", "default": { "value": [0, 0, 1] } },
              { "id": "size", "name": "Size", "portType": "FloatX3", "space": "None", "default": { "value": [1, 0.5, 1] } },
              { "id": "color", "name": "Color", "portType": "Color", "space": "None", "default": { "particle": "color" } } ] }
            """)
    };

    /// <summary>Registers the card of the fixture (<see cref="ProjectRendererFixture"/>) from a file in <paramref name="folder"/>.</summary>
    internal static GraphNodeDefinition Load(string folder)
    {
        File.WriteAllText(Path.Combine(folder, "rings.json"), Definition("Rings", ProjectRendererFixture.TypeId, ProjectRendererFixture.Renderer).ToJsonString());
        var loaded = GraphNodeDefinition.LoadDirectory(folder, out var warnings);
        return warnings.Count == 0 ? loaded.Single() : throw new InvalidOperationException(string.Join("; ", warnings));
    }

    public static void Run()
    {
        var folder = Directory.CreateTempSubdirectory("liberafx-project-renderers-").FullName;
        try
        {
            var card = Load(folder);
            ProjectNodePacks.Use([], Owner);
            Packages(card);
            Values(Path.Combine(folder, "values"));
            Files(Path.Combine(folder, "files"));
            Errors(card, Path.Combine(folder, "errors"));
            Editor(card);
            OwnerStays(folder);
        }
        finally
        {
            ProjectNodePacks.Use([], null);
            Directory.Delete(folder, recursive: true);
        }
        Console.WriteLine("Project renderers: packages, values, files, errors, editor and owner passed.");
    }

    private static GraphNodeDefinition Load(string folder, JsonObject definition)
    {
        Directory.CreateDirectory(folder);
        foreach (var old in Directory.EnumerateFiles(folder)) File.Delete(old);
        File.WriteAllText(Path.Combine(folder, "card.json"), definition.ToJsonString());
        var loaded = GraphNodeDefinition.LoadDirectory(folder, out var warnings);
        Require(warnings.Count == 0, "The definition must load: " + string.Join("; ", warnings));
        return loaded.Single();
    }

    private static JsonObject Fresh(string? renderer = null, bool named = true)
    {
        var id = Guid.NewGuid();
        return Definition("Card" + id.ToString("N"), id.ToString("D"), named ? renderer ?? "tests.renderers.fx/Card" : null);
    }

    private static GraphSnapshot Effect(params GraphNodeSnapshot[] systems) => new GraphSnapshot(systems, []) { AutoDestroyWhenIdle = false }.Alike();

    private static JsonObject[] Draws(GraphSnapshot graph)
    {
        GraphValidator.ValidateDocument(graph);
        return [.. JsonNode.Parse(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration)!["cpuParticles"]!.AsArray().Select(item => item!.AsObject())];
    }

    private static GraphNodeSnapshot Card(GraphNodeSnapshot system) => system.ChildGraph!.Nodes.Single(node => DrawOrder.IsRenderer(node.Kind));

    private static GraphNodeSnapshot With(GraphNodeSnapshot system, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) => system with
    {
        ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? change(node) : node)] }
    };

    private static GraphNodeSnapshot Set(GraphNodeSnapshot system, string id, string type, object value) => With(system, card => card with
    {
        Parameters = [.. (card.Parameters ?? []).Where(item => item.Id != id), FinishFixtures.Parameter(id, type, value)]
    });

    private static void Packages(GraphNodeDefinition card)
    {
        var decal = ProjectRendererFixture.Draw("Rings", 0, 5, 1, null);
        var plain = Draws(Effect(decal)).Single();
        var rings = decal with { ChildGraph = ProjectRendererFixture.Replace(decal.ChildGraph!, card, "Distance") };
        var own = Draws(Effect(rings)).Single();
        Require((string)own["kind"]! == "project" && (string)own["renderer"]! == ProjectRendererFixture.Renderer &&
            (string)own["typeId"]! == ProjectRendererFixture.TypeId && (Guid)own["nodeId"]! == Card(rings).Id && (Guid)own["systemNodeId"]! == decal.Id, "The package names the renderer: " + own.ToJsonString());
        Require((string)own["sortMode"]! == "distance" && (uint)own["viewDependent"]! == (uint)ViewDependence.Sort, "The sort mode and its need of the camera are in the package.");
        Require(JsonNode.DeepEquals(own["values"], JsonNode.Parse("""
            [{ "id": "rings", "type": "int", "value": [3] }, { "id": "tint", "type": "float", "value": [1, 0.5, 0.25, 1] },
             { "id": "filled", "type": "bool", "value": [1] }, { "id": "label", "type": "string", "text": "A" }]
            """)), "The card's own parameters, and only those, are the values: " + own["values"]!.ToJsonString());
        // The ids of its nodes are the card's own, so the bytes are compared with the card's graph and not with the decal's.
        Require((string)own["renderGraph"]! == Convert.ToBase64String(RenderGraphCompilation.Compile(Card(rings)).Binary), "The package has the card's Render Graph.");
        foreach (var same in new[] { "drawMatrixRowNodeIds", "target", "bounds" })
            Require(JsonNode.DeepEquals(own[same], plain[same]), $"'{same}' is what a decal in its place has: {own[same]?.ToJsonString()} and {plain[same]?.ToJsonString()}");

        // Direct Draw: the same card, one point.
        var direct = FinishFixtures.Node(DirectDrawSchema.KindName);
        direct = direct with { ChildGraph = ProjectRendererFixture.Replace(DirectDrawSchema.CreateDecalChild(out _, out _), card, ParticleSort.None) };
        var point = Draws(Effect(direct)).Single();
        Require((string)point["kind"]! == "project" && !point.ContainsKey("sortMode") && !point.ContainsKey("viewDependent"), "A Direct Draw has the same draw: " + point.ToJsonString());

        // An Engine Material reaches the draw as it reaches a decal.
        var material = FinishFixtures.Node("EngineMaterial");
        GraphSnapshot Wired(GraphNodeSnapshot system, GraphNodeSnapshot source) => Effect(source, system) with
        {
            Connections = [new(source.Id, system.Id, RendererInputs.OuterPin(system.ChildGraph, Card(system).Id, RendererInputs.MaterialPort)!, "value")]
        };
        var (left, right) = (Draws(Wired(decal, material)).Single(), Draws(Wired(ProjectRendererFixture.Draw("Rings", 0, 5, 1, card), material)).Single());
        foreach (var same in new[] { "materials", "textures", "inputs" })
            Require(JsonNode.DeepEquals(left[same], right[same]), $"'{same}' of the Engine Material is what a decal has.");
        Refused(Wired(ProjectRendererFixture.Draw("Rings", 0, 1, 1, card), FinishFixtures.Node("ProceduralMaterial")), "Procedural Material");
    }

    private static void Refused(GraphSnapshot graph, params string[] parts)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error)
        {
            Require(parts.Prepend("cannot be converted").All(part => error.Message.Contains(part, StringComparison.Ordinal)), $"The error must say {string.Join(" and ", parts)}: {error.Message}");
            Require(NodeAvailability.TryGetNode(error, out var node, out _) && error.Message.Contains(node.ToString("D"), StringComparison.Ordinal), "The error points at the card: " + error.Message);
            return;
        }
        throw new InvalidOperationException($"This must not be converted: {string.Join(", ", parts)}.");
    }

    private static void Values(string folder)
    {
        var definition = Fresh();
        definition["parameters"] = JsonNode.Parse("""
            [{ "id": "speed", "name": "Speed", "type": "float", "defaultValue": 1.5 }, { "id": "uv", "name": "UV", "type": "vector2", "defaultValue": [1, 2] },
             { "id": "axis", "name": "Axis", "type": "vector3", "defaultValue": [0, 1, 0] }, { "id": "row", "name": "Row", "type": "vector4", "defaultValue": [1, 2, 3, 4] },
             { "id": "text", "name": "Text", "type": "string", "defaultValue": "" }, { "id": "secret", "name": "Secret", "type": "int", "defaultValue": -7, "hidden": true }]
            """);
        var system = ProjectRendererFixture.Draw("Values", 0, 1, 1, Load(folder, definition));
        var values = Draws(Effect(Set(system, "speed", "float", 4d)))[0]["values"]!;
        Require(JsonNode.DeepEquals(values, JsonNode.Parse("""
            [{ "id": "speed", "type": "float", "value": [4] }, { "id": "uv", "type": "float", "value": [1, 2] }, { "id": "axis", "type": "float", "value": [0, 1, 0] },
             { "id": "row", "type": "float", "value": [1, 2, 3, 4] }, { "id": "text", "type": "string", "text": "" }, { "id": "secret", "type": "int", "value": [-7] }]
            """)), "Every type of value, the card's own before the default: " + values.ToJsonString());
        // 1024 bytes, not characters: "あ" has three.
        Require(Draws(Effect(Set(system, "text", "string", new string('a', ProjectRenderers.MaximumTextBytes)))).Length == 1, "1024 bytes of text fit.");
        Refused(Effect(Set(system, "text", "string", new string('あ', 342))), "'text'", "1024 bytes");
        Refused(Effect(Set(system, "text", "string", "a\0b")), "'text'", "NUL");
        // Saved while the definition still had a string there.
        Refused(Effect(Set(system, "speed", "string", "fast")), "'speed'", "no float");
    }

    // The field itself: its form, and that a name belongs to one definition.
    private static void Files(string folder)
    {
        Directory.CreateDirectory(folder);
        IReadOnlyList<string> Loads(params JsonObject[] definitions)
        {
            foreach (var old in Directory.EnumerateFiles(folder)) File.Delete(old);
            for (var index = 0; index < definitions.Length; ++index) File.WriteAllText(Path.Combine(folder, $"{index}.json"), definitions[index].ToJsonString());
            var loaded = GraphNodeDefinition.LoadDirectory(folder, out var warnings);
            Require(loaded.Count + warnings.Count == definitions.Length, "Every file is loaded or refused.");
            return warnings;
        }
        foreach (var bad in new[] { "", "Rings", "tests.renderers/Rings", "tests.nodes.fx/Rings", "Tests.renderers.fx/Rings", "tests.renderers.fx/", "tests.renderers.fx/Ri ngs",
                     "tests.renderers.fx/Rings\n", "tests.renderers.fx/" + new string('R', 256) })
            Require(Loads(Fresh(bad)) is [var form] && form.Contains("renderer's name", StringComparison.Ordinal), $"'{bad}' is no renderer's name.");
        Require(Loads(Fresh("libera.renderers.fx/Rings")) is [var reserved] && reserved.Contains("LIBERA FX's own", StringComparison.Ordinal), "'libera' is reserved.");
        var node = Fresh();
        node["rendererTarget"] = null; node["renderGraph"] = null; node["rendererCards"] = null;
        node["outputPorts"] = JsonNode.Parse("""[{ "id": "value", "name": "Value", "portType": "Float" }]""");
        Require(Loads(node) is [var target] && target.Contains("rendererTarget", StringComparison.Ordinal), "Only a renderer names one.");
        var twins = Loads(Fresh("tests.renderers.fx/Twin"), Fresh("tests.renderers.fx/Twin"), Fresh("tests.renderers.fx/Other"));
        Require(twins is [var first, var second] && first.Contains("1.json", StringComparison.Ordinal) && second.Contains("0.json", StringComparison.Ordinal),
            "Two definitions with one name are both refused, each naming the other: " + string.Join("; ", twins));
        Require(Loads(Fresh(named: false)).Count == 0, "A card without the field still loads.");
    }

    private static void Errors(GraphNodeDefinition card, string folder)
    {
        void Wrong(Action<JsonObject> change, params string[] parts)
        {
            var definition = Fresh();
            change(definition);
            var loaded = Load(folder, definition);
            Refused(Effect(ProjectRendererFixture.Draw("Wrong", 0, 1, 1, loaded)), [loaded.QualifiedName, .. parts]);
            Require(ProjectRenderers.Problem(loaded, Owner) is { } problem && parts.All(part => problem.Contains(part, StringComparison.Ordinal)), "The card says the same.");
        }
        JsonNode Output(JsonObject definition) => definition["renderGraph"]!["outputs"]![0]!;
        Wrong(definition => definition["renderer"] = null, "has no \"renderer\"");
        Wrong(definition => definition["renderer"] = "other.renderers.fx/Card", "'other'", "owner is 'tests'");
        Wrong(definition => Output(definition)["id"] = "place", "'position'");
        Wrong(definition => Output(definition)["space"] = "Vector", "'position'");
        Wrong(definition => definition["renderGraph"]!["strip"] = true, "ribbon");
        Wrong(definition => definition["inputPorts"]!.AsArray().Add(JsonNode.Parse("""{ "id": "amount", "name": "Amount", "portType": "Float", "category": "Parameter" }""")), "'amount'", "Render Graph");
        Wrong(definition => definition["parameters"]!.AsArray().Add(JsonNode.Parse("""{ "id": "picture", "name": "Picture", "type": "texture", "defaultValue": "" }""")), "'picture'", "texture");
        Wrong(definition =>
        {
            for (var index = 0; index < 61; ++index) definition["parameters"]!.AsArray().Add(new JsonObject { ["id"] = "p" + index, ["name"] = "P", ["type"] = "float", ["defaultValue"] = 0 });
        }, "65 parameters", "64");

        var rings = ProjectRendererFixture.Draw("Rings", 0, 1, 1, card);
        ProjectNodePacks.Use([], null);
        Refused(Effect(rings), "\"owner\"", "project.lfxsettings");
        ProjectNodePacks.Use([], Owner);
        Refused(Effect(Set(rings, ParticleMaterialBindings.ParameterId, "string",
            JsonSerializer.Serialize(new[] { new ParticleMaterialBinding(Guid.NewGuid(), "Color", 0, "XYZW") }))), "outputs of the Render Graph");
    }

    private static void Editor(GraphNodeDefinition card)
    {
        Require(RendererCardContext.Offered([card], RendererCardContext.CpuParticle, item => item.Name).Count == 1 &&
            RendererCardContext.Offered([card], RendererCardContext.DirectDraw, item => item.Name).Count == 1, "+ Add Renderer offers the card.");
        GraphNodeViewModel Shown(GraphNodeSnapshot system)
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(Effect(system));
            Require(workspace.EnterGraph(workspace.Nodes.Single()), "The particle opens.");
            return workspace.Nodes.Single(item => DrawOrder.IsRenderer(item.Definition.Kind));
        }
        var sorted = Shown(ProjectRendererFixture.Draw("Rings", 0, 1, 1, card, "Distance"));
        Require(!sorted.HasDiagnostics && sorted.CardNote.Contains("drawing code", StringComparison.Ordinal), $"A card that reads the camera has the note: '{sorted.CardNote}' '{sorted.DiagnosticText}'.");
        Require(!Shown(ProjectRendererFixture.Draw("Rings", 0, 1, 1, card)).HasCardNote, "Another has none.");
        ProjectNodePacks.Use([], "other");
        var wrong = Shown(ProjectRendererFixture.Draw("Rings", 0, 1, 1, card));
        Require(wrong.HasDiagnostics && wrong.DiagnosticText.Contains("owner is 'other'", StringComparison.Ordinal), "The card says why it cannot be converted: " + wrong.DiagnosticText);
        ProjectNodePacks.Use([], Owner);
    }

    // While a card's name starts with the owner, the owner stays.
    private static void OwnerStays(string folder)
    {
        var profile = new TeamProfile(Guid.NewGuid(), "Tests", "", NodeDirectory: folder);
        Require(TeamProfilesService.OwnerUsers(profile, ProjectSettings.Empty with { Owner = Owner }).SequenceEqual([ProjectRendererFixture.Renderer]), "The renderer keeps the owner.");
        Require(TeamProfilesService.OwnerUsers(profile, ProjectSettings.Empty with { Owner = "other" }).Count == 0, "Another owner is not kept by it.");
    }
}
