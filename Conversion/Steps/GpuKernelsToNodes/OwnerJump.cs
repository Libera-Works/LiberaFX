using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>
/// The jump of the owner, which a GPU particle got by itself through five pins with names of their own. Now each value that a stage reads
/// is an input of the card, with a wire from what the old pin had, or from an Owner Discontinuity beside the card.
/// </summary>
internal static class OwnerJump
{
    private static readonly Dictionary<string, (string Name, string OldPin, string Output)> Values = new(StringComparer.Ordinal)
    {
        ["discontinuity"] = ("Jump happened", "discontinuityHappened", "active"), ["discontinuityKind"] = ("Jump kind", "discontinuityKind", "kind"),
        ["discontinuityDistance"] = ("Jump distance", "discontinuityDistance", "distance"), ["discontinuityOffset"] = ("Jump offset", "discontinuityOffset", "offset"),
        ["discontinuityDeltaRow0"] = ("Jump matrix row 0", Delta, "delta"), ["discontinuityDeltaRow1"] = ("Jump matrix row 1", Delta, "delta"),
        ["discontinuityDeltaRow2"] = ("Jump matrix row 2", Delta, "delta"), ["discontinuityDeltaRow3"] = ("Jump matrix row 3", Delta, "delta")
    };
    private const string Delta = "discontinuityDelta";

    public static string Name(string value) => Values[value].Name;

    public static Guid Input(Guid particle, string kernel, string value) => GraphLevel.NewId(GpuKernelsToNodesStep.StepId, particle, $"{kernel}:{value}");

    /// <param name="read">For each stage, the values that it reads.</param>
    public static void Wire(GraphLevel level, JsonObject card, IReadOnlyDictionary<string, HashSet<string>> read)
    {
        var id = Guid.Parse((string)card["Id"]!);
        var old = level.Connections.Where(wire => Guid.TryParse((string?)wire!["TargetNodeId"], out var target) && target == id &&
            Values.Values.Any(value => value.OldPin == (string?)wire["TargetPortId"])).Select(wire => wire!.AsObject()).ToArray();
        foreach (var wire in old) level.Connections.Remove(wire);
        var made = new Dictionary<string, JsonObject>(StringComparer.Ordinal);
        JsonObject Beside(string kind, string name, string type, int row)
        {
            if (made.TryGetValue(kind, out var known)) return known;
            var node = KernelNodes.Card(level.NewId(id, kind), kind, name, type, type == "Signal" ? "Signal" : "Parameter");
            (node["X"], node["Y"]) = (Number(card["X"]) - 320, Number(card["Y"]) + row * 170);
            level.Nodes.Add(node);
            return made[kind] = node;
        }
        (string Node, string? Pin) Source(string value)
        {
            var (_, pin, output) = Values[value];
            var given = old.FirstOrDefault(wire => (string?)wire["TargetPortId"] == pin);
            var from = given is null ? ((string)Beside("OwnerDiscontinuity", "Owner Discontinuity", "Signal", 1)["Id"]!, output) : ((string)given["SourceNodeId"]!, (string?)given["SourcePortId"]);
            if (pin != Delta) return from;
            if (!made.ContainsKey("MatrixBreak")) level.Connections.Add(KernelNodes.Wire(from.Item1, from.Item2, (string)Beside("MatrixBreak", "Jump matrix", "FloatX4", 2)["Id"]!, "matrix"));
            return ((string)made["MatrixBreak"]["Id"]!, "row" + value[^1]);
        }
        foreach (var (kernel, values) in read)
            foreach (var value in values.Order(StringComparer.Ordinal))
            {
                var (node, pin) = Source(value);
                level.Connections.Add(KernelNodes.Wire(node, pin, (string)card["Id"]!, $"cpu:{Input(id, kernel, value):D}"));
            }
    }

    private static double Number(JsonNode? value) => value is JsonValue number && number.TryGetValue<double>(out var found) ? found : 0;
}
