using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #391 the Feature Levels at which nothing needs a scope's procedural resource: "offAt" of an item of "proceduralResources", as in
/// "drawLevels" (docs/design/target-renderers.md §12). A resource is off where everything that names it is off: the draws of the render
/// configuration and of the GPU programs by their entry, a material that reads a texture by its own levels, and anything else never.
/// So an engine makes no texture for a renderer that shows nothing of it.
/// </summary>
internal static class ProceduralLevels
{
    private const int EveryLevel = 7;

    public static byte[] AddTo(byte[] render, byte[] gpuPrograms)
    {
        if (render.Length == 0 || JsonNode.Parse(render) is not JsonObject root || root["proceduralResources"] is not JsonArray { Count: > 0 } resources ||
            root[DrawLevelsLowering.Property]?[DrawLevelsLowering.OffAtProperty] is not JsonArray masks)
            return render;
        var offAt = masks.Select(mask => mask!.GetValue<int>()).ToArray();
        var ids = resources.Select(resource => resource!["nodeId"]!.GetValue<string>()).ToArray();
        // Of each resource: the levels that its users outside the resources are off at, and the resources that name it.
        var outside = new int?[ids.Length];
        var inside = ids.Select(_ => new List<int>()).ToArray();

        void Visit(JsonNode? node, int mask, int resource)
        {
            switch (node)
            {
                case JsonObject item:
                    if (resource < 0 && item["target"] is JsonObject target)
                        mask = target["levels"] is JsonValue entry && entry.TryGetValue<int>(out var index) ? offAt[index] : 0;
                    foreach (var (name, value) in item)
                        if (!(ReferenceEquals(item, root) && name == "proceduralResources")) Visit(value, mask, resource);
                    break;
                case JsonArray list:
                    foreach (var value in list) Visit(value, mask, resource);
                    break;
                case JsonValue value when value.GetValueKind() == JsonValueKind.String:
                    var text = value.GetValue<string>();
                    if (text.Length < 32) break;
                    for (var used = 0; used < ids.Length; used++)
                    {
                        if (used == resource || !text.Contains(ids[used], StringComparison.OrdinalIgnoreCase)) continue;
                        if (resource >= 0) inside[used].Add(resource);
                        else outside[used] = (outside[used] ?? EveryLevel) & mask;
                    }
                    break;
            }
        }

        Visit(root, 0, -1);
        for (var index = 0; index < resources.Count; index++) Visit(resources[index], 0, index);
        if (gpuPrograms.Length > 0) Visit(JsonNode.Parse(gpuPrograms), 0, -1);

        // One that nothing names stays. A chain is as long as the resources at most.
        var levels = ids.Select((_, index) => outside[index] ?? (inside[index].Count > 0 ? EveryLevel : 0)).ToArray();
        for (var changed = true; changed;)
        {
            changed = false;
            for (var index = 0; index < levels.Length; index++)
            {
                var next = inside[index].Aggregate(levels[index], (mask, user) => mask & levels[user]);
                changed |= next != levels[index];
                levels[index] = next;
            }
        }
        if (levels.All(mask => mask == 0)) return render;
        for (var index = 0; index < levels.Length; index++)
            if (levels[index] != 0) resources[index]![DrawLevelsLowering.OffAtProperty] = levels[index];
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }
}
