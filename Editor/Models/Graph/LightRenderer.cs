using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #150 the Light Renderer (docs/site/light-renderer.md): particles light the scene around them. Its Render Graph gives each
/// a position, color (alpha multiplies), brightness (1 lights a white matte surface at one metre to white) and radius in
/// metres. A fake light is drawn over the picture, an engine light is a real light of the engine; where a renderer cannot
/// draw the fake one, the card makes engine lights. It takes no material.
/// </summary>
public static class LightRenderer
{
    public const string TypeName = "CpuParticleLightRenderer", GpuTypeName = "GpuParticleLightRenderer";
    public const string TypeParameter = "lightType", MaximumParameter = "maxLights";
    public const string Fake = "fake", Engine = "engine";
    /// <summary>How many particles of one card may be engine lights at once.</summary>
    public const int DefaultMaximum = 8, MaximumLights = 4096;

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName is TypeName or GpuTypeName;

    /// <summary>The card's settings; throws when a value is not allowed.</summary>
    public static (string Type, int Maximum) Read(GraphNodeSnapshot card)
    {
        JsonElement? Value(string id) => card.Parameters?.FirstOrDefault(item => item.Id == id)?.Value;
        var type = Value(TypeParameter) is { ValueKind: JsonValueKind.String } text ? text.GetString()! : Fake;
        if (type is not (Fake or Engine))
            throw new InvalidDataException($"Light renderer '{card.Name}': Light type must be '{Fake}' or '{Engine}', not '{type}'.");
        var maximum = Value(MaximumParameter) is { ValueKind: JsonValueKind.Number } number
            ? number.TryGetInt32(out var whole) ? whole : 0 : DefaultMaximum;
        if (maximum is < 1 or > MaximumLights)
            throw new InvalidDataException($"Light renderer '{card.Name}': Engine lights at once must be a whole number from 1 to {MaximumLights}.");
        return (type, maximum);
    }
}
