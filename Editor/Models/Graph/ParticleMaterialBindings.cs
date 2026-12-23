using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>Renderer-local links. Operation IDs survive parameter renames.</summary>
public sealed record ParticleMaterialBinding(Guid ParameterId, string Attribute, int Slot = 0,
    string Components = "X", string? RendererId = null);

public sealed record ParticleMaterialParameter(Guid Id, string Name, int Width);
public sealed record ParticleMaterialCustomSource(string Attribute, int Slot, int Width, string Label, int ScalarKind = 0);

public static class ParticleMaterialBindings
{
    /// <summary>How a link names an attribute of a GPU Particle: by its key, which a rename keeps.</summary>
    public static string GpuAttribute(LiberaFx.Converter.Gpu.AttributeDeclaration attribute) =>
        $"GpuCustom:{LiberaFx.Converter.Gpu.ParticleAbi.AttributeKey(attribute):N}";

    /// <summary>The named attributes of a GPU program as material sources, at their places in the compiled particle.</summary>
    public static ParticleMaterialCustomSource[] GpuSources(LiberaFx.Converter.Gpu.GpuProgram program) =>
        GpuSources(program.Attributes, LiberaFx.Converter.Gpu.GpuStoredAttributes.Of(program));

    private static ParticleMaterialCustomSource[] GpuSources(IReadOnlyList<LiberaFx.Converter.Gpu.AttributeDeclaration> attributes,
        IReadOnlyList<LiberaFx.Converter.Gpu.AttributeDeclaration> stored)
    {
        var layout = LiberaFx.Converter.Gpu.ParticleAbi.ComputeExtendedLayout(stored);
        // #225: the words after a particle's last one read 0 in every engine's material, as an attribute that nothing writes does.
        // Custom0 to Custom2 are words 0 to 2 until they leave the fixed list.
        int Place(string id) => LiberaFx.Converter.Gpu.ParticleAbi.IsBuiltinAttribute(id) ? id[^1] - '0'
            : 3 + (layout.Offsets.TryGetValue(id, out var place) ? place.FloatOffset : layout.FloatStride);
        return attributes.Where(a => RenderParticleCustomSchema.IsNamed(a.Id)).Select(a => new ParticleMaterialCustomSource(
            GpuAttribute(a), Place(a.Id),
            LiberaFx.Converter.Gpu.ParticleAbi.FloatComponentCount(a.Type), a.Id, (int)a.Type <= 3 ? (int)a.Type : 0)).ToArray();
    }
    /// <summary>#359: the custom attributes of a CPU particle, at their places among its custom channels.</summary>
    public static ParticleMaterialCustomSource[] CpuSources(IReadOnlyList<NodeParameterSnapshot>? particle)
    {
        var layout = ParticleAttributeSchema.Layout(ParticleAttributeSchema.Read(particle)).Places;
        return [.. layout.Select(item => new ParticleMaterialCustomSource(ParticleAttributeSchema.PinId(item.Key), item.Value.Slot, VariableSchema.Width(item.Value.Type), item.Key))];
    }

    /// <summary>#359: a link of a CPU renderer as the compiler uses it: a custom channel instead of the attribute's name.</summary>
    public static ParticleMaterialBinding ResolveCpuSource(string renderer, ParticleMaterialBinding link, IReadOnlyList<ParticleMaterialCustomSource> sources)
    {
        if (link.Attribute == "Custom")
            throw new InvalidDataException($"'{renderer}': a material link names a custom number, not an attribute. " + RenderParticleCustomSchema.OldNumber);
        if (ParticleAttributeSchema.NameIn(link.Attribute) is not { } name) return link;
        var source = sources.FirstOrDefault(item => item.Attribute == link.Attribute) ??
            throw new InvalidDataException($"'{renderer}': a material link names the custom attribute '{name}', which its CPU particle does not have. Choose another value under Particle values → Material.");
        if (link.Components is null || link.Components.Any(lane => "XYZW".IndexOf(lane) < 0 || "XYZW".IndexOf(lane) >= source.Width))
            throw new InvalidDataException($"'{renderer}': the custom attribute '{name}' has {source.Width} value{(source.Width == 1 ? "" : "s")} now. Choose the components of its material link again.");
        return link with { Attribute = "Custom", Slot = source.Slot };
    }

    /// <summary>#341: the ones a Ribbon card can read: a GPU strip point carries Custom0 to Custom2 of its particle.</summary>
    public static ParticleMaterialCustomSource[] GpuRibbonSources(LiberaFx.Converter.Gpu.GpuProgram program) =>
        GpuSources(program).Where(source => source.Slot < 3).ToArray();

    public static ParticleMaterialBinding ResolveGpuSource(ParticleMaterialBinding binding, IReadOnlyList<ParticleMaterialCustomSource> sources)
    {
        if (binding.Attribute?.StartsWith("GpuCustom:", StringComparison.Ordinal) != true) return binding;
        var source = sources.SingleOrDefault(s => s.Attribute == binding.Attribute)
            ?? throw new InvalidDataException("A linked GPU custom attribute was removed. Clear its renderer link.");
        if (binding.Components is null || binding.Components.Any(c => "XYZW".IndexOf(c) < 0 || "XYZW".IndexOf(c) >= source.Width))
            throw new InvalidDataException("A linked GPU custom attribute changed type. Review its component selection.");
        return binding with { Slot = source.Slot };
    }

    /// <summary>The attribute a material parameter without a link reads on a GPU renderer: the one with the parameter's name
    /// and number of values (#225). Null when there is none.</summary>
    public static ParticleMaterialCustomSource? GpuAttribute(string name, int width, IReadOnlyList<ParticleMaterialCustomSource> sources) =>
        sources.FirstOrDefault(source => source.Label == name && source.Width == width);

    /// <summary>The links a GPU renderer compiles with: the saved ones, and one by name for each parameter the material reads
    /// without a link. A parameter that finds no attribute is refused; it never reads a value by its number.</summary>
    public static IReadOnlyList<ParticleMaterialBinding> GpuLinks(string renderer, ProceduralRecipe material,
        IReadOnlyList<ParticleMaterialBinding> saved, IReadOnlyList<ParticleMaterialCustomSource> sources)
    {
        var links = saved.ToList();
        foreach (var parameter in Parameters(material).Where(parameter => saved.All(link => link.ParameterId != parameter.Id)).DistinctBy(parameter => parameter.Id))
        {
            var source = GpuAttribute(parameter.Name, parameter.Width, sources) ?? throw new InvalidDataException(
                $"'{renderer}': the material parameter '{parameter.Name}' ({Values(parameter.Width)}) has no link, and the GPU Particle has " +
                (sources.FirstOrDefault(item => item.Label == parameter.Name) is { } other ? $"'{other.Label}' with {Values(other.Width)}" : "no attribute of that name") +
                ". Choose a value for it under Particle values → Material, or add the attribute.");
            links.Add(new(parameter.Id, source.Attribute, source.Slot, "XYZW"[..parameter.Width]));
        }
        return links;
        static string Values(int width) => width == 1 ? "1 value" : $"{width} values";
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

    internal static JsonElement WriteAll(IReadOnlyList<ParticleMaterialBinding> bindings) => JsonSerializer.SerializeToElement(JsonSerializer.Serialize(bindings, Json));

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
        if (gpu && binding.Attribute == "Custom")
            throw new InvalidDataException("A material link of a GPU renderer names an attribute of the GPU Particle: choose one. " + RenderParticleCustomSchema.OldNumber);
        return result;
    }
}
