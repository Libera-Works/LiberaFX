// Runs the pixel program of a Procedural Texture or Material on the CPU. The operations are not written here:
// LbPixelShader.generated.inl is the text of the engines' shaders as C++ (PixelShaderCpp.cmake), so the editor's preview, Point
// Textures and tests see what the GPU computes. Not in LbProceduralPixel.cpp: Core's own code calls interpret, and a file with
// exported C functions must have nothing that Core calls by its C++ name (Core/CMakeLists.txt, LIBERAFX_EXPORTED_C_SOURCES).
#include "../Math/LbFloatPolicy.h"
#include "../Gpu/LbLslCpp.h"
#include "../Math/LbFloat4.h"
#include "LbPixelInterpreter.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"
#include "liberafx/LiberaFX.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

// The CPU runs textures too, so it has the registers of a bake.
#define LIBERA_PIXEL_FORM liberafx::pixel_shader
#define LIBERA_PIXEL_ARRAY 128
#define LIBERA_PIXEL_BAKE 1
#include "LbPixelShaderForm.inl"
#undef LIBERA_PIXEL_BAKE

namespace liberafx::procedural_pixel_detail
{
auto interpret(const LiberaProceduralPixelProgram& program, const float* rows, std::uint32_t rowCount, float u, float v, float time,
    LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, const float* extraCustom,
    std::uint32_t extraCount, float rgba[4]) -> LiberaResult
{
    return pixel_shader::run(program, rows, rowCount, u, v, time, sampler, user, particle, extraCustom, extraCount, rgba);
}
} // namespace liberafx::procedural_pixel_detail

#include "LbPixelRepeat.inl"
