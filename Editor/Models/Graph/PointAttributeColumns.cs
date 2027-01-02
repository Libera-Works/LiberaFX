using System.Text.Json;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

/// <summary>
/// User attribute columns of a Point Set (#107, docs/design/point-sets-attributes.md). A Point Attributes card
/// declares them on its Render Output as text ("Size:Float, Tint:Float3"); each becomes a Render Output pin of the
/// card's value graph and a column of the Point Set, read by name with Read Point Attribute (CPU and GPU particles).
/// Columns are numbered per scope: user column k is runtime attribute <see cref="FirstColumn"/> + k.
/// </summary>
public static partial class PointAttributeColumns
{
    public const string Parameter = "pointAttributes";
    public const string PinPrefix = "attr_";
    // Runtime attribute numbers 0..7 are the built-in columns (Position … Color, Binormal, Scale), 8 and 9 the bones of a skin.
    public const int FirstColumn = LiberaFx.Converter.Gpu.GpuPointSets.FirstUserColumn;
    /// <summary>The numbers that the runtime has for the columns of an effect (Core kLbMaxUserColumns). A column costs 16 bytes a point.</summary>
    public const int MaximumColumns = LiberaFx.Converter.Gpu.GpuPointSets.MaximumUserColumns;
    /// <summary>The name of a Render Output pin in the runtime has 63 letters (Core RenderGraphOutput::id), and the pin is <see cref="PinPrefix"/> and the name.</summary>
    public const int MaximumNameLength = 63 - 5;

    public static IReadOnlyList<string> BuiltIn { get; } = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color", "Binormal", "Scale"];
    public static IReadOnlyList<string> Types { get; } = ["Float", "Float2", "Float3", "Float4"];

    public sealed record Column(string Name, int Width)
    {
        public string PortType => PortTypeOf(Width);
        public string Type => Types[Width - 1];
        public string PinId => PinPrefix + Name;
    }

    public static string PortTypeOf(int width) => width switch
    {
        1 => "Float", 2 => "FloatX2", 3 => "FloatX3", 4 => "FloatX4",
        _ => throw new InvalidDataException($"An attribute has 1 to 4 lanes, not {width}.")
    };

    // Float, Float2..Float4, and the port names FloatX2..FloatX4, Vector2..Vector4.
    public static int WidthOf(string type) => type.Trim() switch
    {
        "Float" or "float" => 1,
        "Float2" or "FloatX2" or "Vector2" => 2,
        "Float3" or "FloatX3" or "Vector3" => 3,
        "Float4" or "FloatX4" or "Vector4" => 4,
        var other => throw new InvalidDataException($"Attribute type '{other}' is not Float, Float2, Float3 or Float4.")
    };

    [GeneratedRegex("^[A-Za-z_][A-Za-z0-9_]*$")]
    private static partial Regex NamePattern();

    /// <summary>A name that a user column can have: letters, digits and _, not starting with a digit, and no built-in attribute.</summary>
    public static bool IsName(string name) => name.Length is > 0 and <= MaximumNameLength && NamePattern().IsMatch(name) && !name.EndsWith('\n') && !IsBuiltIn(name);

    public static bool IsBuiltIn(string name) => BuiltIn.Contains(name, StringComparer.Ordinal);

    /// <summary>Parses "Name:Type, …" (a missing type is Float). Throws with a readable message.</summary>
    public static IReadOnlyList<Column> Parse(string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return [];
        var columns = new List<Column>();
        foreach (var entry in text.Split([',', ';', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var colon = entry.IndexOf(':');
            var name = (colon < 0 ? entry : entry[..colon]).Trim();
            var width = colon < 0 ? 1 : WidthOf(entry[(colon + 1)..]);
            if (name.Length > MaximumNameLength)
                throw new InvalidDataException($"Attribute name '{name}' has {name.Length} letters; a name can have {MaximumNameLength}.");
            if (name.Length == 0 || !NamePattern().IsMatch(name))
                throw new InvalidDataException($"Attribute name '{name}' must start with a letter or _ and use only letters, digits and _.");
            if (IsBuiltIn(name))
                throw new InvalidDataException($"'{name}' is a built-in attribute; give your attribute another name.");
            if (columns.Any(column => column.Name == name))
                throw new InvalidDataException($"Attribute '{name}' is declared twice.");
            columns.Add(new Column(name, width));
        }
        return columns;
    }

    /// <summary>Like <see cref="Parse"/>, but an invalid text gives no columns (for the editor's pins).</summary>
    public static IReadOnlyList<Column> TryParse(string? text)
    {
        try { return Parse(text); }
        catch (InvalidDataException) { return []; }
    }

    public static string Text(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == Parameter)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() ?? "" : "";

    /// <summary>The columns a Point Attributes card declares on its graph's Render Output.</summary>
    public static IReadOnlyList<Column> Of(GraphNodeSnapshot owner) =>
        owner.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind) is { } output
            ? Parse(Text(output.Parameters)) : [];

    public static RenderGraphOutputDefinition Slot(Column column) =>
        new(column.PinId, column.Name, column.PortType, RenderGraphSpace.None, new RenderGraphOutputDefault(null, new double[column.Width]));
}
