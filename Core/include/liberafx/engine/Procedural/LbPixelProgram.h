#pragma once
#include "liberafx/engine/Procedural/LbPixelOperations.generated.h"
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

// What a step does is in LbPixelOperations.generated.h: SharedPixelOperation (below 1000: the GPU's instructions), FusedPixelOperation and PixelOperation.
inline constexpr std::uint32_t kPixelMaximumLineParts = 16384; // PixelOperation::Lines: 4096 pieces, and the edges of tight corners beside them
inline constexpr std::uint32_t kPixelMaximumLineCells = 64; // a side
// Curve levels are the 16-bit samples of a #270 table (docs/design/vm-speed.md), four in a row. A sample that holds its
// value up to the next one (a step) has 65536 added. Equal curves share their levels.
inline constexpr std::uint32_t kPixelCurveHolds = 65536;
// A repeated picture (libera_procedural_pixel_repeat): cells a side, or from the middle to a tip; steps; how far a Last Picture reads.
inline constexpr std::uint32_t kPixelMaximumRepeatSize = 512;
inline constexpr std::uint32_t kPixelMaximumRepeatSteps = 100000;
inline constexpr float kPixelMaximumRepeatOffset = 16;
} // namespace liberafx::procedural
