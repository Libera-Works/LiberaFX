// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
#pragma once

#include <cstdint>

namespace liberafx::procedural {

// The GPU's instructions (LbGpuInstructions.generated.h), on all four lanes.
enum class SharedPixelOperation : std::uint32_t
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
    End // not an operation: the first free number
};

// Several of the shared operations in one step, on all four lanes. L limits a running result to +-65504 as the result of a separate step is,
// so one step gives the same bits as the separate steps.
// The converter makes only PowerPositive (a Power node); packages from before #395 have the others too.
enum class FusedPixelOperation : std::uint32_t
{
    // L(a * b) + c
    MultiplyAdd = 1000,
    // a * L(b - c)
    MultiplyDifference = 1001,
    // L(a * b) * c
    Product3 = 1002,
    // L(L(a * b) * c) * d
    Product4 = 1003,
    // L(L(a + b) + c) + d; d may be missing
    Sum = 1004,
    // the largest of a, b, c and d; for three values c stands twice
    Maximum = 1005,
    // Pow of max(a, 0.000001) and b
    PowerPositive = 1006,
    End // not an operation: the first free number
};

// The operations that only a picture has. A result of one number stands in all four lanes.
enum class PixelOperation : std::uint32_t
{
    // the size of a pixel in UV: x across, y up; in a bake 1 / resolution
    PixelSize = 1024,
    // seconds
    Time = 1025,
    // a UV, b (scale u, v, offset u, v), c (degrees, centre u, v)
    TransformUv = 1026,
    // Displace: a UV, b map, c (strength, degrees, middle), d mask; variant 0: b.x along the angle, 1: b.xy
    MoveUv = 1027,
    // a UV, b (whole turns u, v, seconds they take)
    ScrollUv = 1028,
    // a UV, b frame, c (columns, rows, wrap, frame offset)
    FlipbookUv = 1029,
    // b (direction u, v, offset)
    Linear = 1030,
    // b (centre u, v, scale)
    Radial = 1031,
    // b (centre u, v, radius, half width), c (softness)
    Ring = 1032,
    // b (direction u, v, offset)
    Stripes = 1033,
    // b (cells u, v)
    Checker = 1034,
    // b (scale u, v, seed's low 16 bits, high 16 bits), c (octaves, gain, distance, extra seed 0 to 1), d (angle, frequency, spread) of Gabor;
    // variant: the kind of PixelNoise.lsl
    Noise = 1035,
    // b and c as Noise
    Curl = 1036,
    // b (radius, half width, strength)
    DistortionRing = 1037,
    // b (slot)
    TextureSample = 1038,
    // a.x is the position; t (keys, 0, 0, 0), the positions four in a row, the colours; variant 0 linear, 1 smooth, 2 step
    ColorRamp = 1039,
    // each lane of a; t (start, steps per unit, unit, bias), (samples, first level's row, repeat, 0)
    Curve = 1040,
    // the lanes of a that b names (0 to 3)
    Swizzle = 1041,
    // (a.x, b.x, c.x, d.x)
    Compose = 1042,
    // a with alpha a.w * b.x
    AlphaMask = 1043,
    // the lanes x are heights: a at u - step, b at u + step, c at v - step, d at v + step; t (strength, flip Y). (normalize(-(b - a) * strength,
    // (d - c) * strength * (flip Y >= 0.5 ? 1 : -1), 1) * 0.5 + 0.5, 1)
    NormalFromHeights = 1044,
    // for each lane n: lane t0[n] of the input n (a to d), or t1[n] where t0[n] is negative
    OutputChannels = 1045,
    // variant 0 (normalized age, age, life, seed), 1 colour, 2 LOD fade
    Particle = 1046,
    // t (block, first lane, width, how it is read), sources, kinds, as Particle Param saves them
    ParticleParam = 1047,
    // a UV, b (slot)
    SpriteFlipbook = 1048,
    // a UV; variant 0 the current cell, 1 the next
    SpriteFlipbookUv = 1049,
    // (phase, frame position, frame count, blend)
    SpriteTime = 1050,
    // b (metres)
    DepthFade = 1051,
    // b (start, length) in metres
    CameraFade = 1052,
    // a UV, b (tiles in a row, rows, seed's low 16 bits, high 16 bits), c (shift of every second row of bricks, turned, 0, extra seed 0 to 1);
    // variant: the kind of PixelTiles.lsl. The result is (distance to the edge, the tile's random value, its middle in UV)
    Tiles = 1053,
    // a UV, b (middle u, v, size, degrees), c (corners, dent, roundness); variant 0 polygon, 1 star. The result is (distance to the edge: 1 in the
    // middle, negative outside; how long 1 of it is in UV, 0, 0)
    Shape = 1054,
    // a the result of Tiles or Shape, b as Tiles, c (width, softness); variant 0 to 3 the lines of these tiles, 4 the outline of a shape, 5 a
    // filled shape
    Edge = 1055,
    // a UV, b (centre u, v, scale, degrees): (part of a whole turn, distance times scale)
    PolarUv = 1056,
    // material only: a light and alpha, b.x (0 follows the view's exposure, 1 cancels it) (#284)
    ExposureCompensation = 1057,
    // a UV; t (cells a side, reach, pieces, entries), then for each cell (first entry, entries), two in a row, the entries, four in a row, and
    // three rows for each piece. An entry is twice the piece's number, and one more for the last piece of its strip in this cell. A piece is, in
    // variant 0 (sharp corners), its left side (u, v, u, v), its right side, (fall at its start, at its end, 1 an open start + 2 an open end,
    // set); in variant 1 (round) its middle line, (radius at its start, at its end, 0, 0) and the same third row. The result is the distance to
    // the edge for the sets 0 to 3, positive inside, within +-reach
    Lines = 1058,
    // a the normal of the material (Bend Normal) or none, b (exponent); 0 where the surface faces the camera, 1 at its rim; variant 1 the other
    // way round
    Fresnel = 1059,
    // (the surface's normal in LIBERA's axes of the world, of length 1, on the side that is seen; 1); variant 1 in those of the camera; 0 without
    // a surface (#490) a: the normal of the material instead of the surface's own; it may be missing
    SurfaceNormal = 1060,
    // the normal of the material in LIBERA's axes of the world, of length 1, from what its Normal slot reads: a as a normal picture (0 to 1, red
    // along U, green along V) or, variant 1, as a direction in the world. It never points away from the camera
    BendNormal = 1061,
    // only in a step of a repeated picture, which runs at export (libera_procedural_pixel_repeat): the cell of the step before that lies a.x and
    // a.y cells beside this one. a is a constant row of whole numbers. No package and no engine has it (#542)
    LastPicture = 1062,
    End // not an operation: the first free number
};

} // namespace liberafx::procedural
