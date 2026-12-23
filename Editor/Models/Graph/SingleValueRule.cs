using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #357: when an output of an image node is a single value: the same number in all four channels by how it is made, not
/// because its pixels happen to be equal. An output of the node file says it as "singleValue": "always", "never", "values"
/// (when every colour set in the node has four equal channels and a particle parameter is one number wide), or the ids of
/// the inputs that must all be single values. Every port is a FloatX4, so the port types cannot tell.
/// </summary>
public sealed record SingleValueRule(bool Always, bool ByValues, IReadOnlyList<string> Inputs)
{
    private static readonly string[] Channels = ["Red", "Green", "Blue", "Alpha"];

    internal static SingleValueRule? Parse(JsonElement json, IEnumerable<string?>? inputs)
    {
        if (json.ValueKind == JsonValueKind.Undefined) return null;
        if (json.ValueKind == JsonValueKind.String && json.GetString() is "always" or "never" or "values")
            return new(json.GetString() == "always", json.GetString() == "values", []);
        if (json.ValueKind == JsonValueKind.Array && json.GetArrayLength() > 0 && json.EnumerateArray().All(item => item.ValueKind == JsonValueKind.String) &&
            json.EnumerateArray().Select(item => item.GetString()!).ToArray() is var ids && ids.All(id => inputs?.Contains(id) == true))
            return new(false, false, ids);
        throw new InvalidDataException("singleValue of an output must be always, never, values or a list of the node's inputs.");
    }

    /// <summary>Whether the result of a Texture or Material is a single value.</summary>
    public static bool Shows(ProceduralRecipe recipe)
    {
        if (recipe.OutputChannels is not null) return false;
        var known = new Dictionary<uint, bool>();
        return Is(recipe.OutputRegister);

        // An input without a wire reads the UV, which is not one number.
        bool Is(uint source)
        {
            var row = (int)PixelSource.Row(source);
            if (row < 1 || row > recipe.Operations.Length) return false;
            if (known.TryGetValue(source, out var answer)) return answer;
            known[source] = false;
            var op = recipe.Operations[row - 1];
            var outputs = PixelSource.Outputs(op.Kind);
            if (PixelSource.Output(source) >= outputs.Count || outputs[PixelSource.Output(source)].SingleValue is not { } rule) return false;
            if (rule.Inputs.Count == 0) return known[source] = rule.Always || rule.ByValues && HasEqualChannels(op);
            var ports = GraphNodeDefinition.Find(new("Image" + ProceduralResourceSchema.PixelNames[op.Kind]))!.InputPorts!;
            return known[source] = rule.Inputs.Select(id => ports.TakeWhile(port => port.Id != id).Count()).All(input =>
                ProceduralResourceSchema.PixelWire(op, input) is var wire && (wire == 0 ? PictureCards.InputValue(op.Kind, input) >= 0 : Is(wire)));
        }
    }

    // A colour is four values named ...Red, ...Green, ...Blue and ...Alpha. A pin can give one of them another value.
    private static bool HasEqualChannels(ProceduralPixelOperation op)
    {
        if (op.ParameterWidth != 1 || op.Keys?.Any(key => key.Red != key.Green || key.Red != key.Blue || key.Red != key.Alpha) == true) return false;
        var colours = new Dictionary<string, float>();
        for (var index = 0; index < op.Values.Length; index++)
        {
            if (ProceduralResourceSchema.PixelParameterName((int)op.Kind, index) is not { } name ||
                Channels.FirstOrDefault(channel => name.EndsWith(channel, StringComparison.Ordinal)) is not { } channel) continue;
            if ((op.Exposed >> index & 1) != 0 || !colours.TryAdd(name[..^channel.Length], op.Values[index]) && colours[name[..^channel.Length]] != op.Values[index]) return false;
        }
        return true;
    }
}
