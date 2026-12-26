using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// What a Sweep node sets: a cross-section that moves along a path (SweepRule in LbGeometryPlan.h). A Revolve node sets the same
/// record: its path is the profile, which turns round the up axis.
/// </summary>
public sealed record GeometrySweep
{
    public static readonly string[] Paths = ["line", "circle", "helix", ProceduralGeometryGraph.FromPointSet], Sections = ["round", "strip"];
    /// <summary>The path that is the curve of a Point Set.</summary>
    public const int PointSetPath = 3;
    /// <summary>The profile that lies on the ground, from <see cref="PathRadius"/> to <see cref="PathRadiusTo"/>. For a Revolve only.</summary>
    public const int FlatPath = 4;
    /// <summary>The profiles of a Revolve, and the path of each.</summary>
    public static readonly string[] Profiles = ["upright", "flat", ProceduralGeometryGraph.FromPointSet];
    public static readonly int[] ProfilePaths = [Line, FlatPath, PointSetPath];
    private const int Line = 0, Circle = 1, Strip = 1;
    private const uint RadiusAndTwist = 3, StartAndEnd = 12;

    /// <summary>The path is a profile and turns round the up axis: <see cref="Sides"/> steps, <see cref="SweepDegrees"/> of a circle.</summary>
    public bool Revolves { get; init; }
    /// <summary>For <see cref="Revolves"/>: the faces look to the other side.</summary>
    public bool Flipped { get; init; }
    public int Path { get; init; }
    /// <summary>For <see cref="PointSetPath"/>: the spline that the section follows ("" while none is chosen).</summary>
    public string PointSet { get; init; } = "";
    /// <summary>Its index in the table of the scope, once the compiler has bound it (GeometryPointSetBinding).</summary>
    public int PointSetIndex { get; init; } = -1;
    private readonly bool _follows;
    /// <summary>The spline belongs to the game, which can move it while the model plays. Set when the compiler has bound it.</summary>
    public bool Follows { get => _follows && Path == PointSetPath; init => _follows = value; }
    private readonly int _curves = 1;
    /// <summary>How many curves the Point Set holds: each gets its own skin (#116). Set when the compiler has bound it.</summary>
    public int Curves { get => Path == PointSetPath ? _curves : 1; init => _curves = Math.Max(value, 1); }
    private readonly int _corners;
    /// <summary>The corners of these curves: each adds a ring (#429). Set when the compiler has bound it.</summary>
    public int Corners { get => Path == PointSetPath ? _corners : 0; init => _corners = Math.Max(value, 0); }
    public float Length { get; init; } = 1;
    /// <summary>Of the circle, or of the helix at its start.</summary>
    public float PathRadius { get; init; } = .5f;
    public float PathRadiusTo { get; init; } = .5f;
    public float Turns { get; init; } = 2;
    public uint Segments { get; init; } = 32;
    public int Section { get; init; }
    public uint Sides { get; init; } = 12;
    public float SweepDegrees { get; init; } = 360;
    public bool Capped { get; init; }
    public float Radius { get; init; } = .1f;
    public GpuCurveData RadiusCurve { get; init; } = new() { Keys = [new(0, 1, Interpolation: 1), new(1, 1, Interpolation: 1)] };
    public float Twist { get; init; }
    public GpuCurveData TwistCurve { get; init; } = new() { Keys = [new(0, 0, Interpolation: 1), new(1, 1, Interpolation: 1)] };
    public float Start { get; init; }
    public float End { get; init; } = 1;
    /// <summary>V counts metres of the path (<see cref="TileLength"/> for one repeat) instead of going from 0 to 1.</summary>
    public bool Tile { get; init; }
    public float TileLength { get; init; } = 1;
    /// <summary>One bit each for radius, twist, start and end: a pin of the Model node.</summary>
    public uint Exposed { get; init; }

    /// <summary>SweepSection in LbGeometryPlan.h.</summary>
    internal uint RuleSection => !Revolves ? (uint)Section : Flipped ? 3u : 2u;
    /// <summary>The radius curve as the runtime takes it: only a height can be below 0.</summary>
    internal float RadiusScale(float value) => Path == FlatPath ? value : MathF.Max(value, 0);
    internal bool HasCaps(uint animated) => Capped && FullRound && Path != FlatPath && !Meets(animated);
    internal bool FullRound => Section != Strip && SweepDegrees == 360;

    /// <summary>The values that can be pins, as those of a modifier.</summary>
    internal ProceduralModifier Pins(Guid id, string? name) => new()
    {
        Id = id, Name = name, Kind = Revolves ? ProceduralResourceSchema.RevolvePins(Array.IndexOf(ProfilePaths, Path)) : ProceduralResourceSchema.SweepStage, Exposed = Exposed,
        Values = [Radius, Twist, Start, End, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    };

    /// <summary>SweepRule::animated for the values that have a wire.</summary>
    internal uint Animated(uint wired) => ((wired & RadiusAndTwist) != 0 ? 1u : 0) | ((wired & StartAndEnd) != 0 ? 2u : 0);

    internal void Validate(string name)
    {
        void Need(bool good, string what)
        {
            if (!good) throw new InvalidDataException($"'{name}' needs {what}.");
        }
        Need(Segments is >= 1 and <= 256, Revolves ? "1 to 256 segments along the profile" : "1 to 256 segments along the path");
        Need(Section == Strip ? Sides is >= 1 and <= 128 : Sides is >= 3 and <= 128, Revolves ? "3 to 128 segments around the axis" : Section == Strip ? "1 to 128 sides" : "3 to 128 sides");
        Need(Length is >= 0 and <= 10000 && PathRadius is >= 0 and <= 10000 && PathRadiusTo is >= 0 and <= 10000, Revolves ? "a height and radii from 0 to 10000" : "a path length and radius from 0 to 10000");
        Need(Math.Abs(Turns) <= 64, "64 turns at most");
        Need(SweepDegrees is > 0 and <= 360, "an opening of more than 0 and at most 360 degrees");
        Need(Radius >= 0 || Path == FlatPath, "a radius that is not negative");
        Need(TileLength is > 0 and <= 10000, "a texture length of more than 0 and at most 10000");
        if (Path == FlatPath) Need(PathRadius != PathRadiusTo, "an inner and an outer radius that are not the same");
        else Need(Path switch { Line => Length > 0, Circle => PathRadius > 0, PointSetPath => true, _ => Length > 0 || PathRadius != PathRadiusTo || PathRadius > 0 && Turns != 0 },
            Revolves ? "a height of more than 0" : "a path that is longer than 0");
        Need(Start is >= 0 and <= 1 && End is >= 0 and <= 1, "Start and End from 0 to 1");
        if (Start >= End) throw new InvalidDataException(FormattableString.Invariant($"'{name}' has Start {Start} and End {End}: End must be larger."));
    }

    /// <summary>The last ring is the first one (meetingShift in GeometryPlanSweep.cpp).</summary>
    internal bool Meets(uint animated)
    {
        var (radius, turn) = (RadiusCurve.Evaluate(1) - RadiusCurve.Evaluate(0), TwistCurve.Evaluate(1) - TwistCurve.Evaluate(0));
        return Path == Circle && (animated & 2) == 0 && Start == 0 && End == 1 && radius == 0 && ((animated & 1) == 0 || turn == 0) && Math.Abs(Misfit(turn)) <= 1e-4;
    }

    /// <summary>
    /// A closed path whose twist does not bring the last ring onto the first one: the twists nearest to it that do, in
    /// degrees. Null when there is nothing to say.
    /// </summary>
    public (double Below, double Above)? FittingTwists()
    {
        var turn = TwistCurve.Evaluate(1) - TwistCurve.Evaluate(0);
        if (Path != Circle || Start != 0 || End != 1 || turn == 0 || Math.Abs(Misfit(turn)) <= 1e-4) return null;
        var one = Step / turn;
        var below = Math.Floor(Twist / one) * one;
        return one > 0 ? (below, below + one) : (below + one, below);
    }

    private double Step => FullRound ? 360.0 / Sides : 360;
    private double Misfit(double turn) => turn * Twist / Step is var steps ? steps - Math.Round(steps) : 0;
}
