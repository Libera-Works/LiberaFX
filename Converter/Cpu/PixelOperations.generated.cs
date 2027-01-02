// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Cpu;

/// <summary>What a step of a picture does (LbPixelOperations.generated.h). A number below 1000 is the GPU's instruction and means the same, on four lanes.</summary>
internal enum PixelStepKind
{
    Add = 3,
    Subtract = 4,
    Multiply = 5,
    Divide = 6,
    Sin = 7,
    Cos = 8,
    Clamp = 9,
    Min = 10,
    Max = 11,
    Abs = 19,
    Floor = 20,
    Ceil = 21,
    Round = 22,
    Frac = 23,
    Mod = 24,
    Sign = 25,
    Power = 26,
    Sqrt = 27,
    Exp = 28,
    Log = 29,
    Lerp = 30,
    Smoothstep = 31,
    Saturate = 36,
    GreaterThan = 42,
    Less = 43,
    /// <summary>L(a * b) + c</summary>
    MultiplyAdd = 1000,
    /// <summary>a * L(b - c)</summary>
    MultiplyDifference = 1001,
    /// <summary>L(a * b) * c</summary>
    Product3 = 1002,
    /// <summary>L(L(a * b) * c) * d</summary>
    Product4 = 1003,
    /// <summary>L(L(a + b) + c) + d; d may be missing</summary>
    Sum = 1004,
    /// <summary>the largest of a, b, c and d; for three values c stands twice</summary>
    Maximum = 1005,
    /// <summary>Pow of max(a, 0.000001) and b</summary>
    PowerPositive = 1006,
    /// <summary>the size of a pixel in UV: x across, y up; in a bake 1 / resolution</summary>
    PixelSize = 1024,
    /// <summary>seconds</summary>
    Time = 1025,
    /// <summary>a UV, b (scale u, v, offset u, v), c (degrees, centre u, v)</summary>
    TransformUv = 1026,
    /// <summary>Displace: a UV, b map, c (strength, degrees, middle), d mask; variant 0: b.x along the angle, 1: b.xy</summary>
    MoveUv = 1027,
    /// <summary>a UV, b (whole turns u, v, seconds they take)</summary>
    ScrollUv = 1028,
    /// <summary>a UV, b frame, c (columns, rows, wrap, frame offset)</summary>
    FlipbookUv = 1029,
    /// <summary>b (direction u, v, offset)</summary>
    Linear = 1030,
    /// <summary>b (centre u, v, scale)</summary>
    Radial = 1031,
    /// <summary>b (centre u, v, radius, half width), c (softness)</summary>
    Ring = 1032,
    /// <summary>b (direction u, v, offset)</summary>
    Stripes = 1033,
    /// <summary>b (cells u, v)</summary>
    Checker = 1034,
    /// <summary>b (scale u, v, seed's low 16 bits, high 16 bits), c (octaves, gain, distance, extra seed 0 to 1), d (angle, frequency, spread) of Gabor; variant: the kind of PixelNoise.lsl</summary>
    Noise = 1035,
    /// <summary>b and c as Noise</summary>
    Curl = 1036,
    /// <summary>b (radius, half width, strength)</summary>
    DistortionRing = 1037,
    /// <summary>b (slot)</summary>
    TextureSample = 1038,
    /// <summary>a.x is the position; t (keys, 0, 0, 0), the positions four in a row, the colours; variant 0 linear, 1 smooth, 2 step</summary>
    ColorRamp = 1039,
    /// <summary>each lane of a; t (start, steps per unit, unit, bias), (samples, first level's row, repeat, 0)</summary>
    Curve = 1040,
    /// <summary>the lanes of a that b names (0 to 3)</summary>
    Swizzle = 1041,
    /// <summary>(a.x, b.x, c.x, d.x)</summary>
    Compose = 1042,
    /// <summary>a with alpha a.w * b.x</summary>
    AlphaMask = 1043,
    /// <summary>the lanes x are heights: a at u - step, b at u + step, c at v - step, d at v + step; t (strength, flip Y). (normalize(-(b - a) * strength, (d - c) * strength * (flip Y &gt;= 0.5 ? 1 : -1), 1) * 0.5 + 0.5, 1)</summary>
    NormalFromHeights = 1044,
    /// <summary>for each lane n: lane t0[n] of the input n (a to d), or t1[n] where t0[n] is negative</summary>
    OutputChannels = 1045,
    /// <summary>variant 0 (normalized age, age, life, seed), 1 colour, 2 LOD fade</summary>
    Particle = 1046,
    /// <summary>t (block, first lane, width, how it is read), sources, kinds, as Particle Param saves them</summary>
    ParticleParam = 1047,
    /// <summary>a UV, b (slot)</summary>
    SpriteFlipbook = 1048,
    /// <summary>a UV; variant 0 the current cell, 1 the next</summary>
    SpriteFlipbookUv = 1049,
    /// <summary>(phase, frame position, frame count, blend)</summary>
    SpriteTime = 1050,
    /// <summary>b (metres)</summary>
    DepthFade = 1051,
    /// <summary>b (start, length) in metres</summary>
    CameraFade = 1052,
    /// <summary>a UV, b (tiles in a row, rows, seed's low 16 bits, high 16 bits), c (shift of every second row of bricks, turned, 0, extra seed 0 to 1); variant: the kind of PixelTiles.lsl. The result is (distance to the edge, the tile's random value, its middle in UV)</summary>
    Tiles = 1053,
    /// <summary>a UV, b (middle u, v, size, degrees), c (corners, dent, roundness); variant 0 polygon, 1 star. The result is (distance to the edge: 1 in the middle, negative outside; how long 1 of it is in UV, 0, 0)</summary>
    Shape = 1054,
    /// <summary>a the result of Tiles or Shape, b as Tiles, c (width, softness); variant 0 to 3 the lines of these tiles, 4 the outline of a shape, 5 a filled shape</summary>
    Edge = 1055,
    /// <summary>a UV, b (centre u, v, scale, degrees): (part of a whole turn, distance times scale)</summary>
    PolarUv = 1056,
    /// <summary>material only: a light and alpha, b.x (0 follows the view's exposure, 1 cancels it) (#284)</summary>
    ExposureCompensation = 1057,
    /// <summary>a UV; t (cells a side, reach, pieces, entries), then for each cell (first entry, entries), two in a row, the entries, four in a row, and three rows for each piece. An entry is twice the piece's number, and one more for the last piece of its strip in this cell. A piece is, in variant 0 (sharp corners), its left side (u, v, u, v), its right side, (fall at its start, at its end, 1 an open start + 2 an open end, set); in variant 1 (round) its middle line, (radius at its start, at its end, 0, 0) and the same third row. The result is the distance to the edge for the sets 0 to 3, positive inside, within +-reach</summary>
    Lines = 1058,
    /// <summary>a the normal of the material (Bend Normal) or none, b (exponent); 0 where the surface faces the camera, 1 at its rim; variant 1 the other way round</summary>
    Fresnel = 1059,
    /// <summary>(the surface's normal in LIBERA's axes of the world, of length 1, on the side that is seen; 1); variant 1 in those of the camera; 0 without a surface (#490) a: the normal of the material instead of the surface's own; it may be missing</summary>
    SurfaceNormal = 1060,
    /// <summary>the normal of the material in LIBERA's axes of the world, of length 1, from what its Normal slot reads: a as a normal picture (0 to 1, red along U, green along V) or, variant 1, as a direction in the world. It never points away from the camera</summary>
    BendNormal = 1061,
    /// <summary>only in a step of a repeated picture, which runs at export (libera_procedural_pixel_repeat): the cell of the step before that lies a.x and a.y cells beside this one. a is a constant row of whole numbers. No package and no engine has it (#542)</summary>
    LastPicture = 1062,
}

internal static class PixelOperations
{
    /// <summary>The operation of Pyxis that a step is.</summary>
    public static IrOperation Of(PixelStepKind kind) => kind switch
    {
        PixelStepKind.Add => new(IrOp.Add, 3, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.Subtract => new(IrOp.Subtract, 4, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.Multiply => new(IrOp.Multiply, 5, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.Divide => new(IrOp.Divide, 6, IrFlags.LaneByLane),
        PixelStepKind.Sin => new(IrOp.Sin, 7, IrFlags.LaneByLane),
        PixelStepKind.Cos => new(IrOp.Cos, 8, IrFlags.LaneByLane),
        PixelStepKind.Clamp => new(IrOp.Clamp, 9, IrFlags.LaneByLane),
        PixelStepKind.Min => new(IrOp.Min, 10, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.Max => new(IrOp.Max, 11, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.Abs => new(IrOp.Abs, 19, IrFlags.LaneByLane),
        PixelStepKind.Floor => new(IrOp.Floor, 20, IrFlags.LaneByLane),
        PixelStepKind.Ceil => new(IrOp.Ceil, 21, IrFlags.LaneByLane),
        PixelStepKind.Round => new(IrOp.Round, 22, IrFlags.LaneByLane),
        PixelStepKind.Frac => new(IrOp.Frac, 23, IrFlags.LaneByLane),
        PixelStepKind.Mod => new(IrOp.Mod, 24, IrFlags.LaneByLane),
        PixelStepKind.Sign => new(IrOp.Sign, 25, IrFlags.LaneByLane),
        PixelStepKind.Power => new(IrOp.Pow, 26, IrFlags.LaneByLane),
        PixelStepKind.Sqrt => new(IrOp.Sqrt, 27, IrFlags.LaneByLane),
        PixelStepKind.Exp => new(IrOp.Exp, 28, IrFlags.LaneByLane),
        PixelStepKind.Log => new(IrOp.Log, 29, IrFlags.LaneByLane),
        PixelStepKind.Lerp => new(IrOp.Lerp, 30, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.Smoothstep => new(IrOp.Smoothstep, 31, IrFlags.LaneByLane),
        PixelStepKind.Saturate => new(IrOp.Saturate, 36, IrFlags.LaneByLane | IrFlags.PassesOn),
        PixelStepKind.GreaterThan => new(IrOp.GreaterThan, 42, IrFlags.LaneByLane),
        PixelStepKind.Less => new(IrOp.LessThan, 43, IrFlags.LaneByLane),
        PixelStepKind.MultiplyAdd => new(IrOp.MultiplyAdd, 1000, IrFlags.None),
        PixelStepKind.MultiplyDifference => new(IrOp.MultiplyDifference, 1001, IrFlags.None),
        PixelStepKind.Product3 => new(IrOp.Product3, 1002, IrFlags.None),
        PixelStepKind.Product4 => new(IrOp.Product4, 1003, IrFlags.None),
        PixelStepKind.Sum => new(IrOp.Sum, 1004, IrFlags.None),
        PixelStepKind.Maximum => new(IrOp.Maximum, 1005, IrFlags.None),
        PixelStepKind.PowerPositive => new(IrOp.PowerPositive, 1006, IrFlags.None),
        PixelStepKind.PixelSize => new(IrOp.PixelSize, 1024, IrFlags.ReadsOutside),
        PixelStepKind.Time => new(IrOp.Time, 1025, IrFlags.ReadsOutside),
        PixelStepKind.TransformUv => new(IrOp.TransformUv, 1026, IrFlags.None),
        PixelStepKind.MoveUv => new(IrOp.MoveUv, 1027, IrFlags.None),
        PixelStepKind.ScrollUv => new(IrOp.ScrollUv, 1028, IrFlags.ReadsOutside),
        PixelStepKind.FlipbookUv => new(IrOp.FlipbookUv, 1029, IrFlags.None),
        PixelStepKind.Linear => new(IrOp.Linear, 1030, IrFlags.None),
        PixelStepKind.Radial => new(IrOp.Radial, 1031, IrFlags.None),
        PixelStepKind.Ring => new(IrOp.Ring, 1032, IrFlags.None),
        PixelStepKind.Stripes => new(IrOp.Stripes, 1033, IrFlags.None),
        PixelStepKind.Checker => new(IrOp.Checker, 1034, IrFlags.None),
        PixelStepKind.Noise => new(IrOp.Noise, 1035, IrFlags.None),
        PixelStepKind.Curl => new(IrOp.Curl, 1036, IrFlags.None),
        PixelStepKind.DistortionRing => new(IrOp.DistortionRing, 1037, IrFlags.None),
        PixelStepKind.TextureSample => new(IrOp.TextureSample, 1038, IrFlags.ReadsOutside),
        PixelStepKind.ColorRamp => new(IrOp.ColorRamp, 1039, IrFlags.None),
        PixelStepKind.Curve => new(IrOp.CurveLut, 1040, IrFlags.None),
        PixelStepKind.Swizzle => new(IrOp.Swizzle, 1041, IrFlags.None),
        PixelStepKind.Compose => new(IrOp.Compose, 1042, IrFlags.None),
        PixelStepKind.AlphaMask => new(IrOp.AlphaMask, 1043, IrFlags.None),
        PixelStepKind.NormalFromHeights => new(IrOp.NormalFromHeights, 1044, IrFlags.None),
        PixelStepKind.OutputChannels => new(IrOp.OutputChannels, 1045, IrFlags.None),
        PixelStepKind.Particle => new(IrOp.Particle, 1046, IrFlags.ReadsParticle | IrFlags.ReadsOutside),
        PixelStepKind.ParticleParam => new(IrOp.ParticleParam, 1047, IrFlags.ReadsParticle | IrFlags.ReadsOutside),
        PixelStepKind.SpriteFlipbook => new(IrOp.SpriteFlipbook, 1048, IrFlags.ReadsParticle | IrFlags.ReadsOutside),
        PixelStepKind.SpriteFlipbookUv => new(IrOp.SpriteFlipbookUv, 1049, IrFlags.ReadsParticle | IrFlags.ReadsOutside),
        PixelStepKind.SpriteTime => new(IrOp.SpriteTime, 1050, IrFlags.ReadsParticle | IrFlags.ReadsOutside),
        PixelStepKind.DepthFade => new(IrOp.DepthFade, 1051, IrFlags.ReadsOutside),
        PixelStepKind.CameraFade => new(IrOp.CameraFade, 1052, IrFlags.ReadsOutside),
        PixelStepKind.Tiles => new(IrOp.Tiles, 1053, IrFlags.None),
        PixelStepKind.Shape => new(IrOp.Shape, 1054, IrFlags.None),
        PixelStepKind.Edge => new(IrOp.Edge, 1055, IrFlags.None),
        PixelStepKind.PolarUv => new(IrOp.PolarUv, 1056, IrFlags.None),
        PixelStepKind.ExposureCompensation => new(IrOp.ExposureCompensation, 1057, IrFlags.ReadsOutside),
        PixelStepKind.Lines => new(IrOp.Lines, 1058, IrFlags.None),
        PixelStepKind.Fresnel => new(IrOp.Fresnel, 1059, IrFlags.ReadsOutside),
        PixelStepKind.SurfaceNormal => new(IrOp.SurfaceNormal, 1060, IrFlags.ReadsOutside),
        PixelStepKind.BendNormal => new(IrOp.BendNormal, 1061, IrFlags.ReadsOutside),
        PixelStepKind.LastPicture => new(IrOp.LastPicture, 1062, IrFlags.ReadsOutside),
        _ => throw new System.ArgumentOutOfRangeException(nameof(kind))
    };

    /// <summary>#648: the nodes that are exactly one step ("nodes" in the catalogue): the name of the row in ProceduralResourceSchema.PixelNames, the step, and the number of the pin for each operand.</summary>
    public static readonly (string Row, PixelStepKind Step, int[] Inputs)[] Nodes =
    [
        ("Add", PixelStepKind.Add, [0, 1]),
        ("Subtract", PixelStepKind.Subtract, [0, 1]),
        ("Multiply", PixelStepKind.Multiply, [0, 1]),
        ("Sin", PixelStepKind.Sin, [0]),
        ("Cos", PixelStepKind.Cos, [0]),
        ("Min", PixelStepKind.Min, [0, 1]),
        ("Max", PixelStepKind.Max, [0, 1]),
        ("ComposeVector4", PixelStepKind.Compose, [0, 1, 2, 3]),
        ("Abs", PixelStepKind.Abs, [0]),
        ("Fraction", PixelStepKind.Frac, [0]),
        ("Saturate", PixelStepKind.Saturate, [0]),
        ("Time", PixelStepKind.Time, []),
        ("AlphaMask", PixelStepKind.AlphaMask, [0, 1]),
    ];
}
