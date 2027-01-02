namespace LiberaFx.Models.Graph;

/// <summary>#651 What a Fill node sets: a surface inside the lines of a Point Set (MeshRule in LbGeometryPlan.h, docs/design/fill.md).</summary>
public sealed record GeometryFill
{
    /// <summary>The choices of Holes: an inner line of the other direction makes a hole, as in a font, or every inner line.</summary>
    public static readonly string[] HoleRules = ["byDirection", "everyInnerLine"];
    private const float MinimumLength = 1e-5f, MaximumLength = 10000; // kLbMinimumFillLength

    public bool EveryInnerLine { get; init; }
    /// <summary>How far the edge may lie beside the line, in metres.</summary>
    public float Precision { get; init; } = .002f;
    /// <summary>Points inside too, about <see cref="Distance"/> from each other.</summary>
    public bool InnerPoints { get; init; }
    public float Distance { get; init; } = .05f;
    public bool Flipped { get; init; }

    /// <summary>MeshRule::distance.</summary>
    internal float RuleDistance => InnerPoints ? Distance : 0;

    internal void Validate(string name)
    {
        if (Precision is not (>= MinimumLength and <= MaximumLength) || InnerPoints && Distance is not (>= MinimumLength and <= MaximumLength))
            throw new InvalidDataException($"'{name}' needs a Precision and a Distance from 0.00001 to 10000.");
    }

    internal NodeParameterSnapshot[] Values() =>
    [
        ProceduralGeometryGraph.Value("holes", "string", HoleRules[EveryInnerLine ? 1 : 0]), ProceduralGeometryGraph.Value("precision", "float", Precision),
        ProceduralGeometryGraph.Value("innerPoints", "bool", InnerPoints), ProceduralGeometryGraph.Value("distance", "float", Distance),
        ProceduralGeometryGraph.Value("flipped", "bool", Flipped)
    ];
}
