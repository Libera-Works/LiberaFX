#pragma once
#include "liberafx/renderer/Procedural.h"
#include <cstdint>

// The pixel program of a Procedural Texture or Material: the PFX1 packet of docs/design/procedural-textures-2.md section 4.
// The converter writes it, Core checks it (LbProceduralPixel.cpp), and the shaders of every engine run it.
//
// A packet is PixelProgramHeader (little-endian), then 2 * stepCount rows of steps, then constantRows rows. A row is four
// floats. Every number of a step is whole and below 2^24, so it survives a float texture.
//   step row 1: operation, destination, input A, input B
//   step row 2: input C, input D, table, variant
// An input of 0 or more is a register; -1 - n is constant row n; kPixelNoInput stands where the operation has no such
// input. table is the first constant row of the operation's own table, or 0. Registers hold four floats. Register 0
// holds the pixel's UV (u, v, 0, 1) at the start and may be written like any other. The steps run in order. A result that is
// not finite becomes 0, and every result is limited to +-65504, or to 0..1 if the destination has kPixelSaturate added. The program's result is the header's output, read like an
// input, so it may be a constant row.
//
// Wired values: the package lists only the inputs that have a wire, each with "row" (a constant row) and "lanes" (four
// numbers: the component of the input that goes to lane x, y, z and w, or -1 to leave the lane as the packet has it). At
// each update Core writes the rows and does nothing else. One input may be listed more than once.
namespace liberafx::procedural
{
using PixelProgramHeader = LiberaProceduralPixelProgram;
static_assert(sizeof(PixelProgramHeader) == 48);

inline constexpr std::uint32_t kPixelProgramMagic = 0x31584650u; // PFX1
inline constexpr std::uint32_t kPixelProgramVersion = 1;
inline constexpr std::uint32_t kPixelStepRows = 2;
inline constexpr std::int32_t kPixelNoInput = 8388607;
// Of a material. Above this many the compiler computes a value again. A texture bake may have kPixelBakeRegisters.
inline constexpr std::uint32_t kPixelRegisters = 8;
inline constexpr std::uint32_t kPixelBakeRegisters = 128;
// Added to the destination of a step whose result is limited to 0..1: the same as a Saturate step after it.
inline constexpr std::uint32_t kPixelSaturate = 256;
// A guard against broken files only, far above real use: 1 MiB of rows.
inline constexpr std::uint32_t kPixelMaximumRows = 65536;
// The slots a program can name. An engine binds LIBERA_PIXEL_MAX_TEXTURES: the reader of a render configuration refuses more. An
// editor runs a program with more on the CPU, so its author sees it.
inline constexpr std::uint32_t kPixelTextureSlots = 32;
// PixelInterpreter.lsl has the same number: with more, a shader returns 0 and runs no step.
inline constexpr std::uint32_t kPixelMaximumSteps = kPixelMaximumRows / kPixelStepRows;
inline constexpr std::uint32_t kPixelMaximumPacketBytes = sizeof(PixelProgramHeader) + kPixelMaximumRows * 16;
inline constexpr std::uint32_t kPixelMaximumResolution = 8192;
// In a material the rows lie in a float texture of this width: row n is at (n % width, n / width).
inline constexpr std::uint32_t kPixelRowTextureWidth = 256;

// Operations below 1000 are the shared operation table's (Converter/Gpu/GpuInstructionOpcode.generated.cs: Add is 3), on
// all four lanes; those from 1000 are FusedPixelOperation. In the comments below a, b, c and d are the inputs, t the rows of the table, in reading order.
// A result of one number stands in all four lanes. New operations go at the end.
enum class PixelOperation : std::uint32_t
{
    // Coordinates. The result is a UV; the lanes z and w of a stay.
    PixelSize = 1024,   // the size of a pixel in UV: x across, y up; in a bake 1 / resolution
    Time,               // seconds
    TransformUv,        // a UV, b (scale u, v, offset u, v), c (degrees, centre u, v)
    MoveUv,             // Displace: a UV, b map, c (strength, degrees, middle), d mask; variant 0: b.x along the angle, 1: b.xy
    ScrollUv,           // a UV, b (whole turns u, v, seconds they take)
    FlipbookUv,         // a UV, b frame, c (columns, rows, wrap, frame offset)
    // Patterns at the UV a.
    Linear,             // b (direction u, v, offset)
    Radial,             // b (centre u, v, scale)
    Ring,               // b (centre u, v, radius, half width), c (softness)
    Stripes,            // b (direction u, v, offset)
    Checker,            // b (cells u, v)
    Noise,              // b (scale u, v, seed's low 16 bits, high 16 bits), c (octaves, gain, distance, extra seed 0 to 1),
                        // d (angle, frequency, spread) of Gabor; variant: the kind of PixelNoise.lsl
    Curl,               // b and c as Noise
    DistortionRing,     // b (radius, half width, strength)
    TextureSample,      // b (slot)
    // Colours and values.
    ColorRamp,          // a.x is the position; t (keys, 0, 0, 0), the positions four in a row, the colours;
                        // variant 0 linear, 1 smooth, 2 step
    Curve,              // each lane of a; t (start, steps per unit, unit, bias), (samples, first level's row, repeat, 0)
    Swizzle,            // the lanes of a that b names (0 to 3)
    Compose,            // (a.x, b.x, c.x, d.x)
    AlphaMask,          // a with alpha a.w * b.x
    NormalFromHeights,  // the lanes x are heights: a at u - step, b at u + step, c at v - step, d at v + step; t (strength, flip Y).
                        // (normalize(-(b - a) * strength, (d - c) * strength * (flip Y >= 0.5 ? 1 : -1), 1) * 0.5 + 0.5, 1)
    OutputChannels,     // for each lane n: lane t0[n] of the input n (a to d), or t1[n] where t0[n] is negative
    // The particle and the scene, material only.
    Particle,           // variant 0 (normalized age, age, life, seed), 1 colour, 2 LOD fade
    ParticleParam,      // t (block, first lane, width, how it is read), sources, kinds, as Particle Param saves them
    SpriteFlipbook,     // a UV, b (slot)
    SpriteFlipbookUv,   // a UV; variant 0 the current cell, 1 the next
    SpriteTime,         // (phase, frame position, frame count, blend)
    DepthFade,          // b (metres)
    CameraFade,         // b (start, length) in metres
    // Tiles and shapes (#348).
    Tiles,              // a UV, b (tiles in a row, rows, seed's low 16 bits, high 16 bits), c (shift of every second row of bricks,
                        // turned, 0, extra seed 0 to 1); variant: the kind of PixelTiles.lsl. The result is (distance to the edge, the
                        // tile's random value, its middle in UV)
    Shape,              // a UV, b (middle u, v, size, degrees), c (corners, dent, roundness); variant 0 polygon, 1 star. The result
                        // is (distance to the edge: 1 in the middle, negative outside; how long 1 of it is in UV, 0, 0)
    Edge,               // a the result of Tiles or Shape, b as Tiles, c (width, softness); variant 0 to 3 the lines of these tiles,
                        // 4 the outline of a shape, 5 a filled shape
    PolarUv,            // a UV, b (centre u, v, scale, degrees): (part of a whole turn, distance times scale)
    ExposureCompensation, // material only: a light and alpha, b.x (0 follows the view's exposure, 1 cancels it) (#284)
    // Texture only.
    Lines,              // a UV; t (cells a side, reach, pieces, entries), then for each cell (first entry, entries), two in a row,
                        // the entries, four in a row, and three rows for each piece. An entry is twice the piece's number, and one
                        // more for the last piece of its strip in this cell. A piece is, in variant 0 (sharp corners), its left side
                        // (u, v, u, v), its right side, (fall at its start, at its end, 1 an open start + 2 an open end, set); in
                        // variant 1 (round) its middle line, (radius at its start, at its end, 0, 0) and the same third row. The
                        // result is the distance to the edge for the sets 0 to 3, positive inside, within +-reach
    // Material only (#410).
    Fresnel,            // a the normal of the material (Bend Normal) or none, b (exponent); 0 where the surface faces the camera, 1 at its rim; variant 1 the other way round
    SurfaceNormal,      // (the surface's normal in LIBERA's axes of the world, of length 1, on the side that is seen; 1); variant 1 in those of the camera; 0 without a surface (#490)
                        // a: the normal of the material instead of the surface's own; it may be missing
    BendNormal,         // the normal of the material in LIBERA's axes of the world, of length 1, from what its Normal slot reads: a as a normal picture (0 to 1,
                        // red along U, green along V) or, variant 1, as a direction in the world. It never points away from the camera
    End                 // not an operation: the first free number
};
inline constexpr std::uint32_t kPixelMaximumLinePieces = 4096;
inline constexpr std::uint32_t kPixelMaximumLineCells = 64; // a side

// Two to four operations of the shared table in one step, on all four lanes. PowerPositive is the step of a Power node. The converter
// joined the steps of several nodes to the others until #395; packages from before have them. L limits a running result to +-65504 as the result of a separate step is, so one step gives the same
// bits as the separate steps. The inputs under an L are registers or constants within +-65504.
enum class FusedPixelOperation : std::uint32_t
{
    MultiplyAdd = 1000, // L(a * b) + c
    MultiplyDifference, // a * L(b - c)
    Product3,           // L(a * b) * c
    Product4,           // L(L(a * b) * c) * d
    Sum,                // L(L(a + b) + c) + d; d may be missing
    Maximum,            // the largest of a, b, c and d; for three values c stands twice
    PowerPositive,      // Pow of max(a, 0.000001) and b
    End
};

// Curve levels are the 16-bit samples of a #270 table (docs/design/vm-speed.md), four in a row. A sample that holds its
// value up to the next one (a step) has 65536 added. Equal curves share their levels.
inline constexpr std::uint32_t kPixelCurveHolds = 65536;
} // namespace liberafx::procedural
