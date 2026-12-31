using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>
/// The nodes that stand for the operators of an old kernel, frozen at #562: this table never follows the node list of the editor.
/// </summary>
internal static class KernelNodes
{
    /// <summary>A node with its pins in the order of the operator's inputs. <paramref name="Pins"/> are "name" or "name:type"; without a
    /// type a pin has that of the operator. <paramref name="Out"/> is the output pin; null is the pin without a name.</summary>
    internal sealed record Form(string Kind, string Name, string PortType, string[] Pins, string? Out = "value");

    internal const string EaseType = "enum:74305ac1-91b2-4c33-8d44-00000000013a";
    internal const string CompareCard = "e9778c40-209b-4ce8-918d-35c000000001", CompareOperation = "enum:e9778c40-209b-4ce8-918d-35c000000010",
        CompareMode = "enum:e9778c40-209b-4ce8-918d-35c000000011";

    internal static int Width(string type) => type switch { "Float" or "Int" or "UInt" or "Bool" => 1, "Float2" => 2, "Float3" => 3, "Float4" => 4,
        _ => throw new CouldNotConvertException($"a kernel uses the type {type}") };

    internal static string PortType(int width) => width == 1 ? "Float" : "FloatX" + width;

    internal static string Suffix(int width) => width == 1 ? "" : "Vector" + width;

    private static readonly Dictionary<string, (string Kind, string[] Pins, bool Named)> Same = new(StringComparer.Ordinal)
    {
        ["Add"] = ("Add", ["a", "b"], false), ["Sub"] = ("Subtract", ["a", "b"], false), ["Mul"] = ("Multiply", ["a", "b"], false), ["Div"] = ("Divide", ["a", "b"], false),
        ["Min"] = ("Min", ["a", "b"], true), ["Max"] = ("Max", ["a", "b"], true), ["Abs"] = ("Abs", ["a"], true), ["Normalize"] = ("Normalize", ["a"], true),
        ["Lerp"] = ("Lerp", ["a", "b", "c:1"], true)
    };

    private static readonly Dictionary<string, (string Kind, string[] Pins)> Numbers = new(StringComparer.Ordinal)
    {
        ["Sin"] = ("Sin", ["a"]), ["Cos"] = ("Cos", ["a"]), ["Pow"] = ("Pow", ["a", "b"]), ["Exp"] = ("Exp", ["a"]), ["Sqrt"] = ("Sqrt", ["a"]), ["Sign"] = ("Sign", ["a"]),
        ["Floor"] = ("Floor", ["a"]), ["Saturate"] = ("Saturate", ["a"]), ["Clamp"] = ("Clamp", ["a", "b", "c"]), ["Smoothstep"] = ("Smoothstep", ["b", "c", "a"]),
        ["Ceil"] = ("Ceil", ["a"]), ["Round"] = ("Round", ["a"]), ["Frac"] = ("Fraction", ["a"]), ["Mod"] = ("Modulo", ["a", "b"]), ["Log"] = ("Log", ["a"])
    };

    private static readonly Dictionary<string, (string Kind, int Width)> Noises = new(StringComparer.Ordinal)
    {
        ["Fbm"] = ("Fbm", 1), ["Turbulence"] = ("Turbulence", 1), ["CurlNoise"] = ("CurlNoise", 3)
    };

    /// <summary>An operator whose node takes single numbers: on a vector it stands once for each lane.</summary>
    internal static bool IsByLane(string op) => Numbers.ContainsKey(op);

    /// <summary>The node of an operator that has the same meaning, or null.</summary>
    internal static Form? Of(string op, string type, IReadOnlyList<string> inputs)
    {
        var width = Width(type);
        if (Same.TryGetValue(op, out var same))
            return new(same.Kind + Suffix(width), same.Kind, PortType(width), same.Pins, same.Named ? "value" : null);
        if (Numbers.TryGetValue(op, out var number) && width == 1) return new(number.Kind, number.Kind, "Float", number.Pins);
        if (Noises.TryGetValue(op, out var noise)) return new(noise.Kind, noise.Kind, PortType(noise.Width), ["position:3", "seed:1", "octaves:1", "gain:1"]);
        return op switch
        {
            "Dot" => new("Dot" + Suffix(Width(inputs[0])), "Dot", "Float", [$"a:{Width(inputs[0])}", $"b:{Width(inputs[0])}"]),
            "Length" => new("Length" + Suffix(Width(inputs[0])), "Length", "Float", [$"a:{Width(inputs[0])}"]),
            "Cross" => new("CrossVector3", "Cross", "FloatX3", ["a", "b"]),
            "GradientNoise3D" => new("GradientNoise", "Gradient Noise", "Float", ["position:3", "seed:1"]),
            "Compose" when width == 2 => new("ComposeVector2", "Compose Vector2", "FloatX2", ["x:1", "y:1"]),
            "Compose" when width == 3 => new("ComposeVector3", "Compose Vector3", "FloatX3", ["x:1", "y:1", "z:1"]),
            "Compose" when width == 4 => new("ComposeVector4", "Compose Vector4", "FloatX4", ["r:1", "g:1", "b:1", "a:1"]),
            _ => null
        };
    }

    /// <summary>The pin of the stage cards for an attribute that every particle can have, with its width.</summary>
    internal static readonly IReadOnlyDictionary<string, (string Pin, int Width)> Attributes = new Dictionary<string, (string, int)>(StringComparer.Ordinal)
    {
        ["Position"] = ("position", 3), ["Velocity"] = ("velocity", 3), ["Color"] = ("color", 4), ["Size"] = ("size", 2), ["Lifetime"] = ("life", 1), ["Age"] = ("age", 1),
        ["Rotation"] = ("rotation", 1), ["Seed"] = ("seed", 1), ["Orientation"] = ("orientation", 4), ["Home"] = ("home", 3), ["Target"] = ("target", 3),
        ["SourceColor"] = ("sourceColor", 4), ["TargetColor"] = ("targetColor", 4), ["InvMass"] = ("invMass", 1), ["RestScale"] = ("restScale", 1), ["Tension"] = ("tension", 1)
    };

    internal static readonly string[] Components = ["x", "y", "z", "w"];

    internal static readonly IReadOnlyDictionary<int, (string Pin, int Width)> Field = new Dictionary<int, (string, int)>
    {
        [0] = ("influence", 1), [1] = ("inside", 1), [2] = ("distance", 1), [3] = ("count", 1), [4] = ("direction", 3), [7] = ("nearest", 3), [10] = ("force", 3), [13] = ("along", 1),
        [14] = ("tangent", 3), [17] = ("captured", 1), [18] = ("sinceCaptured", 1), [19] = ("captureOrder", 1), [20] = ("velocity", 3), [23] = ("color", 4), [27] = ("channels", 4),
        [31] = ("density", 1), [32] = ("temperature", 1)
    };

    internal static readonly string[] PointColumns = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color", "Binormal", "Scale", "BoneIndices", "BoneWeights"];

    internal static readonly string[] PointDomains = ["vertex", "surface", "curve", "sweep", "uniform"];

    /// <summary>A node beside the card.</summary>
    internal static JsonObject Card(Guid id, string kind, string name, string portType, string category = "Parameter") => new()
    {
        ["Id"] = id.ToString("D"), ["Kind"] = kind, ["Name"] = name, ["X"] = 0, ["Y"] = 0, ["PortType"] = portType, ["PortCategory"] = category, ["Curve"] = null, ["ChildGraph"] = null,
        ["Parameters"] = new JsonArray(), ["GroupAsset"] = null, ["IsPolymorphic"] = false, ["GroupOverrides"] = null, ["SignalKeys"] = null, ["KindDomain"] = "Cpu"
    };

    internal static JsonObject Wire(string from, string? output, string to, string? input) =>
        new() { ["SourceNodeId"] = from, ["TargetNodeId"] = to, ["TargetPortId"] = input, ["SourcePortId"] = output };

    internal static JsonObject Parameter(string id, JsonNode value, string? type = null) => new()
    {
        ["Id"] = id, ["Type"] = type ?? (value is JsonArray list ? "vector" + list.Count : value.GetValueKind() switch
        {
            System.Text.Json.JsonValueKind.String => "string", System.Text.Json.JsonValueKind.True or System.Text.Json.JsonValueKind.False => "bool", _ => "float"
        }), ["Value"] = value
    };
}
