using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #608: the questions the editor asks a Godot project about its identity, its assets and their parameters. The editor builds the
// requests here and they must be those of Fixtures/ResourceIdentity/godot-identity.json; it also reads the replies of that file. Godot's
// identity_protocol_smoke answers the same requests and must give the same replies.
internal static class GodotIdentityTests
{
    public static void Run()
    {
        var path = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "ResourceIdentity", "godot-identity.json");
        var written = JsonNode.Parse(File.ReadAllText(path))!;
        var requestId = written["requestId"]!.GetValue<string>();
        var project = new EngineProjectIdentity("Godot", Guid.Parse(written["projectId"]!.GetValue<string>()));
        var telemetry = new PreviewTelemetryStore();
        var assets = new PreviewAssetStore(telemetry);
        var peer = Guid.NewGuid();
        JsonNode step = written;
        telemetry.Connect(peer, 3, bytes =>
        {
            var request = JsonNode.Parse(bytes.AsSpan(CompiledPreviewProtocol.HeaderSize))!;
            var id = request["requestId"]!.GetValue<string>();
            request["requestId"] = requestId;
            Require(JsonNode.DeepEquals(request, step["request"]), $"{step["name"]}: the editor sends {request.ToJsonString()}");
            var reply = step["reply"]!.DeepClone();
            reply["requestId"] = id;
            Require(assets.Receive(peer, JsonSerializer.SerializeToUtf8Bytes(reply)), $"{step["name"]}: the editor refuses the reply.");
            return Task.CompletedTask;
        });
        Require(telemetry.Receive(peer, """{"type":"hello","engine":"Godot","role":"editor","version":1,"capabilities":["assets","resourceIdentity"]}"""u8.ToArray()),
            "The hello of Godot was refused.");
        foreach (var item in written["steps"]!.AsArray())
        {
            step = item!;
            var request = step["request"]!;
            var reply = step["reply"]!;
            string Text(string name) => reply[name]!.GetValue<string>();
            OpaqueBinding Binding(string name) => new(request[name]!["format"]!.GetValue<string>(), request[name]!["value"]!.GetValue<string>());
            if (request["type"]!.GetValue<string>() == "resource_identity_project")
            {
                var state = assets.EngineProjectAsync(peer, request["operation"]!.GetValue<string>()).GetAwaiter().GetResult();
                Require(state.ProjectState == Text("projectState") && state.Status == Text("status") &&
                    state.Project == (Text("projectState") == "Unregistered" ? null : project), $"{step["name"]}: the editor reads {state}");
            }
            else if (request["type"]!.GetValue<string>() == "resource_identity_schema")
            {
                var schema = assets.MaterialSchemaAsync(peer, project, Binding("resourceBinding")).GetAwaiter().GetResult();
                Require(schema.Select(entry => entry.Name + ":" + entry.Kind).SequenceEqual(["strength:scalar", "tint:vector", "picture:texture"]) &&
                    schema[0].Maximum?.GetDouble() == 2, "The editor does not read the parameters of the material.");
            }
            else
            {
                var probe = (request["parameterBinding"] is null ? assets.ProbeResourceAsync(peer, project, Binding("binding"))
                    : assets.ProbeParameterAsync(peer, project, Binding("resourceBinding"), Binding("parameterBinding"))).GetAwaiter().GetResult();
                Require(probe.Status.ToString() == Text("status") && (probe.ActualKind ?? "") == Text("actualKind"),
                    $"{step["name"]}: the editor reads {probe}");
            }
        }
        telemetry.Disconnect(peer);
        assets.Disconnect(peer);
        RegisteredParameter();
    }

    // A parameter that the editor registered for a Godot project reaches the effect under the name of the shader's uniform.
    private static void RegisteredParameter()
    {
        var project = new EngineProjectIdentity("Godot", Guid.NewGuid());
        Guid node = Guid.NewGuid(), material = Guid.NewGuid(), parameter = Guid.NewGuid();
        var document = new ResourceIdentityDocument(1,
            [new(material, "material", "Glass", [new(parameter, "scalar", "Strength", JsonSerializer.SerializeToElement(1d))])],
            [new(project, material, "material", new OpaqueBinding("godot.res-path.v1", "res://glass.tres"))],
            [new(project, material, parameter, "scalar", new OpaqueBinding("godot.shader-parameter.v1", """{"name":"strength","association":2,"index":-1}"""))],
            [new(node, "material:0", material)], [new(node, "pin", material, parameter)]);
        var context = new ResourceIdentityRenderContext(new ResourceIdentityResolver(document, project,
            new EnginePackageExport.StoredProbe(document, project)));
        Require(context.ResolveParameter(node, "pin", 0, "scalar") == ("strength", 2, -1), "A Godot shader parameter was not resolved.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
