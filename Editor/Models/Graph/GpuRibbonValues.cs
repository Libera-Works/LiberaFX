using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>One lane of a GPU ribbon's points: the packet slot of an attribute (or of one word of it) and its scalar type.</summary>
public sealed record GpuPointValue(int Slot, int Type)
{
    /// <summary>Where a component of a named attribute is in the compiled particle.</summary>
    public static GpuPointValue Of(GpuParticleRecord stored, string name, int component) =>
        stored.Named.TryGetValue(name, out var place)
            ? new((int)GpuParticleLayout.NamedSlot + place.Word + component, place.Type <= GpuType.Bool ? (int)place.Type : (int)GpuType.Float)
            : new(GpuRibbonValues.NotStored, (int)GpuType.Float);
}

/// <summary>
/// #225, #507: the attributes of the particles that the points of a GPU ribbon carry (GpuShared/RibbonPointValues.lsl), a lane for
/// each number: those its Procedural Material reads, and behind them those its Render Graph reads. The topology kernels write
/// them as floats; the material reads lane n as its channel 8 + n, the Render Graph as the attribute word n.
/// </summary>
public sealed class GpuRibbonValues
{
    /// <summary>The custom channels of the pixel program: as many as a CPU ribbon's points carry.</summary>
    public const int Maximum = 16;
    /// <summary>The slot of an attribute that nothing writes: it has no word, and its lane is 0.</summary>
    public const int NotStored = 65535;
    private readonly string _ribbon;
    private readonly List<GpuPointValue> _lanes = [];

    private GpuRibbonValues(string ribbon, GpuProgram program)
    {
        (_ribbon, Program) = (ribbon, program);
        Stored = GpuStoredAttributes.Of(program);
    }

    public GpuProgram Program { get; }
    public GpuParticleRecord Stored { get; }
    public IReadOnlyList<GpuPointValue> Lanes => _lanes;
    /// <summary>The float4 rows behind each point of the ribbon because of these lanes (gpu::gpuPointValueRows).</summary>
    public int Rows => _lanes.Count == 0 ? 0 : 1 + (_lanes.Count + 3) / 4;
    /// <summary>The links the material is compiled with: the saved ones, and one by name for each parameter without one.</summary>
    public IReadOnlyList<ParticleMaterialBinding> Links { get; private set; } = [];
    /// <summary>The place each material lane has among the particle's sources (<see cref="ParticleMaterialCustomSource.Slot"/>).</summary>
    public IReadOnlyList<int> MaterialSlots { get; private set; } = [];

    /// <param name="material">What the material on the card's Material pin reads, or null when it is no Procedural Material.</param>
    public static GpuRibbonValues Of(GraphNodeSnapshot card, ProceduralRecipe? material, GpuProgram program)
    {
        var values = new GpuRibbonValues(card.Name, program);
        if (material is null) return values;
        var sources = ParticleMaterialBindings.GpuSources(program);
        values.Links = ParticleMaterialBindings.GpuLinks(card.Name, material, ParticleMaterialBindings.Read(card.Parameters), sources);
        var slots = new List<int>();
        foreach (var op in material.Operations.Where(op => op.Kind == 38).DistinctBy(op => op.Link))
        {
            ParticleMaterialBinding link;
            try { link = ParticleMaterialBindings.ResolveGpuSource(values.Links.Single(item => item.ParameterId == op.Link), sources); }
            catch (InvalidDataException error) { throw new InvalidDataException($"Ribbon renderer '{card.Name}', '{op.ParameterName}': {error.Message}", error); }
            foreach (var channel in ParticleMaterialBindings.Channels(link, op.ParameterWidth, gpu: true).Where(channel => channel >= 8))
            {
                if (slots.Contains(channel - 8)) continue;
                var source = sources.FirstOrDefault(item => item.Attribute == link.Attribute)
                    ?? throw new InvalidDataException($"Ribbon renderer '{card.Name}': '{op.ParameterName}' is linked to '{link.Attribute}', which a ribbon of GPU particles does not have. Choose another value for it.");
                values.Add(source.Label, channel - 8 - source.Slot);
                slots.Add(channel - 8);
            }
        }
        values.MaterialSlots = slots;
        return values;
    }

    /// <summary>The lane of a component of an attribute, for the Render Graph.</summary>
    public int Lane(AttributeDeclaration attribute, int component)
    {
        var value = GpuPointValue.Of(Stored, attribute.Id, component);
        var lane = _lanes.IndexOf(value);
        return lane >= 0 ? lane : Add(attribute.Id, component);
    }

    private int Add(string name, int component)
    {
        if (_lanes.Count == Maximum)
            throw new InvalidDataException($"Ribbon renderer '{_ribbon}': the material and the Render Graph of a ribbon of GPU particles read at most {Maximum} numbers of the particle's attributes together. Read fewer.");
        _lanes.Add(GpuPointValue.Of(Stored, name, component));
        return _lanes.Count - 1;
    }
}
