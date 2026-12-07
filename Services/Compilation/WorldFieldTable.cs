using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// World Field (#82, world-layers.md W2): the World Field graph of one document,
// reduced to the table every CPU particle world of the effect carries. Each
// row is one named Field; World Field nodes in the Effect Graph refer to a row
// by name and lower to its index.
public enum WorldFieldKind : byte { CollectParticles = 1, PublishAttractor = 2, CollectFields = 3 }

public sealed record WorldFieldDefinition(string Name, WorldFieldKind Kind, LiberaTagQueryMode Mode,
    IReadOnlyList<string> PublishTags, IReadOnlyList<string> QueryTags, double Radius, double Strength,
    bool ExcludeSelf, uint MaxSources, (double X, double Y, double Z) Offset, WorldFieldShape Shape = WorldFieldShape.Points,
    bool Memory = false, double Forget = 0.5, bool Gpu = false);

// How collected particles are read: separate points, or ribbons joining
// consecutive particle ids of each system (proximity, Along and Tangent).
public enum WorldFieldShape : byte { Points = 0, Ribbon = 1 }

// Scene Depth (world-layers.md W7c): the depth of what the camera sees, which GPU particles read
// on the GPU (World Field and Collide lower to the Scene Depth ops). It is not a row of the CPU
// table: the engine binds its depth texture, nothing is collected or packed.
public sealed record SceneDepthDefinition(string Name, double Thickness);

public sealed record WorldFieldTable(IReadOnlyList<string> EffectTags, IReadOnlyList<WorldFieldDefinition> Fields)
{
    public static WorldFieldTable Empty { get; } = new([], []);
    public IReadOnlyList<SceneDepthDefinition> SceneDepths { get; init; } = [];
    public bool IsEmpty => EffectTags.Count == 0 && Fields.Count == 0;
    public SceneDepthDefinition? SceneDepth(string name) => SceneDepths.FirstOrDefault(depth => depth.Name == name);
    // Package v7 carries per-Field flags; written only when GPU particles read a Field.
    public bool UsesGpu => Fields.Any(definition => definition.Gpu);

    public int Find(string name)
    {
        for (var index = 0; index < Fields.Count; ++index)
            if (string.Equals(Fields[index].Name, name, StringComparison.Ordinal)) return index;
        return -1;
    }

    public int IndexOf(string name, string node)
    {
        for (var index = 0; index < Fields.Count; ++index)
            if (string.Equals(Fields[index].Name, name, StringComparison.Ordinal)) return index;
        if (SceneDepth(name) is not null)
            throw new InvalidDataException($"'{node}' reads Scene Depth Field '{name}'. Only GPU particles can read the scene depth.");
        throw new InvalidDataException(Fields.Count == 0
            ? $"World Field '{node}' reads Field '{name}', but this effect's World Field graph is empty. Add the Field in the World Field graph first."
            : $"World Field '{node}' reads Field '{name}', which is not in this effect's World Field graph (has: {string.Join(", ", Fields.Select(field => field.Name))}).");
    }

    public static WorldFieldTable Extract(GraphSnapshot root)
    {
        if (GraphLayers.Find(root, GraphLayer.Field) is not { } container) return Empty;
        var effectTags = Normalize(GraphLayers.ReadTags(container), "the effect");
        var fields = new List<WorldFieldDefinition>();
        var depths = new List<SceneDepthDefinition>();
        foreach (var node in container.ChildGraph?.Nodes ?? [])
        {
            if (node.Kind.Value == "WorldFieldSceneDepth")
            {
                var depthName = Text(node, "fieldName").Trim();
                if (depthName.Length == 0) throw new InvalidDataException($"Field node '{node.Name}' needs a Field name.");
                if (fields.Any(field => field.Name == depthName) || depths.Any(depth => depth.Name == depthName))
                    throw new InvalidDataException($"Two Field nodes are named '{depthName}'. Field names must be unique.");
                var thickness = Number(node, "thickness", 0.5);
                if (!(thickness > 0) || !double.IsFinite(thickness) || thickness > 1e6)
                    throw new InvalidDataException($"Scene Depth '{depthName}' Thickness must be positive.");
                depths.Add(new SceneDepthDefinition(depthName, thickness));
                continue;
            }
            var kind = node.Kind.Value switch
            {
                "WorldFieldCollectParticles" => WorldFieldKind.CollectParticles,
                "WorldFieldPublishAttractor" => WorldFieldKind.PublishAttractor,
                "WorldFieldCollectFields" => WorldFieldKind.CollectFields,
                _ => (WorldFieldKind)0
            };
            if (kind == 0) continue;
            var name = Text(node, "fieldName").Trim();
            if (name.Length == 0) throw new InvalidDataException($"Field node '{node.Name}' needs a Field name.");
            if (fields.Any(field => field.Name == name) || depths.Any(depth => depth.Name == name)) throw new InvalidDataException($"Two Field nodes are named '{name}'. Field names must be unique.");
            var tags = Normalize(GraphLayers.ReadTags(node), $"Field '{name}'");
            var mode = (int)Number(node, "queryMode", 0);
            if (mode is < 0 or > 2) throw new InvalidDataException($"Field '{name}' Match must be 0 (any), 1 (all) or 2 (none).");
            if (kind != WorldFieldKind.PublishAttractor && tags.Count == 0 && mode != 2)
                throw new InvalidDataException($"Field '{name}' collects by tag; choose at least one tag.");
            var radius = Number(node, "radius", kind == WorldFieldKind.PublishAttractor ? 10 : 1);
            if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"Field '{name}' Radius must be positive.");
            var strength = Number(node, "strength", 1);
            if (!double.IsFinite(strength)) throw new InvalidDataException($"Field '{name}' Strength must be finite.");
            var max = Number(node, "maxSources", kind == WorldFieldKind.CollectFields ? 64 : 4096);
            if (max is < 1 or > 1_000_000 || Math.Truncate(max) != max)
                throw new InvalidDataException($"Field '{name}' maximum must be a whole number from 1 to 1000000.");
            var offset = Vector(node, "offset");
            var shape = (int)Number(node, "shape", 0);
            if (shape is < 0 or > 1 || (shape == 1 && kind != WorldFieldKind.CollectParticles))
                throw new InvalidDataException($"Field '{name}' Shape must be 0 (points) or 1 (ribbon, Collect Libera Particles only).");
            var memory = kind == WorldFieldKind.CollectParticles && Bool(node, "memory", false);
            var forget = Number(node, "forget", 0.5);
            if (memory && (!double.IsFinite(forget) || forget is < 0 or > 1e6))
                throw new InvalidDataException($"Field '{name}' Forget after must be 0 to 1000000 seconds.");
            fields.Add(new WorldFieldDefinition(name, kind, (LiberaTagQueryMode)mode,
                kind == WorldFieldKind.PublishAttractor ? tags : [], kind == WorldFieldKind.PublishAttractor ? [] : tags,
                radius, strength, Bool(node, "excludeSelf", true), (uint)max, offset, (WorldFieldShape)shape,
                memory, memory ? forget : 0.5));
        }
        if (fields.Count > 256) throw new InvalidDataException("An effect has at most 256 Fields.");
        return new WorldFieldTable(effectTags, fields) { SceneDepths = depths };
    }

    // Tags an effect-graph CPU particle system publishes: effect tags ∪ its own.
    public IReadOnlyList<string> SystemTags(GraphNodeSnapshot system) =>
        EffectTags.Concat(Normalize(GraphLayers.ReadTags(system), $"CPU Particle '{system.Name}'"))
            .Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).Take(GraphLayers.MaxTags).ToArray();

    public static void WriteTags(BinaryWriter writer, IReadOnlyList<string> tags)
    {
        writer.Write((uint)tags.Count);
        foreach (var tag in tags)
        {
            var bytes = Encoding.UTF8.GetBytes(tag);
            writer.Write((uint)bytes.Length);
            writer.Write(bytes);
        }
    }

    public void WriteFields(BinaryWriter writer)
    {
        writer.Write((uint)Fields.Count);
        foreach (var field in Fields)
        {
            writer.Write((byte)field.Kind);
            writer.Write((byte)field.Mode);
            WriteTags(writer, field.PublishTags);
            WriteTags(writer, field.QueryTags);
            writer.Write(field.Radius);
            writer.Write(field.Strength);
            writer.Write(field.ExcludeSelf ? (byte)1 : (byte)0);
            writer.Write((byte)field.Shape);
            writer.Write(field.MaxSources);
            writer.Write(field.Offset.X);
            writer.Write(field.Offset.Y);
            writer.Write(field.Offset.Z);
            writer.Write(field.Memory ? (byte)1 : (byte)0);
            writer.Write(field.Forget);
            // v7: flags (bit 0: GPU particles read this Field).
            if (UsesGpu) writer.Write(field.Gpu ? (byte)1 : (byte)0);
        }
    }

    private static IReadOnlyList<string> Normalize(IReadOnlyList<string> tags, string owner)
    {
        foreach (var tag in tags)
            if (LiberaTag.Error(tag) is { } error) throw new InvalidDataException($"{owner}: {error}");
        return tags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
    }

    private static JsonElement? Value(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;

    private static string Text(GraphNodeSnapshot node, string id) =>
        Value(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    private static double Number(GraphNodeSnapshot node, string id, double fallback) =>
        Value(node, id) is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : fallback;

    private static bool Bool(GraphNodeSnapshot node, string id, bool fallback) =>
        Value(node, id) is { ValueKind: JsonValueKind.True or JsonValueKind.False } value ? value.GetBoolean() : fallback;

    private static (double, double, double) Vector(GraphNodeSnapshot node, string id)
    {
        if (Value(node, id) is not { ValueKind: JsonValueKind.Array } value) return (0, 0, 0);
        var items = value.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray();
        if (items.Length != 3 || items.Any(item => !double.IsFinite(item)))
            throw new InvalidDataException($"Field node '{node.Name}' {id} must be three finite numbers.");
        return (items[0], items[1], items[2]);
    }
}
