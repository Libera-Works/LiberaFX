using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

// Engine comparison (#144): the packages and the shared spec the engine-side comparisons read
// (Tools/Benchmarks/Unity, Tools/Benchmarks/Unreal). Every package is the bundled CpuFountain sample graph;
// the simulation variants only change the container's rate and capacity, so the benchmark is the sample.
//   engine-fountain-visual.lfxp      the sample as shipped
//   engine-fountain-sim-10/1k/10k    the same graph emitting for ~10 / 1,000 / 10,000 live particles
//   engine-fountain-template.lfxp    #151 stage 0: the engine's Fountain template rebuilt at 10000/s
//                                    (EngineComparisonTemplateFixture)
//   engine-fountain-spec.json        the sample's values (lifetime, size, colour, velocity, gravity, curves, rates)
//                                    that the engine-native fountains are built from
internal static class EngineComparisonFixtures
{
    public static void Write(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var graph = ParticleSamples.Create("CpuFountain");
        var container = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var nodes = All(graph).ToArray();
        double[] Values(string name, string parameter)
        {
            var value = nodes.Single(node => node.Name == name).Parameters!.Single(item => item.Id == parameter).Value;
            return value.ValueKind == JsonValueKind.Array ? value.EnumerateArray().Select(item => item.GetDouble()).ToArray() : [value.GetDouble()];
        }
        var lifetime = Values("Particle lifetime", "value")[0];
        var rate = container.Parameters!.Single(item => item.Id == "rate").Value.GetDouble();
        var fade = nodes.Single(node => node.Name == "Fade out curve");
        var spec = new JsonObject
        {
            ["lifetime"] = lifetime,
            ["size"] = Values("Glow diameter", "value")[0],
            ["color"] = Array(Values("Initial tint", "value")),
            ["velocityBase"] = Array(Values("Upward velocity", "b")),
            ["velocitySpread"] = Array(Values("Horizontal spread", "b")),
            ["gravity"] = Array(Values("Velocity + gravity", "acceleration")),
            ["alphaCurve"] = Array(CurveKeys(fade)),
            ["visualRate"] = rate,
            ["rate10"] = 10 / lifetime,
            ["rate1k"] = 1000 / lifetime,
            ["rate10k"] = 10000 / lifetime,
        };
        File.WriteAllText(Path.Combine(directory, "engine-fountain-spec.json"), spec.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.WriteAllBytes(Path.Combine(directory, "engine-fountain-visual.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        foreach (var (label, live) in new[] { ("10", 10), ("1k", 1000), ("10k", 10000) })
        {
            var variant = graph with { Nodes = graph.Nodes.Select(node => node.Id != container.Id ? node : node with { Parameters =
            [
                .. node.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                new("rate", "float", JsonSerializer.SerializeToElement(live / lifetime)),
                new("capacity", "int", JsonSerializer.SerializeToElement(Math.Max(64, live * 2))),
            ] }).ToArray() };
            File.WriteAllBytes(Path.Combine(directory, $"engine-fountain-sim-{label}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(variant)));
        }
        File.WriteAllBytes(Path.Combine(directory, "engine-fountain-template.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(EngineComparisonTemplateFixture.Create(graph))));
    }

    static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? [node, .. All(child)] : new[] { node });

    static JsonArray Array(IEnumerable<double> values) => new(values.Select(value => (JsonNode)JsonValue.Create(value)!).ToArray());

    // The fade curve's (time, value) keys; the sample's curve is linear.
    static IEnumerable<double> CurveKeys(GraphNodeSnapshot curve)
    {
        var snapshot = curve.Curve ?? throw new InvalidDataException("Fade out curve has no keys.");
        foreach (var key in snapshot.Keys) { yield return key.TimeSeconds; yield return key.Value; }
    }
}
