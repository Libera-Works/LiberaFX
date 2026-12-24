namespace LiberaFx.Models.Graph;

/// <summary>
/// How the host converts one Render Output value from LIBERA FX effect space
/// (metres, X right, Y up, Z forward) into engine space. Inputs are always
/// effect space; only outputs are converted, by the Core runtime.
/// </summary>
public enum RenderGraphSpace : byte
{
    None = 0,
    Position = 1,
    Direction = 2,
    Vector = 3,
    Length = 4
}

/// <summary>Default for an unconnected Render Output pin: one particle attribute or a constant.</summary>
public sealed record RenderGraphOutputDefault(string? Particle, double[]? Value)
{
    /// <summary>#300: a Float4 filled from four Float particle attributes (LIBERA FX's material parameters); see <see cref="ModelParticleValues"/> for the others.</summary>
    public IReadOnlyList<string>? Lanes { get; init; }
}

/// <summary>One renderer-declared Render Output slot. The order is the runtime slot order.</summary>
public sealed record RenderGraphOutputDefinition(
    string Id,
    string Name,
    string PortType,
    RenderGraphSpace Space,
    RenderGraphOutputDefault Default)
{
    public string? DisplayNameKey { get; init; }
    /// <summary>#494: with nothing connected the compiled graph has no such output at all: who never uses it pays nothing.</summary>
    public bool Optional { get; init; }
    public int Width => RenderGraphContract.Width(PortType);
}

/// <summary>
/// Declared by a renderer node definition (<c>renderGraph</c> in its JSON).
/// Every renderer that declares a contract owns a mandatory Render Graph child
/// graph; editing, compilation and Core evaluation are generic over this
/// contract, so engines only consume the evaluated output slots.
/// </summary>
public sealed record RenderGraphContract(IReadOnlyList<RenderGraphOutputDefinition> Outputs)
{
    public const int MaximumOutputs = 16;
    /// <summary>
    /// #155: the graph runs once per strip point of a ribbon (renderGraph "strip": true, the Ribbon renderers): it may
    /// read the point's Tangent, and it offers the ribbon facing presets.
    /// </summary>
    public bool Strip { get; init; }

    public static readonly IReadOnlyList<(string Id, string PortType)> ParticleAttributes =
    [
        ("position", "FloatX3"),
        ("localPosition", "FloatX3"),
        ("velocity", "FloatX3"),
        ("color", "Color"),
        ("size", "FloatX2"),
        ("age", "Float"),
        ("life", "Float"),
        ("normalizedAge", "Float"),
        ("id", "Float"),
        ("seed", "Float"),
        // #127: the roll in radians and the orientation quaternion (x, y, z, w; identity when the particle has none).
        ("rotation", "Float"),
        ("orientation", "FloatX4"),
        // #128: a ribbon point's direction along its strip (unit, effect world); only ribbon Render Graphs read it.
        ("tangent", "FloatX3")
    ];

    public static int Width(string portType) => portType switch
    {
        "Float" => 1,
        "FloatX2" => 2,
        "FloatX3" => 3,
        "FloatX4" or "Color" => 4,
        "Matrix" => 16, // row-major; only the preview's Motion graph (#187) declares one
        _ => throw new InvalidDataException($"Render Output type '{portType}' is not numeric.")
    };

    public static string? ParticleAttributeType(string id) =>
        ParticleAttributes.FirstOrDefault(item => item.Id == id).PortType;

    public RenderGraphOutputDefinition? Find(string id) => Outputs.FirstOrDefault(output => output.Id == id);

    internal static RenderGraphContract Parse(IReadOnlyList<RenderGraphOutputFile>? outputs, bool matrices = false)
    {
        if (outputs is not { Count: > 0 and <= MaximumOutputs })
        {
            throw new InvalidDataException($"A Render Graph contract declares 1..{MaximumOutputs} outputs.");
        }
        var ids = new HashSet<string>(StringComparer.Ordinal);
        var parsed = new List<RenderGraphOutputDefinition>();
        foreach (var output in outputs)
        {
            if (output is null || string.IsNullOrWhiteSpace(output.Id) || !ids.Add(output.Id) ||
                output.Id.Length > 64 || !output.Id.All(c => char.IsAsciiLetterOrDigit(c) || c == '_') ||
                string.IsNullOrWhiteSpace(output.Name) || output.PortType is null)
            {
                throw new InvalidDataException("A Render Output requires a unique identifier, name and type.");
            }
            var width = Width(output.PortType);
            if (width == 16 && !matrices)
                throw new InvalidDataException($"Render Output type '{output.PortType}' is not numeric.");
            if (!Enum.TryParse<RenderGraphSpace>(output.Space ?? "None", out var space) || !Enum.IsDefined(space))
            {
                throw new InvalidDataException($"Render Output '{output.Id}' has an unknown space.");
            }
            if (space is RenderGraphSpace.Position or RenderGraphSpace.Direction or RenderGraphSpace.Vector && width != 3 ||
                space == RenderGraphSpace.Length && width > 2)
            {
                throw new InvalidDataException($"Render Output '{output.Id}' space does not match its type.");
            }
            RenderGraphOutputDefault value;
            if (output.Default?.Particle is { } particle)
            {
                if (output.Default.Value is not null || ParticleAttributeType(particle) != output.PortType)
                {
                    throw new InvalidDataException($"Render Output '{output.Id}' default particle attribute does not match its type.");
                }
                value = new(particle, null);
            }
            else
            {
                var constant = output.Default?.Value ?? new double[width];
                if (constant.Length != width || constant.Any(item => !double.IsFinite(item)))
                {
                    throw new InvalidDataException($"Render Output '{output.Id}' default constant must have {width} finite values.");
                }
                value = new(null, constant);
            }
            if (output.Optional && value.Particle is not null)
                throw new InvalidDataException($"Render Output '{output.Id}' is optional, so its default must be a constant.");
            parsed.Add(new RenderGraphOutputDefinition(output.Id, output.Name, output.PortType, space, value)
            {
                DisplayNameKey = output.DisplayNameKey,
                Optional = output.Optional
            });
        }
        return new RenderGraphContract(parsed.AsReadOnly());
    }

    internal sealed class RenderGraphFile
    {
        public bool Strip { get; set; }
        public List<RenderGraphOutputFile>? Outputs { get; set; }
    }

    internal sealed class RenderGraphOutputFile
    {
        public string? Id { get; set; }
        public string? Name { get; set; }
        public string? DisplayNameKey { get; set; }
        public string? PortType { get; set; }
        public string? Space { get; set; }
        public bool Optional { get; set; }
        public RenderGraphDefaultFile? Default { get; set; }
    }

    internal sealed class RenderGraphDefaultFile
    {
        public string? Particle { get; set; }
        public double[]? Value { get; set; }
    }
}
