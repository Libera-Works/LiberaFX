using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

// Runs the converter program (TestEnvironment.ConverterExecutable).
internal static class ResourceIdentityConverterTests
{
    public static void Run()
    {
        var executable = TestEnvironment.ConverterExecutable();
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-resource-converter-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            var input = Path.Combine(directory, "input.lfxproj");
            var output = Path.Combine(directory, "output.lfxrm");
            var mapPath = Path.Combine(directory, "mapping.json");
            var snapshotPath = Path.Combine(directory, "snapshot.json");
            var target = new EngineProjectIdentity("Unreal", Guid.NewGuid());
            var other = new EngineProjectIdentity("Unreal", Guid.NewGuid());
            var resourceId = Guid.NewGuid();
            var nodeId = Guid.NewGuid();
            var binding = new OpaqueBinding("unreal.object-path", "/Game/Mesh/Mesh.Mesh");
            var drawId = Guid.NewGuid();
            var drawChild = DirectDrawSchema.CreateModelChild(out var modelPin, out _);
            var stateId = Guid.NewGuid();
            List<LiberaFxProjectNode> nodes =
                [new(nodeId, "Model", DrawJson.EngineModelKind.Value, 0, 0, Parameters:
                    [
                        new("assetPath", "string", JsonSerializer.SerializeToElement("/Game/Old/Old.Old")),
                        new(ResourceIdentityExport.EmbeddedParameterId, ResourceIdentityExport.EmbeddedParameterType,
                            JsonSerializer.SerializeToElement(new EmbeddedResourceIdentities(1, [new("assetPath", resourceId)], [])))
                    ]),
                    new(Guid.NewGuid(), "Value", "Float", 100, 0),
                    new(drawId, "Draw", DirectDrawSchema.KindName, 400, 0, ChildGraph: drawChild)];
            // Every project file has a history whose current state is the saved graph.
            var state = new GraphSnapshot(nodes.Select(node =>
            {
                var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == node.Kind);
                return new GraphNodeSnapshot(node.Id, definition.Kind, node.Name, node.X, node.Y, definition.PortType,
                    definition.PortCategory, ChildGraph: node.ChildGraph, Parameters: node.Parameters);
            }).ToArray(), [new(nodeId, drawId, modelPin, "value")]);
            var project = new LiberaFxProjectDocument
            {
                FormatVersion = 1,
                Nodes = nodes,
                Connections = [new(nodeId, drawId, modelPin, "value")],
                History = new(stateId, stateId, Guid.NewGuid(), 1, [new(stateId, null, null, "Start", "Main", false, state)])
            };
            File.WriteAllBytes(input, JsonSerializer.SerializeToUtf8Bytes(project));
            var inputBefore = File.ReadAllBytes(input);
            var map = new ResourceIdentityDocument(1, [new(resourceId, "model", "Mesh")],
                [new(target, resourceId, "model", binding)], [],
                [new(nodeId, "assetPath", resourceId)], []);
            using (var stream = File.Create(mapPath)) ResourceIdentityStore.Write(stream, map);
            var snapshot = new ResourceBindingSnapshot(1, target, true,
                [new(binding, ResourceResolutionStatus.Resolved, "model")], []);
            var options = new JsonSerializerOptions(JsonSerializerDefaults.Web)
            {
                Converters = { new JsonStringEnumConverter() }
            };
            File.WriteAllBytes(snapshotPath, JsonSerializer.SerializeToUtf8Bytes(snapshot, options));
            string[] Arguments(string destination, EngineProjectIdentity projectIdentity) =>
            [
                "convert", input, destination, "--resource-map", mapPath, "--binding-snapshot", snapshotPath,
                "--target-engine", projectIdentity.Engine, "--target-project", projectIdentity.ProjectId.ToString("D")
            ];
            Require(Invoke(executable, directory, Arguments(output, target)) == 0, "Mapped converter export failed.");
            using var result = JsonDocument.Parse(File.ReadAllBytes(output));
            Require(result.RootElement.GetProperty("uses")[0].GetProperty("resourceId").GetGuid() == resourceId &&
                result.RootElement.GetProperty("renderConfiguration").GetProperty("cpuParticles")[0].GetProperty("model").GetProperty("assetPath").GetString() == binding.Value,
                "Converter output lost identity or resolved binding.");
            Require(inputBefore.SequenceEqual(File.ReadAllBytes(input)), "Converter rewrote its source project.");
            var rejected = Path.Combine(directory, "rejected.lfxrm");
            Require(Invoke(executable, directory, Arguments(rejected, other)) != 0 && !File.Exists(rejected),
                "Converter reused another project's mapping.");
            var package = Path.Combine(directory, "rejected.lfxp");
            Require(Invoke(executable, directory, Arguments(package, target)) != 0 && !File.Exists(package),
                "Converter silently bypassed mapping for a package.");
            var unsupported = Path.Combine(directory, "rejected.bin");
            Require(Invoke(executable, directory, ["convert", input, unsupported]) != 0 && !File.Exists(unsupported),
                "Converter silently discarded embedded portable identities.");
        }
        finally { Directory.Delete(directory, recursive: true); }
    }

    private static string lastError = "";   // what the last converter run wrote to stderr

    private static int Invoke(string executable, string directory, IEnumerable<string> arguments)
    {
        var start = new ProcessStartInfo(executable) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true };
        start.Environment["LIBERAFX_DATA_ROOT"] = Path.Combine(directory, "data");
        foreach (var argument in arguments) start.ArgumentList.Add(argument);
        using var process = Process.Start(start) ?? throw new InvalidOperationException("Could not start converter.");
        var error = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(30000))
        {
            process.Kill(entireProcessTree: true);
            process.WaitForExit();
            throw new InvalidOperationException("Converter timed out.");
        }
        lastError = error.GetAwaiter().GetResult();
        return process.ExitCode;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException($"{message} Converter: {lastError}");
    }
}
