using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

/// <summary>#455: projects of an older preview that have what the Fields of a fluid replaced (docs/design/past-assets.md, "Fluids read by
/// name"). A project that never used it opens; one that did names the node and says what to do.</summary>
internal static class PastFluidFormTests
{
    internal static void Run()
    {
        var particles = Project("GpuFluidVelocity", out var particle);
        // Every declared texture was saved with "flowMap": null.
        Resources(particle).Add(Resource("Texture2D", null));
        var opened = LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(Read(particles).Nodes.Single(node => node.Kind.Value == "GpuParticle"));
        Require(opened.Program.Resources.Single().Id == "Old", "A texture that was saved with an empty flowMap is read.");
        Require(!JsonSerializer.Serialize(opened, LiberaFx.Services.Gpu.GpuParticleEditorService.Json).Contains("\"flowMap\"", StringComparison.Ordinal), "It is not written again.");

        Resources(particle).Clear();
        Resources(particle).Add(Resource("FlowMap2D", new JsonObject { ["axisU"] = "X" }));
        Refused(particles, "GPU Particle \"Particles following fluid\"", "Flow Map 'Old'", "Flow Map Field", "World Field");

        particles = Project("GpuFluidVelocity", out particle);
        Program(particle)["fields"] = new JsonArray(new JsonObject { ["name"] = "velocity" });
        Refused(particles, "GPU Particle \"Particles following fluid\"", "Field 'velocity'", "World Field");
        // The node alone opens, stays and says what to use.
        particles = Project("GpuFluidVelocity", out particle);
        Program(particle)["kernels"]![1]!["nodes"]![1]!["op"] = "libera.nodes.gpu/SampleFlowMap";
        var kept = LiberaFx.Services.Gpu.GpuParticleEditorService.MissingOperators(Read(particles)).Single().Node;
        Require(LiberaFx.Converter.Gpu.GpuOperatorNames.MissingProblem(kept.Op).Contains("World Field node", StringComparison.Ordinal), "A Sample Flow Map node says what to use.");

        foreach (var (kind, settings) in new[] { ("Fluid 2D", "fluid2D"), ("Fluid 3D", "fluid3D") })
        {
            var project = Project("FluidWind", out var fluid);
            var state = fluid["Parameters"]!.AsArray().Single(item => item!["Id"]!.GetValue<string>() == "gpuState")!["Value"]!;
            if (settings == "fluid3D")
            {
                fluid["Kind"] = "Fluid3D";
                state.AsObject().Remove("fluid2D");
                state.AsObject().Remove("fluidRenderer");
                state["fluid3D"] = JsonSerializer.SerializeToNode(LiberaFx.Converter.Gpu.Fluid3DPresets.Create(LiberaFx.Converter.Gpu.Fluid3DModel.Smoke),
                    LiberaFx.Services.Gpu.GpuParticleEditorService.Json);
            }
            state[settings]!["worldForces"] = null;
            Read(project);
            state[settings]!["worldForces"] = new JsonArray();
            Read(project);
            state[settings]!["worldForces"] = new JsonArray(new JsonObject { ["field"] = "Air", ["output"] = "Force", ["strength"] = 1 });
            Refused(project, $"{kind} \"{fluid["Name"]}\"", "'Air'", "Pushed by");
        }
    }

    private static JsonObject Resource(string kind, JsonNode? map) => new() { ["id"] = "Old", ["kind"] = kind, ["width"] = 64, ["height"] = 64, ["flowMap"] = map };
    private static JsonObject Program(JsonNode particle) =>
        particle["Parameters"]!.AsArray().Single(item => item!["Id"]!.GetValue<string>() == "gpuState")!["Value"]!["program"]!.AsObject();
    private static JsonArray Resources(JsonNode particle) => Program(particle)["resources"]!.AsArray();

    private static JsonObject Project(string name, out JsonNode node)
    {
        var project = JsonNode.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "PastAssets", name, name + ".lfxproj")))!.AsObject();
        project.Remove("History");
        node = Find(project, name == "FluidWind" ? "Fluid2D" : "GpuParticle")!;
        return project;
    }

    private static JsonNode? Find(JsonNode graph, string kind) => graph["Nodes"]!.AsArray().Select(node =>
        node!["Kind"]!.ToString() == kind ? node : node["ChildGraph"] is JsonObject child ? Find(child, kind) : null).FirstOrDefault(node => node is not null);

    private static GraphSnapshot Read(JsonObject project)
    {
        using var stream = new MemoryStream(JsonSerializer.SerializeToUtf8Bytes(project));
        return ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
    }

    private static void Refused(JsonObject project, params string[] says)
    {
        var message = "(it opened)";
        try { Read(project); }
        catch (InvalidDataException error) { message = error.Message; }
        foreach (var part in says) Require(message.Contains(part, StringComparison.Ordinal), $"The message has \"{part}\": {message}");
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
