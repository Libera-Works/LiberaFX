#pragma once
#include "liberafx/renderer/Procedural.h"
#include <cstdint>

namespace liberafx::procedural_pixel_detail
{
// Runs the shaders' text (PixelInterpreter.lsl) without checking the program first, as a graphics card does.
auto interpret(const LiberaProceduralPixelProgram& program, const float* rows, std::uint32_t rowCount, float u, float v, float time,
    LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, const float* extraCustom,
    std::uint32_t extraCount, float rgba[4]) -> LiberaResult;
// The picture after so many steps of `next`, the first of which reads the picture of `start` (LbPixelRepeat.inl). Both are checked.
auto repeat(const LiberaProceduralPixelProgram& start, const float* startRows, std::uint32_t startCount, const LiberaProceduralPixelProgram& next, const float* nextRows,
    std::uint32_t nextCount, std::uint32_t size, bool sixFold, bool keepsStart, std::uint32_t steps, std::uint32_t threads, float* rgba, std::uint32_t& ran) -> LiberaResult;
}
