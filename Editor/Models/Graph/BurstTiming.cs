using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#346: when a Burst of an Emission sends its particles (Delay, Interval, Repeats), and how long an Emitter Rate goes on (Duration).</summary>
public readonly record struct BurstTiming(double DelaySeconds, double IntervalSeconds, int Count)
{
    public const string Delay = "delay", Interval = "interval", Repeats = "repeats", Duration = "duration";
    /// <summary>The most bursts of one Signal.</summary>
    public const int MaximumRepeats = 1000;

    /// <summary>One burst, at the moment of the Signal.</summary>
    public bool IsPlain => DelaySeconds == 0 && Count == 1;

    /// <summary>The times of a Burst; null for another node. A wrong number is the nearest right one; <see cref="Validate"/> refuses it.</summary>
    public static BurstTiming? Of(GraphNodeSnapshot node) => !GraphLogicalSchema.IsEmissionBurst(node.Kind) ? null
        : new(Number(node, Delay), Number(node, Interval), (int)Number(node, Repeats));

    /// <summary>The Duration of an Emitter Rate; 0: without an end, and for every other node.</summary>
    public static double DurationOf(GraphNodeSnapshot node) => node.Kind.Value == "EmitterRate" ? Number(node, Duration) : 0;

    /// <summary>Throws InvalidDataException when a time cannot be played.</summary>
    public static void Validate(GraphNodeSnapshot node)
    {
        foreach (var id in GraphLogicalSchema.IsEmissionBurst(node.Kind) ? [Delay, Interval, Repeats] : node.Kind.Value == "EmitterRate" ? [Duration] : Array.Empty<string>())
            if (Value(node, id) is { } value && value != Number(node, id))
                throw new InvalidDataException(id == Repeats ? $"'{node.Name}': Repeats must be a whole number from 1 to {MaximumRepeats}."
                    : $"'{node.Name}': {char.ToUpperInvariant(id[0])}{id[1..]} must be a number of seconds, 0 or more.");
    }

    public static bool IsTiming(string parameter) => parameter is Delay or Interval or Repeats;

    private static double? Value(GraphNodeSnapshot node, string id) =>
        (node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == id)?.DefaultValue) is
            { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;

    private static double Number(GraphNodeSnapshot node, string id)
    {
        var least = id == Repeats ? 1 : 0;
        var value = Value(node, id) ?? least;
        if (double.IsNaN(value)) return least;
        return id == Repeats ? Math.Clamp(Math.Truncate(value), least, MaximumRepeats) : Math.Clamp(value, least, float.MaxValue);
    }
}
