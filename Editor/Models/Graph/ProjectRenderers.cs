using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

/// <summary>One of a card's own parameters in the package (docs/design/project-renderers.md, section 4): numbers in Value, a string in Text.</summary>
public sealed record ProjectRendererValue(
    [property: JsonPropertyName("id")] string Id,
    [property: JsonPropertyName("type")] string Type,
    [property: JsonPropertyName("value"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] double[]? Value,
    [property: JsonPropertyName("text"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Text);

/// <summary>
/// #302: renderer cards of a project whose drawing code is the project's own. The node JSON field <c>renderer</c>
/// (<c>&lt;owner&gt;.renderers.&lt;area&gt;/&lt;name&gt;</c>) is the name the code registers under in each engine. What such a card
/// may have is checked here; the converter, the card in the editor and MCP all say the same.
/// </summary>
public static partial class ProjectRenderers
{
    // As Core reads them (Editor/Assets/Limits/Limits.json, LbLimits.generated.h).
    public const int MaximumNameBytes = 256, MaximumValues = 64, MaximumValueIdBytes = 64, MaximumTextBytes = 1024;
    public const string PositionOutput = "position";

    private static readonly HashSet<string> SortParameters =
        [ParticleSort.ParameterId, ParticleSort.MethodParameterId, ParticleSort.CellsParameterId, ParticleSort.BucketsParameterId];

    [GeneratedRegex(@"^[a-z][a-z0-9]*(_[a-z0-9]+)*\.renderers\.[a-z][a-z0-9]*(_[a-z0-9]+)*/[A-Za-z][A-Za-z0-9_]*\z")]
    private static partial Regex NamePattern();

    /// <summary>A renderer card for CPU particles or Direct Draw that is not LIBERA FX's own.</summary>
    public static bool Is(GraphNodeDefinition definition) =>
        definition.IsCpuRenderer && definition.Namespace != "LiberaFx" && !UnknownNodes.IsUnknown(definition);

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { } definition && Is(definition);

    /// <summary>The form of a name. Whether it is this project's is asked at the conversion (<see cref="Problem"/>).</summary>
    public static void ValidateName(string name)
    {
        if (name.Length > MaximumNameBytes || !NamePattern().IsMatch(name))
            throw new InvalidDataException($"\"renderer\": '{name}' is not a renderer's name (<owner>.renderers.<area>/<Name>, at most {MaximumNameBytes} characters; owner and area in lower case).");
        if (Owner(name) == ProjectOwner.Reserved)
            throw new InvalidDataException($"\"renderer\": '{name}' starts with '{ProjectOwner.Reserved}', which is LIBERA FX's own.");
    }

    private static string Owner(string name) => name[..name.IndexOf('.')];

    /// <summary>The renderer names in <paramref name="directory"/> that start with <paramref name="owner"/>: they keep the owner as it is.</summary>
    public static IEnumerable<string> Names(string directory, string? owner) =>
        GraphNodeDefinition.All.Where(item => item.Renderer is { } name && Owner(name) == owner && item.SourceFile is { } file && File.Exists(file) &&
                string.Equals(Path.GetFullPath(Path.GetDirectoryName(file)!), Path.GetFullPath(directory).TrimEnd(Path.DirectorySeparatorChar), StringComparison.OrdinalIgnoreCase))
            .Select(item => item.Renderer!).Distinct(StringComparer.Ordinal);

    /// <summary>Why no effect with this card can be converted, or null. <paramref name="owner"/>: the project's (project.lfxsettings).</summary>
    public static string? Problem(GraphNodeDefinition definition, string? owner)
    {
        if (definition.Renderer is not { } name)
            return "its definition has no \"renderer\". Add the name that the project's drawing code registers, <owner>.renderers.<area>/<Name>";
        if (string.IsNullOrEmpty(owner))
            return $"'{name}' needs the project's \"owner\" in the project settings file ('{Owner(name)}'; command line: --project <project.lfxsettings>)";
        if (Owner(name) != owner) return $"'{name}' starts with '{Owner(name)}', but the project's owner is '{owner}'";
        if (definition.RenderGraph is not { Strip: false } contract) return "its Render Graph runs for the points of a ribbon (\"strip\"), and a project's renderer gets particles";
        if (contract.Find(PositionOutput) is not { PortType: "FloatX3", Space: RenderGraphSpace.Position })
            return $"its Render Graph needs the output '{PositionOutput}' (portType FloatX3, space Position): the sorting and the bounds read it";
        if (definition.InputPorts?.FirstOrDefault(item => item.Id != RendererInputs.MaterialPort || item.PortType != "Material") is { } port)
            return $"its input port '{port.Id}' cannot reach the drawing code. Only the port '{RendererInputs.MaterialPort}' (portType Material) can; make a value per particle an output of the Render Graph, and a constant a parameter";
        if (definition.DynamicPins?.Any(pins => !pins.IsOutput) == true) return "it has dynamic input pins, which cannot reach the drawing code";
        var own = OwnParameters(definition).ToArray();
        if (own.Length > MaximumValues) return $"it has {own.Length} parameters of its own; at most {MaximumValues} reach the drawing code";
        if (own.FirstOrDefault(item => Encoding.UTF8.GetByteCount(item.Id) > MaximumValueIdBytes) is { } id) return $"the id of its parameter '{id.Id}' is longer than {MaximumValueIdBytes} bytes";
        return own.FirstOrDefault(item => PackageType(item.Type) is null) is { } odd
            ? $"its parameter '{odd.Id}' has the type {odd.Type}, which cannot reach the drawing code. Use float, int, bool, string, vector2, vector3, vector4, color or an enum" : null;
    }

    /// <summary>The card's own parameters: without those that every renderer has (Target, order, quality, bounds, sorting, material links).</summary>
    public static IEnumerable<NodeParameterDefinition> OwnParameters(GraphNodeDefinition definition) =>
        definition.Parameters.Where(item => !RendererParameters.IsReserved(item.Id) && !SortParameters.Contains(item.Id) && item.Id != ParticleMaterialBindings.ParameterId);

    private static string? PackageType(string type) => type switch
    {
        "float" or "vector2" or "vector3" or "vector4" or "color" => "float",
        "int" or "bool" or "string" => type,
        _ => type.StartsWith("enum:", StringComparison.Ordinal) ? "int" : null
    };

    /// <summary>The values of the card's own parameters for the package, in the definition's order. The definition has no <see cref="Problem"/>.</summary>
    public static ProjectRendererValue[] Values(GraphNodeSnapshot card, GraphNodeDefinition definition) =>
        OwnParameters(definition).Select(parameter =>
        {
            var value = card.Parameters?.FirstOrDefault(item => item.Id == parameter.Id)?.Value ?? parameter.DefaultValue;
            if (!NodeParameter.IsValidValue(parameter.Type, value))
                throw new InvalidDataException($"its parameter '{parameter.Id}' has a value that is no {parameter.Type}");
            var type = PackageType(parameter.Type)!;
            if (type != "string") return new ProjectRendererValue(parameter.Id, type, Numbers(value), null);
            var text = value.GetString()!;
            if (Encoding.UTF8.GetByteCount(text) > MaximumTextBytes || text.Contains('\0'))
                throw new InvalidDataException($"the text of its parameter '{parameter.Id}' must have at most {MaximumTextBytes} bytes and no NUL");
            return new ProjectRendererValue(parameter.Id, type, null, text);
        }).ToArray();

    private static double[] Numbers(JsonElement value) => value.ValueKind switch
    {
        JsonValueKind.True => [1],
        JsonValueKind.False => [0],
        JsonValueKind.Array => [.. value.EnumerateArray().Select(item => item.GetDouble())],
        _ => [value.GetDouble()]
    };
}
