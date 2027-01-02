using System.Text;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #97 engine resources (docs/design/engine-resources.md): target engines, per-engine assets recorded on picks,
// engines from definition files, Engine Texture wiring and one package per target engine.
public static class EngineResourceTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        TargetEngines();
        RootEditKeepsResources();
        RecordPerEngine();
        EngineDefinitionFiles();
        EngineCoordinateTests.Run();
        EngineTexture();
        PackagesPerEngine();
        ParameterOfItsMaterial();
        PickedMaterialParameterTests.Run();
        GodotIdentityTests.Run();
        Console.WriteLine("Engine resource tests passed.");
    }

    // #145: two materials both have a parameter bound as "_Tint", a Float on one and a Color on the other. The export's
    // recorded kinds must come from the material the parameter belongs to.
    private static void ParameterOfItsMaterial()
    {
        Guid materialA = Guid.NewGuid(), materialB = Guid.NewGuid(), tintA = Guid.NewGuid(), tintB = Guid.NewGuid();
        var tint = new OpaqueBinding("unreal.material-parameter", "_Tint");
        var document = new ResourceIdentityDocument(1,
            [
                new(materialA, "material", "A", [new(tintA, "scalar", "Tint", JsonSerializer.SerializeToElement(1d))]),
                new(materialB, "material", "B", [new(tintB, "vector", "Tint", JsonSerializer.SerializeToElement(new[] { 1d, 1d, 1d, 1d }))])
            ],
            [
                new(UnrealProject, materialA, "material", new OpaqueBinding("unreal.object-path", "/Game/A.A")),
                new(UnrealProject, materialB, "material", new OpaqueBinding("unreal.object-path", "/Game/B.B"))
            ],
            [new(UnrealProject, materialA, tintA, "scalar", tint), new(UnrealProject, materialB, tintB, "vector", tint)],
            [], []);
        var resolver = new ResourceIdentityResolver(document, UnrealProject, new EnginePackageExport.StoredProbe(document, UnrealProject));
        foreach (var (material, parameter, kind) in new[] { (materialA, tintA, "scalar"), (materialB, tintB, "vector") })
        {
            var resolution = resolver.ResolveParameter(material, parameter, kind);
            Require(resolution.Status == ResourceResolutionStatus.Resolved,
                $"The {kind} parameter took the kind of another material's same-named parameter: {resolution.Status} {resolution.Detail}");
        }
    }

    private static GraphWorkspaceViewModel Workspace(GraphSnapshot graph)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        return workspace;
    }

    private static void TargetEngines()
    {
        var workspace = Workspace(DirectDrawTests.Sample(out _, "model"));
        Require(workspace.TargetEngines.SequenceEqual(EngineTargets.All), "A new project does not target every engine.");
        Require(workspace.SetTargetEngine("Unity", false), "Turning Unity off was refused.");
        Require(workspace.TargetEngines.SequenceEqual(["Unreal", "Godot"]), "Unity is still a target.");
        Require(workspace.SetTargetEngine("Godot", false) && !workspace.SetTargetEngine("Unreal", false),
            "The last target engine could be turned off.");
        Require(workspace.TargetEngines.SequenceEqual(["Unreal"]), "Unreal is not the only target.");

        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
        saved.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult();
        Require(loaded.Graph.TargetEngines?.SequenceEqual(["Unreal"]) == true, "Target engines were not saved.");

        Require(workspace.History.Undo() && workspace.TargetEngines.SequenceEqual(["Unreal", "Godot"]), "Undo did not bring Godot back.");
        Require(workspace.History.Undo() && workspace.TargetEngines.SequenceEqual(EngineTargets.All), "Undo did not bring Unity back.");
        Require(workspace.History.Redo() && workspace.TargetEngines.SequenceEqual(["Unreal", "Godot"]), "Redo lost the change.");
        Require(EngineTargets.Normalize(["Godot", "Unreal", "Unity"]) is null, "Every engine should be stored as the default.");
    }

    private static readonly EngineProjectIdentity UnrealProject = new("Unreal", Guid.Parse("1e1e0000-0000-4000-8000-000000000001"));
    private static readonly EngineProjectIdentity GodotProject = new("Godot", Guid.Parse("1e1e0000-0000-4000-8000-000000000002"));

    private static void RootEditKeepsResources()
    {
        var graph = DirectDrawTests.Sample(out _, "model");
        var model = graph.Nodes.Single(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineModel");
        var workspace = Workspace(graph);
        workspace.SetResourceIdentityDocument(EngineResourceBindings.Record(null, model.Id, [], "assetPath", "model", "Rock",
            UnrealProject, new OpaqueBinding("unreal.object-path", "/Game/Rock.Rock")), "Record");
        var node = workspace.Nodes.Single(item => item.Id == model.Id);
        workspace.MoveNode(node, 500, 500);
        Require(workspace.ResourceIdentities?.Uses.Count == 1, "A node edit at the root dropped the resource identities.");
        Require(workspace.History.Undo() && workspace.ResourceIdentities?.Uses.Count == 1, "Undo of a node edit dropped them.");
    }

    private static void RecordPerEngine()
    {
        var node = Guid.NewGuid();
        var document = EngineResourceBindings.Record(null, node, [], "mesh", "model", "Rock", UnrealProject,
            new OpaqueBinding("unreal.object-path", "/Game/Rock.Rock"));
        document = EngineResourceBindings.Record(document, node, [], "mesh", "model", "Rock", GodotProject,
            new OpaqueBinding("godot.res-path.v1", "res://rock.glb"));
        document = EngineResourceBindings.Record(document, node, [], "mesh", "model", "Rock", UnrealProject,
            new OpaqueBinding("unreal.object-path", "/Game/Boulder.Boulder"));
        Require(document.Resources.Count == 1 && document.Uses.Count == 1, "Picks for two engines made two resources.");
        var assigned = EngineResourceBindings.For(document, node, [], "mesh");
        Require(assigned.Count == 2 && assigned.Single(item => item.Engine == "Unreal").Value == "/Game/Boulder.Boulder" &&
            assigned.Single(item => item.Engine == "Godot").Value == "res://rock.glb", "Per-engine assets are wrong.");

        var unity = new EngineAsset("Assets/Rock.fbx", "Rock", "model", "Unity");
        var refused = false;
        try { EngineResourceBindings.BindingFor(unity); }
        catch (InvalidDataException) { refused = true; }
        Require(refused, "A Unity asset without its engine reference was accepted.");
        var binding = EngineResourceBindings.BindingFor(unity with
        {
            ResourceBinding = new OpaqueBinding("unity.asset-guid-local-id.v1", "0123456789abcdef0123456789abcdef:4300000")
        });
        Require(binding.Value.StartsWith("0123", StringComparison.Ordinal), "The Unity reference was not used.");
        Require(EngineResourceBindings.BindingFor(new EngineAsset("res://rock.glb", "Rock", "model", "Godot")).Format ==
            "godot.res-path.v1", "Godot paths do not use the Godot format.");
    }

    private static void EngineDefinitionFiles()
    {
        var root = Path.Combine(Path.GetTempPath(), "liberafx-engines-" + Guid.NewGuid().ToString("N"));
        var previous = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
        Directory.CreateDirectory(Path.Combine(root, "LiberaFx", "Engines"));
        try
        {
            File.WriteAllText(Path.Combine(root, "LiberaFx", "Engines", "re.json"),
                """{ "id": "ReEngine", "displayName": "RE ENGINE", "fileSuffix": "re", "bindingFormat": "re.path.v1", "pathPrefix": "natives/", "coordinates": { "axes": [1, 3, -2], "unitsPerMetre": 100 }, "renderers": [ { "id": "main", "name": "Main", "engineName": "main", "featureLevel": 3 } ], "preview": { "capability": "rePackagePreview", "framing": "packageWithBindings", "signalControl": "re_preview_signals" } }""");
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", root);
            EngineTargets.Reset();
            Require(EngineTargets.All.SequenceEqual(["Unreal", "Unity", "Godot", "ReEngine"]), "The engine file was not loaded.");
            var re = EngineTargets.Require("ReEngine");
            Require(EngineResourceBindings.BindingFor(new EngineAsset("natives/fx/rock.mesh", "Rock", "model", "ReEngine")).Format ==
                "re.path.v1", "The added engine's binding format is not used.");
            Require(EnginePackageExport.FileName("Fire", re) == "Fire.re.lfxp", "The added engine's file name is wrong.");
            // #204: the definition alone gives the editor the engine's space.
            Require(re.Coordinates is { Up: "+Z", RightHanded: false, UnitsPerMetre: 100 },
                "The added engine's coordinates were not read from its definition.");
            // #139: package preview comes from the definition; the editor names no engine.
            Require(EngineTargets.FindPreview(capability => capability == "rePackagePreview") == re &&
                EngineTargets.FindPreview(capability => capability == "unityPackagePreview")?.Id == "Unity" &&
                EngineTargets.FindPreview(_ => false) is null, "Package preview is not found by its capability.");
            var node = Guid.NewGuid().ToString("D");
            foreach (var control in new[] { "re_preview_signals", "unity_preview_signals" })
                _ = LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(System.Text.Encoding.UTF8.GetBytes(
                    $$"""{"type":"{{control}}","sequence":"2","timeSeconds":0,"baseSequence":"0","requests":[{"sequence":"1","nodeId":"{{node}}"}]}"""));
            var unknown = false;
            try
            {
                _ = LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(
                    System.Text.Encoding.UTF8.GetBytes("""{"type":"nobody_preview_signals","requests":[]}"""));
            }
            catch (ArgumentException) { unknown = true; }
            Require(unknown, "A signal control no engine declares was accepted.");
            Require(EnginePackageExport.BaseName("Fire.re.lfxp") == "Fire" && EnginePackageExport.BaseName("Fire.lfxp") == "Fire",
                "Engine suffixes are not removed from chosen names.");

            File.WriteAllText(Path.Combine(root, "LiberaFx", "Engines", "twin.json"),
                """{ "id": "Twin", "displayName": "Twin", "fileSuffix": "unity", "bindingFormat": "twin.v1", "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": 1 }, "renderers": [ { "id": "main", "name": "Main", "engineName": "main", "featureLevel": 3 } ] }""");
            EngineTargets.Reset();
            var rejected = false;
            try { _ = EngineTargets.All; }
            catch (InvalidDataException) { rejected = true; }
            Require(rejected, "An engine repeating a file suffix was accepted.");
        }
        finally
        {
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", previous);
            EngineTargets.Reset();
            try { Directory.Delete(root, true); } catch (IOException) { }
        }
    }

    private static void EngineTexture()
    {
        var textureDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == EngineTextureWiring.Kind);
        var targetDefinition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.Float);
        var texture = new GraphNodeSnapshot(Guid.NewGuid(), textureDefinition.Kind, "Smoke", 0, 0, textureDefinition.PortType,
            textureDefinition.PortCategory, Parameters: [new("assetPath", "string", JsonSerializer.SerializeToElement("/Game/Smoke.Smoke"))]);
        var target = new GraphNodeSnapshot(Guid.NewGuid(), targetDefinition.Kind, "Material", 200, 0, targetDefinition.PortType,
            targetDefinition.PortCategory);
        var document = EngineResourceBindings.Record(null, texture.Id, [], "assetPath", "texture", "Smoke", UnrealProject,
            new OpaqueBinding("unreal.object-path", "/Game/Smoke.Smoke"));
        var graph = new GraphSnapshot([texture, target], [new(texture.Id, target.Id, "baseTexture", "value")]) { ResourceIdentities = document };
        var wired = EngineTextureWiring.Apply(graph);
        Require(wired.Nodes.Count == 1 && wired.Connections.Count == 0, "The Engine Texture node or its wire remained.");
        Require(wired.Nodes[0].Parameters?.Single(item => item.Id == "baseTexture").Value.GetString() == "/Game/Smoke.Smoke",
            "The texture parameter did not take the texture.");
        var use = wired.ResourceIdentities!.Uses.Single();
        Require(use.NodeId == target.Id && use.Location == "texture:baseTexture" && use.ResourceId == document.Uses[0].ResourceId,
            "The texture's per-engine assets did not move to texture:baseTexture.");
        // #647: on a texture pin of a Procedural Material the node stays with its assets, and the package has the path of its engine.
        var parts = DirectDrawAuthoring.Sprite("Spark", "/Game/Spark.Spark", "additive", DirectDrawAuthoring.Grid(64, 64, 2, 2, 8), 0, 0);
        var assets = EngineResourceBindings.Record(null, parts.Texture!.Id, [], "assetPath", "texture", "Spark", UnrealProject, new OpaqueBinding("unreal.object-path", "/Game/Spark.Spark"));
        assets = EngineResourceBindings.Record(assets, parts.Texture.Id, [], "assetPath", "texture", "Spark", GodotProject, new OpaqueBinding("godot.res-path.v1", "res://spark.png"));
        var sprite = new GraphSnapshot(parts.Nodes, parts.Connections) { ResourceIdentities = assets, TargetEngines = ["Unreal", "Godot"] };
        Require(EngineTextureWiring.Apply(sprite).Nodes.Count == 3, "An Engine Texture left the pin of a Procedural Material.");
        var packages = EnginePackageExport.Compile(sprite, "Spark");
        foreach (var (package, path) in new[] { (packages[0], "/Game/Spark.Spark"), (packages[1], "res://spark.png") })
        {
            using var json = JsonDocument.Parse(SpawnableGroupPackageBinary.Deserialize(package.Bytes).RootRenderConfiguration);
            var resources = json.RootElement.GetProperty("proceduralResources").EnumerateArray().ToArray();
            var picture = resources.Single(item => item.GetProperty("kind").GetString() == "EngineTexture");
            Require(picture.GetProperty("path").GetString() == path && resources.Single(item => item.GetProperty("kind").GetString() == "ProceduralMaterial")
                .GetProperty("textures")[0].GetProperty("producerNodeId").GetString() == picture.GetProperty("nodeId").GetString(), $"{package.FileName} has not its picture on the material.");
        }
        Refused(EngineTextureWiring.Apply(sprite with { ResourceIdentities = null, TargetEngines = null, Nodes = [parts.Texture with { Parameters = null }, parts.Source, parts.Draw] }),
            "The Engine Texture 'Sprite texture' has no texture, and a Procedural Material reads it.");
        // #423: what the card says of the edge and of a normal map is in the program of the material, beside the slot.
        byte[] Program(params (string Id, string Value)[] choices)
        {
            var chosen = parts.Texture with { Parameters = [new("assetPath", "string", JsonSerializer.SerializeToElement("/Game/Spark.Spark")), .. choices.Select(choice => new NodeParameterSnapshot(choice.Id, "string", JsonSerializer.SerializeToElement(choice.Value)))] };
            var package = SpawnableGroupPackage.Compile(new GraphSnapshot([.. parts.Nodes.Select(node => node.Id == chosen.Id ? chosen : node)], parts.Connections));
            using var json = JsonDocument.Parse(package.RootRenderConfiguration);
            return json.RootElement.GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("kind").GetString() == "ProceduralMaterial").GetProperty("definition").GetProperty("base64").GetBytesFromBase64();
        }
        static bool Has(byte[] program, float reading) => program.AsSpan().IndexOf(System.Runtime.InteropServices.MemoryMarshal.AsBytes<float>([0, reading, 0, 0])) >= 0;
        var plain = Program();
        Require(Program((EngineTextureWiring.Edge, "repeat"), (EngineTextureWiring.ReadAs, "color")).SequenceEqual(plain), "The choices of a new card change the program.");
        foreach (var (reading, choices) in new (float, (string, string)[])[] { (1, [(EngineTextureWiring.Edge, EngineTextureWiring.Stop)]), (2, [(EngineTextureWiring.ReadAs, EngineTextureWiring.NormalMap)]),
                     (7, [(EngineTextureWiring.Edge, EngineTextureWiring.Stop), (EngineTextureWiring.ReadAs, EngineTextureWiring.NormalMapGreenUp)]) })
            Require(Has(Program(choices), reading) && !Has(plain, reading), $"The program does not read its picture as {reading}.");
        try
        {
            EngineTextureWiring.Apply(graph with { Nodes = [texture with { Parameters = [.. texture.Parameters!, new(EngineTextureWiring.Edge, "string", JsonSerializer.SerializeToElement(EngineTextureWiring.Stop))] }, target] });
            throw new InvalidOperationException("An engine's own material took a picture that stops at its edge.");
        }
        catch (InvalidDataException exception) when (exception.Message.StartsWith("The Engine Texture 'Smoke' stops at its edge", StringComparison.Ordinal)) { }
        var old = new EngineMaterial(0, "builtin:default-sprite-alpha", "Sprite", []);
        try { RenderNodeSchema.EncodeMaterials([old]); throw new InvalidOperationException("The old built-in sprite material was accepted."); }
        catch (InvalidDataException exception) when (exception.Message.Contains("choose Apply in the Sprite editor", StringComparison.Ordinal)) { }

        static void Refused(GraphSnapshot graph, string text)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException exception) when (exception.Message.StartsWith(text, StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException("No error: " + text);
        }
    }

    private static void PackagesPerEngine()
    {
        var graph = DirectDrawTests.Sample(out _, "model");
        var model = graph.Nodes.Single(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineModel");
        var document = EngineResourceBindings.Record(null, model.Id, [], "assetPath", "model", "Rock", UnrealProject,
            new OpaqueBinding("unreal.object-path", "/Game/Rock.Rock"));
        document = EngineResourceBindings.Record(document, model.Id, [], "assetPath", "model", "Rock", GodotProject,
            new OpaqueBinding("godot.res-path.v1", "res://rock.glb"));
        var project = graph with { ResourceIdentities = document, TargetEngines = ["Unreal", "Godot"] };
        var packages = EnginePackageExport.Compile(project, "Rock");
        Require(packages.Select(item => item.FileName).SequenceEqual(["Rock.unreal.lfxp", "Rock.godot.lfxp"]), "Package names are wrong.");
        foreach (var (package, expected, other) in new[]
                 {
                     (packages[0], "/Game/Rock.Rock", "res://rock.glb"), (packages[1], "res://rock.glb", "/Game/Rock.Rock")
                 })
        {
            var decoded = SpawnableGroupPackageBinary.Deserialize(package.Bytes);
            Require(decoded.TargetEngine == package.Engine.Id, $"{package.FileName} does not name {package.Engine.Id}.");
            var text = Encoding.UTF8.GetString(package.Bytes);
            Require(text.Contains(expected, StringComparison.Ordinal) && !text.Contains(other, StringComparison.Ordinal),
                $"{package.FileName} does not carry only its engine's asset.");
        }

        var missing = false;
        try { EnginePackageExport.Compile(project with { TargetEngines = null }, "Rock"); }
        catch (InvalidDataException exception) { missing = exception.Message.StartsWith("Unity", StringComparison.Ordinal); }
        Require(missing, "An engine with no assets set was exported without an error naming it.");

        var plain = EnginePackageExport.Compile(DirectDrawTests.Sample(out _) with { TargetEngines = ["Godot"] }, "Plain");
        Require(plain.Single().FileName == "Plain.godot.lfxp" &&
            SpawnableGroupPackageBinary.Deserialize(plain[0].Bytes).TargetEngine == "Godot", "A project without resources lost its engine.");

        // Live preview: an engine's recorded asset, or the graph value while nothing is recorded for that engine.
        var unrealOnly = graph with
        {
            ResourceIdentities = EngineResourceBindings.Record(null, model.Id, [], "assetPath", "model", "Rock", UnrealProject,
                new OpaqueBinding("unreal.object-path", "/Game/Rock.Rock"))
        };
        Require(EnginePackageExport.PreviewContext(unrealOnly, "Unreal", null)
                .ResolvePath(model.Id, "assetPath", "model", DirectDrawTests.Cube) == "/Game/Rock.Rock",
            "The Unreal preview did not use the Unreal asset.");
        Require(EnginePackageExport.PreviewContext(unrealOnly, "Godot", null)
                .ResolvePath(model.Id, "assetPath", "model", DirectDrawTests.Cube) == DirectDrawTests.Cube,
            "The Godot preview did not keep the graph value while no Godot asset is set.");
    }
}
