using System.Text.Json;

namespace LiberaFx.Models.Graph;

public sealed record CpuSpriteTopologySettings(Guid RendererId, string Direction, string Aggregate,
    string Empty, bool IncludeSelf, ulong Budget);

public static class CpuSpriteTopology
{
    public const string ParameterId = "liberafxCpuSpriteTopology";
    public const string ParameterType = "cpuSpriteTopology";
    public const string UnsupportedMessage = "The experimental CPU Sprite topology requires its separate private Unreal package; normal compilation is unsupported.";

    public static CpuSpriteTopologySettings? Parse(JsonElement value)
    {
        if (value.ValueKind == JsonValueKind.Null) return null;
        if (value.ValueKind != JsonValueKind.Object || value.GetRawText().Length > 4096)
            throw new InvalidDataException("Invalid CPU Sprite topology settings.");
        var properties = value.EnumerateObject().ToArray();
        if (properties.Length != 10 || properties.Select(p => p.Name).Distinct(StringComparer.Ordinal).Count() != 10 ||
            properties.Any(p => p.Name is not ("version" or "rendererId" or "source" or "destination" or
                "relation" or "direction" or "aggregate" or "empty" or "includeSelf" or "budget")))
            throw new InvalidDataException("CPU Sprite topology requires its exact fields.");
        if (!value.TryGetProperty("version", out var version) || version.ValueKind != JsonValueKind.Number ||
            !version.TryGetInt32(out var v) || v != 1 ||
            !value.TryGetProperty("rendererId", out var renderer) || renderer.ValueKind != JsonValueKind.String ||
            !Guid.TryParseExact(renderer.GetString(), "D", out var id) || id == Guid.Empty ||
            !value.TryGetProperty("source", out var source) || source.ValueKind != JsonValueKind.String ||
            source.GetString() != "ParticleAlpha" ||
            !value.TryGetProperty("destination", out var destination) || destination.ValueKind != JsonValueKind.String ||
            destination.GetString() != "SpriteInstanceAlpha" ||
            !value.TryGetProperty("relation", out var relation) || relation.ValueKind != JsonValueKind.Number ||
            !relation.TryGetInt32(out var r) || r != 1 ||
            !value.TryGetProperty("direction", out var direction) || direction.ValueKind != JsonValueKind.String ||
            direction.GetString() is not ("Outgoing" or "Incoming" or "Either") ||
            !value.TryGetProperty("aggregate", out var aggregate) || aggregate.ValueKind != JsonValueKind.String ||
            aggregate.GetString() is not ("Sum" or "Average" or "Minimum" or "Maximum") ||
            !value.TryGetProperty("empty", out var empty) || empty.ValueKind != JsonValueKind.String ||
            empty.GetString() is not ("Error" or "KeepInput" or "Zero") ||
            !value.TryGetProperty("includeSelf", out var self) || self.ValueKind is not (JsonValueKind.True or JsonValueKind.False) ||
            !value.TryGetProperty("budget", out var budget) || budget.ValueKind != JsonValueKind.Number ||
            !budget.TryGetUInt64(out var b) || b is < 1 or > 65792)
            throw new InvalidDataException("Unsupported CPU Sprite topology settings.");
        return new(id, direction.GetString()!, aggregate.GetString()!, empty.GetString()!, self.GetBoolean(), b);
    }

    public static JsonElement Encode(CpuSpriteTopologySettings? settings)
    {
        var value = settings is null ? JsonSerializer.SerializeToElement<object?>(null) : JsonSerializer.SerializeToElement(new
        {
            version = 1, rendererId = settings.RendererId, source = "ParticleAlpha", destination = "SpriteInstanceAlpha",
            relation = 1, direction = settings.Direction, aggregate = settings.Aggregate, empty = settings.Empty,
            includeSelf = settings.IncludeSelf, budget = settings.Budget
        });
        _ = Parse(value);
        return value;
    }

    public static CpuSpriteTopologySettings? Read(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        NodeParameterSnapshot? parameter = null;
        if (parameters is not null)
            foreach (var item in parameters)
            {
                if (item is null) throw new InvalidDataException("Invalid CPU Sprite topology parameters.");
                if (item.Id != ParameterId) continue;
                if (parameter is not null) throw new InvalidDataException("Duplicate CPU Sprite topology parameter.");
                parameter = item;
            }
        if (parameter is null) return null;
        if (parameter.Type != ParameterType) throw new InvalidDataException("Invalid CPU Sprite topology parameter type.");
        return Parse(parameter.Value);
    }

    public static bool Contains(GraphSnapshot graph) => Visit(graph, 0);

    private static bool Visit(GraphSnapshot graph, int depth)
    {
        if (graph is null || graph.Nodes is null || depth > 12)
            throw new InvalidDataException("Invalid CPU Sprite topology graph hierarchy.");
        foreach (var node in graph.Nodes)
        {
            if (node is null) throw new InvalidDataException("Invalid CPU Sprite topology graph node.");
            if (Read(node.Parameters) is not null || node.ChildGraph is { } child && Visit(child, depth + 1))
                return true;
        }
        return false;
    }

    public static IReadOnlyList<NodeParameterSnapshot>? RemapReferences(
        IReadOnlyList<NodeParameterSnapshot>? parameters, IReadOnlyDictionary<Guid, Guid> ids)
    {
        var settings = Read(parameters);
        if (settings is null || !ids.TryGetValue(settings.RendererId, out var renderer)) return parameters;
        return parameters!.Select(parameter => parameter.Id == ParameterId
            ? parameter with { Value = Encode(settings with { RendererId = renderer }) } : parameter).ToArray();
    }

    public static void RejectUnsupported(GraphSnapshot graph)
    {
        if (Contains(graph)) throw new InvalidDataException(UnsupportedMessage);
    }
}
