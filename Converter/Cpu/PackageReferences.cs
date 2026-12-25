using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>#527: what the draws and the GPU programs of one scope name must be in its render configuration. An engine can only refuse to play it.</summary>
internal static class PackageReferences
{
    private static readonly string[] Names = ["proceduralMaterial", "proceduralModel", "proceduralTexture"];

    /// <summary>Stops the build when a Procedural Material, Model or Texture is missing; the message names the node that draws it.</summary>
    internal static void Require(byte[] renderConfiguration, byte[] gpuPrograms, GraphSnapshot graph)
    {
        var held = new HashSet<Guid>();
        using var render = renderConfiguration.Length == 0 ? null : JsonDocument.Parse(renderConfiguration);
        using var programs = gpuPrograms.Length == 0 ? null : JsonDocument.Parse(gpuPrograms);
        if (render is not null && render.RootElement.TryGetProperty("proceduralResources", out var resources))
            held.UnionWith(resources.EnumerateArray().Select(resource => resource.GetProperty("nodeId").GetGuid()));
        if (render is not null) Visit(render.RootElement, null);
        if (programs is not null) Visit(programs.RootElement, null);

        void Visit(JsonElement item, Guid? owner)
        {
            if (item.ValueKind == JsonValueKind.Array)
                foreach (var entry in item.EnumerateArray()) Visit(entry, owner);
            if (item.ValueKind != JsonValueKind.Object) return;
            if (item.TryGetProperty("nodeId", out var id) && id.ValueKind == JsonValueKind.String && id.TryGetGuid(out var node)) owner = node;
            foreach (var property in item.EnumerateObject())
            {
                if (property.Value.ValueKind == JsonValueKind.String && Names.Contains(property.Name) && !held.Contains(property.Value.GetGuid()))
                    throw new InvalidDataException($"'{(owner is { } drawing ? Find(graph, drawing)?.Name ?? drawing.ToString("D") : "Renderer")}' draws the {Kind(property.Name)} " +
                        $"{property.Value.GetGuid():D}, which is not in the package. This is an error of the compiler, not of the effect: please report it.");
                Visit(property.Value, owner);
            }
        }
    }

    private static string Kind(string name) => "Procedural " + name["procedural".Length..];

    private static GraphNodeSnapshot? Find(GraphSnapshot graph, Guid id) => graph.Nodes.FirstOrDefault(node => node.Id == id) ??
        graph.Nodes.Select(node => node.ChildGraph is { } child ? Find(child, id) : null).FirstOrDefault(node => node is not null);
}
