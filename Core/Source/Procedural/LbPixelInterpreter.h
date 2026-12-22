#pragma once
#include "liberafx/renderer/Procedural.h"
#include <cstdint>

namespace liberafx::procedural_pixel_detail
{
// Runs the shaders' text (PixelInterpreter.lsl) without checking the program first, as a graphics card does.
auto interpret(const LiberaProceduralPixelProgram& program, const float* rows, std::uint32_t rowCount, float u, float v, float time,
    LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, const float* extraCustom,
    std::uint32_t extraCount, float rgba[4]) -> LiberaResult;
}
