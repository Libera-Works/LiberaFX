using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>Renderer-local links. Operation IDs survive parameter renames.</summary>
public sealed record ParticleMaterialBinding(Guid ParameterId, string Attribute, int Slot = 0,
    string Components = "X", string? RendererId = null);

public sealed record ParticleMaterialParameter(Guid Id, string Name, int Width);

public static class ParticleMaterialBindings
{
    public const string ParameterId = "particleMaterialBindings";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    public static IReadOnlyList<ParticleMaterialBinding> Read(IReadOnlyList<NodeParameterSnapshot>? parameters,
        string? rendererId = null)
    {
        var value = parameters?.FirstOrDefault(p => p.Id == ParameterId)?.Value;
        if (value is null || value.Value.ValueKind == JsonValueKind.Null) return [];
        if (value.Value.ValueKind != JsonValueKind.String) throw new InvalidDataException("Invalid particle material bindings.");
        var text = value.Value.GetString();
        if (string.IsNullOrEmpty(text)) return [];
        if (text.Length > 65536) throw new InvalidDataException("Particle material bindings exceed 64 KiB.");
        var result = JsonSerializer.Deserialize<ParticleMaterialBinding[]>(text, Json)
            ?? throw new InvalidDataException("Invalid particle material bindings.");
        if (result.Length > 512 || result.Any(b => b is null || b.ParameterId == Guid.Empty) ||
            result.GroupBy(b => (b.RendererId, b.ParameterId)).Any(g => g.Count() != 1))
            throw new InvalidDataException("Particle material bindings must have unique parameter IDs per renderer.");
        return result.Where(b => b.RendererId == rendererId).ToArray();
    }

    public static JsonElement Write(IReadOnlyList<NodeParameterSnapshot>? parameters,
        IReadOnlyList<ParticleMaterialBinding> bindings, string? rendererId = null)
    {
        var all = new List<ParticleMaterialBinding>();
        var value = parameters?.FirstOrDefault(p => p.Id == ParameterId)?.Value;
        if (value is { ValueKind: JsonValueKind.String } raw && !string.IsNullOrEmpty(raw.GetString()))
            all.AddRange((JsonSerializer.Deserialize<ParticleMaterialBinding[]>(raw.GetString()!, Json) ?? [])
                .Where(b => b.RendererId != rendererId));
        all.AddRange(bindings.Select(b => b with { RendererId = rendererId }));
        return JsonSerializer.SerializeToElement(JsonSerializer.Serialize(all, Json));
    }

    public static ParticleMaterialParameter[] Parameters(ProceduralRecipe recipe) => recipe.Operations
        .Where(op => op.Kind == 38).GroupBy(op => op.ParameterName, StringComparer.Ordinal)
        .Select(group => new ParticleMaterialParameter(group.First().Id, group.Key!, group.First().ParameterWidth)).ToArray();

    public static int[] Channels(ParticleMaterialBinding binding, int width, bool gpu = false)
    {
        if (width is < 1 or > 4 || binding.Components is null || binding.Components.Length != width)
            throw new InvalidDataException("Select one source component per material value component.");
        var (start, count) = binding.Attribute switch
        {
            "NormalizedAge" => (0, 1), "Age" => (1, 1), "Life" => (2, 1), "Seed" => (3, 1),
            "Color" => (4, 4), "Custom" when binding.Slot is >= 0 and < 16 => (8 + binding.Slot, Math.Min(4, 16 - binding.Slot)),
            _ => throw new InvalidDataException("Unknown particle material source attribute.")
        };
        var indices = binding.Components.Select(c => "XYZW".IndexOf(c)).ToArray();
        if (indices.Any(c => c < 0 || c >= count)) throw new InvalidDataException("Particle material source component is out of range.");
        var result = indices.Select(c => start + c).ToArray();
        if (gpu && result.Any(c => c > 10))
            throw new InvalidDataException("GPU material links support the built-in Custom0, Custom1 and Custom2 attributes.");
        return result;
    }
}
