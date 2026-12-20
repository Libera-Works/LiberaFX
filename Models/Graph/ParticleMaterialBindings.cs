using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>Renderer-local links. Operation IDs survive parameter renames.</summary>
public sealed record ParticleMaterialBinding(Guid ParameterId, string Attribute, int Slot = 0,
    string Components = "X", string? RendererId = null);

public sealed record ParticleMaterialParameter(Guid Id, string Name, int Width);
public sealed record ParticleMaterialCustomSource(string Attribute, int Slot, int Width, string Label, int ScalarKind = 0);

public static class ParticleMaterialBindings
{
    /// <summary>The named attributes of a GPU program as material sources, at their places in the compiled particle.</summary>
    public static ParticleMaterialCustomSource[] GpuSources(LiberaFx.Converter.Gpu.GpuProgram program) =>
        GpuSources(program.Attributes, LiberaFx.Converter.Gpu.GpuStoredAttributes.Of(program));

    private static ParticleMaterialCustomSource[] GpuSources(IReadOnlyList<LiberaFx.Converter.Gpu.AttributeDeclaration> attributes,
        IReadOnlyList<LiberaFx.Converter.Gpu.AttributeDeclaration> stored)
    {
        var layout = LiberaFx.Converter.Gpu.ParticleAbi.ComputeExtendedLayout(stored);
        // #225: the words after a particle's last one read 0 in every engine's material, as an attribute that nothing writes does.
        int Offset(string id) => layout.Offsets.TryGetValue(id, out var place) ? place.FloatOffset : layout.FloatStride;
        return attributes.Where(a => !LiberaFx.Converter.Gpu.ParticleAbi.IsBuiltinAttribute(a.Id)).Select(a => new ParticleMaterialCustomSource(
            $"GpuCustom:{LiberaFx.Converter.Gpu.ParticleAbi.AttributeKey(a):N}", 3 + Offset(a.Id),
            LiberaFx.Converter.Gpu.ParticleAbi.FloatComponentCount(a.Type), a.Id, (int)a.Type <= 3 ? (int)a.Type : 0)).ToArray();
    }
    public static ParticleMaterialBinding ResolveGpuSource(ParticleMaterialBinding binding, IReadOnlyList<ParticleMaterialCustomSource> sources)
    {
        if (binding.Attribute?.StartsWith("GpuCustom:", StringComparison.Ordinal) != true) return binding;
        var source = sources.SingleOrDefault(s => s.Attribute == binding.Attribute)
            ?? throw new InvalidDataException("A linked GPU custom attribute was removed. Clear its renderer link.");
        if (binding.Components is null || binding.Components.Any(c => "XYZW".IndexOf(c) < 0 || "XYZW".IndexOf(c) >= source.Width))
            throw new InvalidDataException("A linked GPU custom attribute changed type. Review its component selection.");
        return binding with { Slot = source.Slot };
    }
    public const string ParameterId = "particleMaterialBindings";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    public static IReadOnlyList<ParticleMaterialBinding> Read(IReadOnlyList<NodeParameterSnapshot>? parameters,
        string? rendererId = null)
        => ReadAll(parameters).Where(b => b.RendererId == rendererId).ToArray();

    public static IReadOnlyList<ParticleMaterialBinding> ReadAll(IReadOnlyList<NodeParameterSnapshot>? parameters)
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
        return result;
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

    /// <summary>The particle parameters of a Procedural Material, also when its graph cannot compile at the moment.</summary>
    public static ParticleMaterialParameter[] Parameters(GraphNodeSnapshot material) => Parameters(material.ChildGraph is { } child
        ? new ProceduralRecipe { Operations = ProceduralPixelGraph.PinOperations(child).ToArray() } : ProceduralResourceSchema.ReadEffective(material));

    public static ParticleMaterialParameter[] Parameters(ProceduralRecipe recipe) => recipe.Operations
        .Where(op => op.Kind == 38)
        .Select(op => new ParticleMaterialParameter(op.Link, op.ParameterName!, op.ParameterWidth)).ToArray();

    public static int[] Channels(ParticleMaterialBinding binding, int width, bool gpu = false)
    {
        if (width is < 1 or > 4 || binding.Components is null || binding.Components.Length != width)
            throw new InvalidDataException("Select one source component per material value component.");
        var (start, count) = binding.Attribute switch
        {
            "NormalizedAge" => (0, 1), "Age" => (1, 1), "Life" => (2, 1), "Seed" => (3, 1),
            "Color" => (4, 4),
            var name when TopologyOutputCatalog.TryResolve(name, out var topoOut)
                => (8 + TopologyOutputCatalog.VirtualSlotBase + topoOut!.SlotOffset, 1),
            var name when (name == "Custom" || name?.StartsWith("GpuCustom:", StringComparison.Ordinal) == true) && binding.Slot is >= 0 and < 1000000
                => (8 + binding.Slot, Math.Min(4, 1000000 - binding.Slot)),
            _ => throw new InvalidDataException("Unknown particle material source attribute.")
        };
        var indices = binding.Components.Select(c => "XYZW".IndexOf(c)).ToArray();
        if (indices.Any(c => c < 0 || c >= count)) throw new InvalidDataException("Particle material source component is out of range.");
        var result = indices.Select(c => start + c).ToArray();
        if (gpu && binding.Attribute == "Custom" && result.Any(c => c > 10))
            throw new InvalidDataException("GPU material links support the built-in Custom0, Custom1 and Custom2 attributes.");
        return result;
    }
}
