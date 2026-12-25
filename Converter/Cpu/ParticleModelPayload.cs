using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The model a particle model renderer draws (CPU Model Renderer, GPU Mesh Renderer): the same model,
/// material slot, texture and material parameter description a model render node carries, so each engine
/// resolves it with its ordinary model bindings. Transform and color come from the renderer's Render Graph.
/// </summary>
public static class ParticleModelPayload
{
    /// <summary>A Procedural Model wired to a model renderer: no model asset; the renderer's Material pin colours it.</summary>
    public static object Procedural(Guid rendererId) => new
    {
        nodeId = rendererId, kind = "model", assetPath = "", materials = Array.Empty<object>(),
        inputs = Placement(), textures = Array.Empty<object>(), billboard = false
    };

    /// <summary>#380: whether an Engine Material names a slot other than 0, the only one of a Procedural Model.</summary>
    public static bool NamesOtherSlots(GraphNodeSnapshot material) => GraphNodeDefinition.Find(material.Kind) is { TypeName: "EngineMaterial" } definition &&
        RenderNodeSchema.ReadMaterials(RenderNodeSchema.Effective(definition, material.Parameters), material.Parameters).Any(slot => slot.Slot != 0);

    // The fixed placement inputs every engine's model draw reads; each particle replaces them with its Render Graph.
    private static List<object> Placement() => new[] { ("position", new double[] { 0, 0, 0 }), ("rotation", new double[] { 0, 0, 0 }),
        ("scale", new double[] { 1, 1, 1 }), ("tint", new double[] { 1, 1, 1, 1 }) }
        .Select(object (item) => new { id = item.Item1, width = item.Item2.Length, sourceNodeId = (Guid?)null, sourceComponent = 0,
            defaults = item.Item2, materialParameter = (object?)null }).ToList();

    /// <param name="draw">The node holding the model: an Engine Model (CPU / Direct Model Renderer) or the GPU Model Renderer.</param>
    /// <param name="rendererId">The renderer the payload belongs to (defaults to <paramref name="draw"/>).</param>
    /// <param name="flatIncoming">Graph wires into the model node: its dynamic material parameters read their sources.</param>
    /// <param name="ownMaterials">False: a Procedural Material draws every slot, so the model's own materials are left out (#380).</param>
    public static object Create(GraphNodeSnapshot draw, IRenderResourceBindingContext? resources, IReadOnlyList<Guid> scope,
        Guid? rendererId = null, ILookup<Guid, GraphConnectionSnapshot>? flatIncoming = null, bool ownMaterials = true)
    {
        var definition = RenderNodeSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == draw.Kind), draw.Parameters);
        JsonElement Parameter(string id)
        {
            var declared = definition.Parameters.Single(item => item.Id == id);
            return draw.Parameters?.FirstOrDefault(item => item.Id == id && item.Type == declared.Type)?.Value ?? declared.DefaultValue;
        }
        var path = Parameter("assetPath").GetString() ?? "";
        path = resources?.ResolvePath(draw.Id, "assetPath", "model", path, scope) ?? path;
        if (path.Length == 0)
            throw new InvalidDataException($"Model '{draw.Name}' has no model asset.");
        if (resources is null || !resources.HasResourceUse(draw.Id, "assetPath", scope)) EngineAssetPath.Validate(path);
        var entries = RenderNodeSchema.Read(definition, draw.Parameters);
        var slots = RenderNodeSchema.ReadMaterials(definition, draw.Parameters);
        resources?.ValidateRenderNode(draw.Id, entries.Select(entry => (entry.Id, entry.Kind, entry.Slot)), scope,
            slots.Select(slot => slot.Slot).ToArray());
        if (!ownMaterials)
            return new { nodeId = rendererId ?? draw.Id, kind = "model", assetPath = path, materials = Array.Empty<object>(),
                inputs = Placement(), textures = Array.Empty<object>(), billboard = false };
        var mapped = entries.ToDictionary(entry => entry.Id, entry =>
            resources?.ResolveParameter(draw.Id, entry.Id, entry.Slot, entry.Kind, scope));
        var textures = entries.Where(entry => entry.Kind == "texture").Select(entry => new
        {
            name = mapped[entry.Id]?.Name ?? entry.Name, slot = entry.Slot,
            path = resources?.ResolvePath(draw.Id, "texture:" + entry.Id, "texture", Parameter(entry.Id).GetString() ?? "", scope)
                ?? Parameter(entry.Id).GetString(),
            association = mapped[entry.Id]?.Association ?? RenderNodeSchema.MaterialAssociation(entry),
            index = mapped[entry.Id]?.Index ?? entry.Index
        }).ToArray();
        // Material parameters keep their authored values; the Render Graph colours the model through its tint.
        var inputs = entries.Where(entry => entry.Kind != "texture").Select(object (entry) =>
        {
            var value = Parameter(entry.Id);
            var defaults = value.ValueKind == JsonValueKind.Array ? value.EnumerateArray().Select(lane => lane.GetDouble()).ToArray()
                : [value.GetDouble()];
            var source = flatIncoming?[draw.Id].SingleOrDefault(edge => edge.TargetPortId == entry.Id);
            return new
            {
                id = entry.Id, width = defaults.Length, sourceNodeId = source?.SourceNodeId, sourceComponent = 0, defaults,
                materialParameter = new
                {
                    name = mapped[entry.Id]?.Name ?? entry.Name, kind = entry.Kind, slot = entry.Slot,
                    association = mapped[entry.Id]?.Association ?? RenderNodeSchema.MaterialAssociation(entry),
                    index = mapped[entry.Id]?.Index ?? entry.Index
                }
            };
        }).ToList();
        inputs.AddRange(Placement());
        var materials = slots
            .Where(slot => !string.IsNullOrEmpty(slot.Path) || resources?.HasResourceUse(draw.Id, $"material:{slot.Slot}", scope) == true)
            .Select(slot => new
            {
                slot = slot.Slot,
                path = resources?.ResolvePath(draw.Id, $"material:{slot.Slot}", "material", slot.Path, scope) ?? slot.Path
            }).ToArray();
        return new { nodeId = rendererId ?? draw.Id, kind = "model", assetPath = path, materials, inputs, textures, billboard = false };
    }
}
