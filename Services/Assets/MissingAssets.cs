using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Assets;

public enum AssetPresence { Present, Missing, Unverified }

/// <summary>One place that uses an asset: the node (by its owner path) and the slot that holds the reference.</summary>
public sealed record AssetUse(IReadOnlyList<Guid> Scope, Guid NodeId, string Location, string Slot, string AssetClass);

/// <summary>An asset path referenced by the document, whether it can be found, and every place that uses it.</summary>
public sealed record AssetReferenceState(string Path, AssetPresence Presence, string AssetClass, IReadOnlyList<AssetUse> Uses);

/// <summary>
/// #117 (docs/design/missing-assets.md): assets are handled like unknown nodes. A reference whose asset cannot be
/// found stays exactly as authored; the editor lists it (Inspector, Problems, MCP) and it can be reassigned in one
/// place or for every use of the path, as one undoable edit. Nothing here reads or writes engines: the engine's
/// answers come in through <see cref="EngineAssetPresence"/>.
/// </summary>
public static class MissingAssets
{
    /// <summary>
    /// Whether <paramref name="path"/> can be found: built-in assets always; a local file when it exists; an engine
    /// path by what a connected engine answered (<paramref name="engine"/>), else Unverified; a reference of another
    /// kind stays Unverified. An empty path is not a reference.
    /// </summary>
    public static AssetPresence Presence(string path, Func<string, bool?>? engine = null)
    {
        if (path.StartsWith("builtin:", StringComparison.Ordinal)) return AssetPresence.Present;
        if (IsEnginePath(path))
            return (engine ?? EngineAssetPresence.Shared.Lookup)(path) switch
            {
                true => AssetPresence.Present,
                false => AssetPresence.Missing,
                null => AssetPresence.Unverified
            };
        if (Path.IsPathFullyQualified(path)) return File.Exists(path) ? AssetPresence.Present : AssetPresence.Missing;
        // A reference this editor does not know how to resolve (another scheme) cannot be declared missing.
        return AssetPresence.Unverified;
    }

    public static bool IsEnginePath(string path)
    {
        try { EngineAssetPath.Validate(path); return true; }
        catch (ArgumentException) { return false; }
    }

    /// <summary>
    /// Every asset reference of the document (root, child graphs, groups and Spawnable Groups), grouped by path.
    /// A string parameter that only looks like a reference by its name counts only when it holds a path.
    /// </summary>
    public static IReadOnlyList<AssetReferenceState> List(GraphSnapshot root, Func<string, bool?>? engine = null)
    {
        var source = new ReferenceSource(new ReferenceResource("document", ReferenceResourceKind.Project, "Effect", "project"), root);
        var index = new AssetReferenceIndex([source]);
        var uses = new Dictionary<string, List<AssetUse>>(StringComparer.Ordinal);
        var classes = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var use in index.Uses)
        {
            if (use.Target.Kind is not (ReferenceResourceKind.Engine or ReferenceResourceKind.LocalFile or ReferenceResourceKind.Unknown))
                continue;
            var path = use.Target.Binding;
            if (path.Length == 0 || use.Inferred && !IsEnginePath(path) && !Path.IsPathFullyQualified(path)) continue;
            if (!uses.TryGetValue(path, out var list)) uses[path] = list = [];
            var assetClass = use.Target.AssetClass == "unknown" ? Guess(use.Parameter) : use.Target.AssetClass;
            classes.TryAdd(path, assetClass);
            list.Add(new AssetUse(use.ParentPath, use.NodeId, use.Location, use.Parameter, assetClass));
        }
        return uses.Select(pair => new AssetReferenceState(pair.Key, Presence(pair.Key, engine), classes[pair.Key], pair.Value))
            .OrderBy(item => item.Path, StringComparer.Ordinal).ToArray();
    }

    public static IReadOnlyList<AssetReferenceState> Missing(GraphSnapshot root, Func<string, bool?>? engine = null) =>
        List(root, engine).Where(item => item.Presence == AssetPresence.Missing).ToArray();

    /// <summary>Readable lines for logs and export messages: one per missing path with its uses.</summary>
    public static IReadOnlyList<string> Describe(IEnumerable<AssetReferenceState> missing) =>
        missing.Select(item => $"{item.Path} ({item.AssetClass}; {string.Join(", ", item.Uses.Select(use =>
            $"{use.Location} [{use.Slot}]").Distinct().Take(4))}{(item.Uses.Count > 4 ? ", ..." : "")})").ToArray();

    /// <summary>
    /// Replaces <paramref name="oldPath"/> with <paramref name="newPath"/> in every value that holds it (parameters,
    /// JSON kept inside parameters such as material schemas and GPU state, and group instance overrides), in the whole
    /// document or only on one node (<paramref name="nodeId"/> at <paramref name="scope"/>, optionally one parameter).
    /// The engine records of the reassigned slots follow: a record that is the old path (engines that record paths)
    /// becomes the new path, and <paramref name="picked"/> (the reference an engine gave for the new asset) replaces
    /// that engine's records. Returns the new document and how many values changed.
    /// </summary>
    public static GraphSnapshot Reassign(GraphSnapshot root, string oldPath, string newPath, out int replaced,
        Guid? nodeId = null, IReadOnlyList<Guid>? scope = null, string? parameterId = null,
        (string Engine, OpaqueBinding Binding)? picked = null)
    {
        ArgumentNullException.ThrowIfNull(root);
        if (string.IsNullOrEmpty(oldPath)) throw new ArgumentException("Name the asset path to reassign.", nameof(oldPath));
        if (!newPath.StartsWith("builtin:", StringComparison.Ordinal)) EngineAssetPath.Validate(newPath);
        if (oldPath == newPath) throw new ArgumentException("The new asset is the same as the old one.", nameof(newPath));
        var uses = List(root, _ => null).FirstOrDefault(item => item.Path == oldPath)?.Uses ?? [];
        var count = 0;
        var changed = new List<(IReadOnlyList<Guid> Scope, Guid NodeId)>();
        if (nodeId is { } only && scope is null)
        {
            var matches = Locate(root, only, []).ToArray();
            if (matches.Length > 1) throw new ArgumentException("The node appears in several groups; give its scope.");
            scope = matches.Length == 1 ? matches[0] : throw new ArgumentException("Node not found.");
        }

        GraphSnapshot Walk(GraphSnapshot graph, Guid[] path)
        {
            var nodes = graph.Nodes.Select(node =>
            {
                var target = nodeId is null || node.Id == nodeId && scope!.SequenceEqual(path);
                var result = node;
                if (target)
                {
                    var counted = count;
                    result = result with
                    {
                        Parameters = node.Parameters?.Select(parameter => parameterId is not null && parameter.Id != parameterId
                            ? parameter : parameter with { Value = Replace(parameter.Value, oldPath, newPath, ref count) }).ToArray(),
                        GroupOverrides = parameterId is not null ? node.GroupOverrides : node.GroupOverrides?.Select(value =>
                            value with
                            {
                                Components = value.Components.Select(component => component.Value is { } inner
                                    ? component with { Value = Replace(inner, oldPath, newPath, ref count) } : component).ToArray()
                            }).ToArray()
                    };
                    if (count != counted) changed.Add((path, node.Id));
                }
                if (node.ChildGraph is { } child) result = result with { ChildGraph = Walk(child, [.. path, node.Id]) };
                return result;
            }).ToArray();
            return graph with { Nodes = nodes };
        }

        var updated = Walk(root, []);
        replaced = count;
        if (count == 0) return root;
        if (updated.ResourceIdentities is { } identities)
            updated = updated with { ResourceIdentities = FollowRecords(updated, identities, uses, changed, oldPath, newPath, picked) };
        return updated;
    }

    private static ResourceIdentityDocument FollowRecords(GraphSnapshot graph, ResourceIdentityDocument identities,
        IReadOnlyList<AssetUse> uses, IReadOnlyList<(IReadOnlyList<Guid> Scope, Guid NodeId)> changed, string oldPath,
        string newPath, (string Engine, OpaqueBinding Binding)? picked)
    {
        var all = ResourceIdentityExport.MergeEmbedded(graph, identities);
        var locations = uses.Where(use => changed.Any(item => item.NodeId == use.NodeId && item.Scope.SequenceEqual(use.Scope)))
            .Select(use => (use.Scope, use.NodeId, Location: ResourceLocation(use.Slot))).Where(item => item.Location is not null).ToArray();
        var resources = all.Uses.Where(use => locations.Any(item => item.NodeId == use.NodeId && item.Location == use.Location &&
            ResourceIdentityScope.Equal(use.InstancePath, item.Scope))).Select(use => use.ResourceId).ToHashSet();
        var bindings = identities.ResourceBindings.Select(binding =>
        {
            if (!resources.Contains(binding.ResourceId)) return binding;
            if (picked is { } chosen && binding.Project.Engine == chosen.Engine) return binding with { Binding = chosen.Binding };
            var engine = EngineTargets.Find(binding.Project.Engine);
            return engine is { EngineSuppliesBinding: false } && binding.Binding.Value == oldPath &&
                   (engine.PathPrefix is not { } prefix || newPath.StartsWith(prefix, StringComparison.Ordinal))
                ? binding with { Binding = binding.Binding with { Value = newPath } } : binding;
        }).ToArray();
        var result = identities with { ResourceBindings = bindings };
        ResourceIdentityStore.Validate(result);
        return result;
    }

    // The Resource Identity location (#97) of a slot named by AssetReferenceIndex, or null when it records none.
    private static string? ResourceLocation(string slot)
    {
        if (slot.StartsWith("GPU/", StringComparison.Ordinal)) return null;
        if (slot.StartsWith("material[", StringComparison.Ordinal) && slot.EndsWith(']'))
            return "material:" + slot["material[".Length..^1];
        return slot is "assetPath" or "mesh" ? slot : "texture:" + slot;
    }

    private static string Guess(string slot) =>
        slot.Contains("mesh", StringComparison.OrdinalIgnoreCase) || slot.Contains("model", StringComparison.OrdinalIgnoreCase) ? "model"
        : slot.Contains("material", StringComparison.OrdinalIgnoreCase) ? "material" : "texture";

    private static IEnumerable<IReadOnlyList<Guid>> Locate(GraphSnapshot graph, Guid nodeId, Guid[] path)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == nodeId) yield return path;
            if (node.ChildGraph is { } child)
                foreach (var found in Locate(child, nodeId, [.. path, node.Id])) yield return found;
        }
    }

    // Replaces string leaves equal to the old path; a string that holds JSON (material schemas) is searched too.
    // An untouched value is returned as it was, so a document without the path stays byte-identical.
    private static JsonElement Replace(JsonElement value, string oldPath, string newPath, ref int count)
    {
        var before = count;
        var node = JsonNode.Parse(value.GetRawText());
        node = ReplaceNode(node, oldPath, newPath, ref count);
        return count == before ? value : JsonSerializer.SerializeToElement(node);
    }

    private static JsonNode? ReplaceNode(JsonNode? node, string oldPath, string newPath, ref int count)
    {
        switch (node)
        {
            case JsonObject obj:
                foreach (var key in obj.Select(pair => pair.Key).ToArray())
                {
                    var before = count;
                    var updated = ReplaceNode(obj[key], oldPath, newPath, ref count);
                    if (count != before) obj[key] = updated;
                }
                return obj;
            case JsonArray array:
                for (var index = 0; index < array.Count; index++)
                {
                    var before = count;
                    var updated = ReplaceNode(array[index], oldPath, newPath, ref count);
                    if (count != before) array[index] = updated;
                }
                return array;
            case JsonValue leaf when leaf.TryGetValue<string>(out var text):
                if (text == oldPath) { count++; return JsonValue.Create(newPath); }
                if (text.Length > 1 && text[0] is '{' or '[' && text.Contains(oldPath, StringComparison.Ordinal))
                {
                    try
                    {
                        var before = count;
                        var inner = ReplaceNode(JsonNode.Parse(text), oldPath, newPath, ref count);
                        if (count != before) return JsonValue.Create(inner!.ToJsonString());
                    }
                    catch (JsonException) { } // the string is not JSON: leave it unchanged
                }
                return node;
            default:
                return node;
        }
    }
}
