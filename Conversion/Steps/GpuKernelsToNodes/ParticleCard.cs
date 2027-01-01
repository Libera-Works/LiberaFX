using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>The card of a GPU particle becomes a Particle card with Runs on = GPU, and its renderer cards the ones that every particle has.</summary>
internal static class ParticleCard
{
    private const string RunsOnType = "enum:5620416a-c9f0-4b3f-9a52-000000000562";

    // Old renderer card: today's card and the type id that its Render Output names.
    private static readonly Dictionary<string, (string Kind, string Type)> Renderers = new(StringComparer.Ordinal)
    {
        ["GpuParticleSpriteRenderer"] = ("CpuParticleSpriteDraw", "7c7e1000-2521-4bdb-b8a0-210000000004"),
        ["GpuParticleModelRenderer"] = ("CpuParticleModelDraw", "7c7e1000-2521-4bdb-b8a0-210000000080"),
        ["b4c9e2a1-7d34-4f8e-9a12-5501a8b30001"] = ("CpuParticleMetaballRenderer", "7c7e1000-2521-4bdb-b8a0-210000000081"),
        ["GpuParticleMetaballRenderer"] = ("CpuParticleMetaballRenderer", "7c7e1000-2521-4bdb-b8a0-210000000081"),
        ["b4c9e2a1-7d34-4f8e-9a12-5501a8b30171"] = ("CpuParticleDecalRenderer", "7c7e1000-2521-4bdb-b8a0-210000000082"),
        ["GpuParticleDecalRenderer"] = ("CpuParticleDecalRenderer", "7c7e1000-2521-4bdb-b8a0-210000000082"),
        ["7c7e1000-2521-4bdb-b8a0-210000000084"] = ("CpuParticleLightRenderer", "7c7e1000-2521-4bdb-b8a0-210000000083"),
        ["GpuParticleLightRenderer"] = ("CpuParticleLightRenderer", "7c7e1000-2521-4bdb-b8a0-210000000083"),
        ["GpuParticleRibbonRenderer"] = ("CpuParticleRibbonRenderer", "864fea49-8719-4c36-a7d1-1f3000000004")
    };

    public static void Convert(JsonObject card, JsonObject state, JsonObject program, JsonObject[] attributes)
    {
        // A texture that no operator reads did nothing.
        var read = program["kernels"]!.AsArray().SelectMany(kernel => kernel!["nodes"]!.AsArray()).Select(node => (string?)node!["resource"]).ToHashSet(StringComparer.Ordinal);
        foreach (var resource in program["resources"] as JsonArray ?? [])
        {
            var id = (string?)resource!["id"];
            if ((string?)resource["kind"] is "FlowMap2D" or "Field2D" || resource["flowMap"] is JsonObject)
                throw new CouldNotConvertException($"it has the Flow Map '{id}' in itself. Make a Flow Map Field with the texture and read it by its name with the World Field node");
            if (read.Contains(id)) throw new CouldNotConvertException($"a kernel reads the texture '{id}' of the particle itself");
        }
        if (program["fields"] is JsonArray { Count: > 0 } fields)
            throw new CouldNotConvertException($"it samples the Field '{(string?)fields[0]!["name"]}'. Read the Field by its name with the World Field node");
        foreach (var renderer in card["ChildGraph"]!["Nodes"]!.AsArray().Select(node => node!.AsObject()))
            if (Renderers.TryGetValue((string)renderer["Kind"]!, out var now)) Renderer(renderer, now, state, program);
        (card["Kind"], card["PortType"], card["PortCategory"], card["KindDomain"]) = ("CpuParticle", "Float", "Parameter", "Cpu");
        var parameters = card["Parameters"]!.AsArray();
        parameters.Remove(parameters.First(item => (string?)item!["Id"] == "gpuState"));
        parameters.Add(KernelNodes.Parameter("runsOn", 1, RunsOnType));
        parameters.Add(KernelNodes.Parameter("capacity", program["capacity"]!.GetValue<long>(), "int"));
        if (program["seed"] is JsonValue seed) parameters.Add(KernelNodes.Parameter("seed", seed.GetValue<long>(), "float"));
        foreach (var list in attributes) parameters.Add(list);
        // A card of a time before the Emission stage gets its stage when the file opens, from these two. Without a rate of its own it gave 100 a second.
        if (card["ChildGraph"]!["Nodes"]!.AsArray().Any(node => (string?)node!["Kind"] == "ParticleEmission")) return;
        foreach (var old in parameters.Where(item => (string?)item!["Id"] is "rate" or "burst").ToArray()) parameters.Remove(old);
        parameters.Add(KernelNodes.Parameter("rate", (program["spawnRate"] as JsonValue)?.GetValue<double>() ?? 100, "float"));
        parameters.Add(KernelNodes.Parameter("burst", (program["initialBurst"] as JsonValue)?.GetValue<long>() ?? 0, "int"));
    }

    private static void Renderer(JsonObject renderer, (string Kind, string Type) now, JsonObject state, JsonObject program)
    {
        (renderer["Kind"], renderer["KindDomain"]) = (now.Kind, "Cpu");
        if (renderer["Parameters"] is not JsonArray parameters) renderer["Parameters"] = parameters = [];
        JsonObject? Find(string id) => parameters.FirstOrDefault(item => (string?)item!["Id"] == id)?.AsObject();
        if (Find("flowId") is { } flow)
        {
            parameters.Remove(flow);
            if (state["rendererSettings"]?[(string)flow["Value"]!] is JsonObject settings && now.Kind == "CpuParticleSpriteDraw") Sprite(settings, parameters);
        }
        if (Find("exposureCompensation") is { } unread) parameters.Remove(unread);
        if (Find("particleMaterialBindings") is { } links && (string?)links["Value"] is { Length: > 0 } text) links["Value"] = Links(text, program);
        foreach (var output in Every(renderer["ChildGraph"]).Where(node => (string?)node["Kind"] == "RenderOutput"))
            if (output["Parameters"] is JsonArray own && own.FirstOrDefault(item => (string?)item!["Id"] == "rendererType") is { } type) type["Value"] = now.Type;
        foreach (var read in Every(renderer["ChildGraph"]).Where(node => (string?)node["Kind"] == "RenderParticleCustom"))
            if (read["Parameters"] is JsonArray own && own.FirstOrDefault(item => (string?)item!["Id"] == "type") is { } type && (string?)type["Value"] is "Float2" or "Float3" or "Float4")
                type["Value"] = "FloatX" + ((string)type["Value"]!)[^1];
    }

    // What the old card kept for each renderer stands on the renderer itself.
    private static void Sprite(JsonObject settings, JsonArray parameters)
    {
        if (settings["sizeScale"] is JsonValue scale && scale.GetValue<double>() is var size && size != 1) parameters.Add(KernelNodes.Parameter("drawScale", size, "float"));
        if (settings["spriteAnimation"] is JsonObject animation) parameters.Add(KernelNodes.Parameter("spriteData", animation.DeepClone(), "spriteData"));
        if (settings["spriteComposition"] is JsonObject composition) parameters.Add(KernelNodes.Parameter("compositionData", composition.ToJsonString(), "string"));
        if (settings["spriteLibrary"] is JsonObject library) parameters.Add(KernelNodes.Parameter("spriteLibrary", library.ToJsonString(), "string"));
    }

    // A link named an attribute by a key; now by its name, as on the CPU.
    private static string Links(string text, JsonObject program)
    {
        var links = JsonNode.Parse(text)!.AsArray();
        foreach (var link in links.Select(item => item!.AsObject()))
        {
            var member = link.Select(item => item.Key).FirstOrDefault(key => key.Equals("attribute", StringComparison.OrdinalIgnoreCase));
            if (member is null || (string?)link[member] is not { } old || !old.StartsWith("GpuCustom:", StringComparison.Ordinal)) continue;
            var name = program["attributes"]!.AsArray().FirstOrDefault(item => Key(item!.AsObject()) == old[10..])?["id"]
                ?? throw new CouldNotConvertException("a material link names an attribute that the particle does not have");
            link[member] = "attribute:" + (string)name!;
        }
        return links.ToJsonString();
    }

    private static string Key(JsonObject attribute) => Guid.TryParse((string?)attribute["key"], out var key) && key != Guid.Empty ? key.ToString("N") : 
        new Guid(SHA256.HashData(Encoding.UTF8.GetBytes("LiberaGpu.Attribute.v1:" + (string)attribute["id"]!)).AsSpan(0, 16), true).ToString("N");

    private static IEnumerable<JsonObject> Every(JsonNode? graph) => graph?["Nodes"] is not JsonArray nodes ? []
        : nodes.Select(node => node!.AsObject()).SelectMany(node => Every(node["ChildGraph"]).Prepend(node)).ToArray();
}
