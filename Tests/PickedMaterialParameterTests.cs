using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #608: a material with parameters that is picked while the engine's project is Ready is recorded for that project. The effect must
// then compile as it does without the record, in the preview and in the export: a parameter that nobody registered keeps the name of
// the material. A registered parameter that is wrong is an error in both.
internal static class PickedMaterialParameterTests
{
    private static readonly (string Engine, string Mesh, string Material, string Other, string Format)[] Engines =
    [
        ("Unreal", "/Game/Rock.Rock", "/Game/Glow.Glow", "/Game/Other.Other", "unreal.material-parameter.v1"),
        ("Unity", "Assets/Rock.fbx", "Assets/Glow.mat", "Assets/Other.mat", "unity.shader-property.v1"),
        ("Godot", "res://rock.tres", "res://glow.tres", "res://other.tres", "godot.shader-parameter.v1")
    ];

    // The engines whose registered parameters a package can carry.
    private static readonly string[] Registers = ["Unreal", "Unity"];

    public static void Run()
    {
        foreach (var item in Engines)
        {
            var project = new EngineProjectIdentity(item.Engine, Guid.NewGuid());
            var unpicked = Picked(item, null);
            var picked = Picked(item, project);
            Require(unpicked.ResourceIdentities is null && picked.ResourceIdentities is { Uses.Count: 2, ParameterUses.Count: 0 },
                $"{item.Engine}: the picks of the test are not recorded as expected.");
            string[] authored = ["scalar:strength", "texture:picture", "vector:tint"];
            Require(Names(SpawnableGroupPackage.Compile(unpicked)).SequenceEqual(authored), $"{item.Engine}: the authored names changed.");
            foreach (var (path, compile) in Paths(item.Engine, project))
                Require(Names(compile(picked)).SequenceEqual(authored), $"{item.Engine}, {path}: a picked material changed the names of its parameters.");

            var locator = JsonSerializer.Serialize(new { name = "registered", association = 2, index = -1 });
            var right = Registered(picked, project, new(item.Format, locator));
            if (Registers.Contains(item.Engine))
                foreach (var (path, compile) in Paths(item.Engine, project))
                    // Unity gets the LIBERA name; its binding asset has the property.
                    Require(Names(compile(right)).Contains(item.Engine == "Unity" ? "scalar:Glow strength" : "scalar:registered"),
                        $"{item.Engine}, {path}: the registered parameter was not used.");

            var document = right.ResourceIdentities!;
            var other = new ResourceDefinition(Guid.NewGuid(), "material", "Other", [document.Resources.Single(entry => entry.Kind == "material").Parameters![0]]);
            foreach (var (wrong, identities) in new (string, ResourceIdentityDocument)[]
                     {
                         ("no binding", document with { ParameterBindings = [] }),
                         ("another kind", document with { ParameterBindings = [document.ParameterBindings[0] with { Kind = "vector" }] }),
                         ("another format", document with { ParameterBindings = [document.ParameterBindings[0] with { Binding = new("other.v1", locator) }] }),
                         ("another material", document with
                         {
                             Resources = [.. document.Resources, other],
                             ResourceBindings = [.. document.ResourceBindings, new(project, other.Id, "material", Reference(item.Engine, item.Other))],
                             ParameterBindings = [document.ParameterBindings[0] with { ResourceId = other.Id }],
                             ParameterUses = [document.ParameterUses[0] with { ResourceId = other.Id }]
                         })
                     })
                foreach (var (path, compile) in Paths(item.Engine, project))
                {
                    var refused = false;
                    try { compile(right with { ResourceIdentities = identities }); }
                    catch (InvalidDataException) { refused = true; }
                    Require(refused, $"{item.Engine}, {path}: a registered parameter with {wrong} was accepted.");
                }

            // An engine that has nothing recorded keeps the graph's own values.
            var elsewhere = Engines.First(entry => entry.Engine != item.Engine).Engine;
            Require(Names(Preview(right, elsewhere, null)).SequenceEqual(authored), $"{elsewhere}: the {item.Engine} parameter was used.");
            CompleteExport(picked, project);
        }
    }

    // The export with a snapshot promises every binding, so it names what is missing and where to register it.
    private static void CompleteExport(GraphSnapshot graph, EngineProjectIdentity project)
    {
        var document = graph.ResourceIdentities!;
        var probe = new ResourceIdentitySnapshotProbe(new(1, project, true,
            document.ResourceBindings.Select(item => new ResourceSnapshotEntry(item.Binding, ResourceResolutionStatus.Resolved, item.Kind)).ToArray(), []));
        var message = "";
        try { ResourceIdentityExport.CreateManifest(graph with { ResourceIdentities = null }, document, project, probe); }
        catch (InvalidDataException exception) { message = exception.Message; }
        var node = graph.Nodes.Single(item => GraphNodeDefinition.Find(item.Kind)?.TypeName == "EngineModel").Name;
        Require(new[] { "'Glow'", $"'{node}'", project.Engine, "Resource identity" }.All(message.Contains) &&
            (message.Contains("'strength'") || message.Contains("'picture'") || message.Contains("'tint'")),
            $"{project.Engine}: the complete export does not say what to register: {message}");
    }

    private static (string, Func<GraphSnapshot, SpawnableGroupPackage>)[] Paths(string engine, EngineProjectIdentity project) =>
        [("preview", graph => Preview(graph, engine, project)), ("export", graph => EnginePackageExport.BuildFor(graph, EngineTargets.Require(engine), project))];

    private static SpawnableGroupPackage Preview(GraphSnapshot graph, string engine, EngineProjectIdentity? project) =>
        SpawnableGroupPackage.Compile(graph, resourceContext: EnginePackageExport.PreviewContext(graph, engine, project));

    // An Engine Model whose model and material are picked as in the Content window.
    private static GraphSnapshot Picked((string Engine, string Mesh, string Material, string Other, string Format) item, EngineProjectIdentity? project)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(DirectDrawTests.Sample(out _, "model"));
        GraphNodeViewModel Model() => workspace.Nodes.Single(node => node.Definition.TypeName == "EngineModel");
        EngineMaterial[] slots = [new(0, item.Material, "Glow", [new("strength", "scalar", JsonSerializer.SerializeToElement(1d)),
            new("tint", "vector", JsonSerializer.SerializeToElement(new[] { 1d, 1d, 1d, 1d })), new("picture", "texture", JsonSerializer.SerializeToElement(""))])];
        ResourceAssignment.Assign(workspace, Model(), new EngineAsset(item.Mesh, "Rock", "model", item.Engine, Materials: slots,
            ResourceBinding: Reference(item.Engine, item.Mesh)), ResourceAssignment.TargetForParameter(Model(), "assetPath")!, project);
        var material = new EngineAsset(item.Material, "Glow", "material", item.Engine, Materials: slots, ResourceBinding: Reference(item.Engine, item.Material));
        ResourceAssignment.Assign(workspace, Model(), material, ResourceAssignment.Targets(Model(), material).Single(), project);
        return workspace.CreateSnapshot();
    }

    private static GraphSnapshot Registered(GraphSnapshot graph, EngineProjectIdentity project, OpaqueBinding binding)
    {
        var document = graph.ResourceIdentities!;
        var node = graph.Nodes.Single(item => GraphNodeDefinition.Find(item.Kind)?.TypeName == "EngineModel");
        var pin = RenderNodeSchema.Read(GraphNodeDefinition.Find(node.Kind)!, node.Parameters).Single(item => item.Name == "strength").Id;
        var material = document.Resources.Single(item => item.Kind == "material");
        var parameter = new MaterialParameterDefinition(Guid.NewGuid(), "scalar", "Glow strength", JsonSerializer.SerializeToElement(1d));
        return graph with
        {
            ResourceIdentities = document with
            {
                Resources = document.Resources.Select(item => item == material ? item with { Parameters = [parameter] } : item).ToArray(),
                ParameterBindings = [new(project, material.Id, parameter.Id, "scalar", binding)],
                ParameterUses = [new(node.Id, pin, material.Id, parameter.Id)]
            }
        };
    }

    private static OpaqueBinding Reference(string engine, string path) => engine switch
    {
        "Unity" => new("unity.asset-guid-local-id.v1", new Guid(System.Security.Cryptography.MD5.HashData(System.Text.Encoding.UTF8.GetBytes(path))).ToString("D") + ":2100000"),
        "Unreal" => new("unreal.object-path", path),
        _ => new("godot.res-path.v1", path)
    };

    private static string[] Names(SpawnableGroupPackage package)
    {
        using var rendered = JsonDocument.Parse(package.RootRenderConfiguration);
        var model = rendered.RootElement.GetProperty("cpuParticles")[0].GetProperty("model");
        return model.GetProperty("inputs").EnumerateArray().Select(item => item.GetProperty("materialParameter"))
            .Where(item => item.ValueKind == JsonValueKind.Object).Select(item => item.GetProperty("kind").GetString() + ":" + item.GetProperty("name").GetString())
            .Concat(model.GetProperty("textures").EnumerateArray().Select(item => "texture:" + item.GetProperty("name").GetString()))
            .Order(StringComparer.Ordinal).ToArray();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
