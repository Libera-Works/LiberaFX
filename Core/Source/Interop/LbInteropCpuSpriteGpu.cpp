// #151 fix 2b through the C ABI (liberafx/Renderer.h).
#if defined(LIBERA_INTEROP_BUILD)
#include "LbInteropDrawDescriptionInternal.h"
#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <type_traits>

namespace interop_cpu_sprite_gpu_detail {
using namespace liberafx;
using CpuSpriteProgram = liberafx::draw::CpuSpriteGpuProgram;
using Source = draw::CpuSpriteGpuInput::Source;

static_assert(sizeof(LiberaRenderParticle) == sizeof(RenderParticle) &&
    offsetof(LiberaRenderParticle, id) == offsetof(RenderParticle, id) &&
    offsetof(LiberaRenderParticle, tangent) == offsetof(RenderParticle, tangent), "LiberaRenderParticle is RenderParticle");
static_assert(LIBERA_CPU_SPRITE_GPU_LAYOUT_ROWS == gpu::kLbGpuUploadRowsMask, "particle rows match Core");
// The managed adapters mirror these layouts (Unity: LiberaFxNativeCpuSpriteGpu.cs, checked by ValidateLayout).
static_assert(sizeof(LiberaDrawCpuSpriteGpu) == 80 && sizeof(LiberaCpuSpriteGpuInput) == 16 && sizeof(LiberaCpuSpriteGpuBox) == 56,
    "C ABI layouts of liberafx/Renderer.h");
static_assert(LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM == static_cast<int>(Source::Custom) &&
    LIBERA_CPU_SPRITE_GPU_INPUT_ORIENTATION == static_cast<int>(Source::Orientation), "input sources follow Core's");
static_assert(LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE == static_cast<int>(CpuSpriteProgram::PositionSource::DrawnParticle) &&
    LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT == static_cast<int>(CpuSpriteProgram::SizeSource::Constant), "sources follow Core's");

auto particles(const LiberaRenderParticle* values) -> const RenderParticle*
{
    return reinterpret_cast<const RenderParticle*>(values);
}

auto box(const LiberaCpuSpriteGpuBox& in) -> CpuSpriteGpuBox
{
    auto out = CpuSpriteGpuBox{};
    std::copy(in.min, in.min + 3, out.min);
    std::copy(in.max, in.max + 3, out.max);
    out.valid = in.valid != 0;
    return out;
}
} // namespace interop_cpu_sprite_gpu_detail
using namespace interop_cpu_sprite_gpu_detail;

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_cpu_sprite_gpu(LiberaRenderDescriptionHandle description,
    uint32_t index, LiberaDrawCpuSpriteGpu* info)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!info || info->structSize < sizeof(std::uint32_t) || index >= description->description.draws.size())
        return LIBERA_INVALID_ARGUMENT;
    const auto& draw = description->description.draws[index];
    auto full = LiberaDrawCpuSpriteGpu{};
    full.structSize = sizeof(full);
    std::fill(std::begin(full.slots), std::end(full.slots), -1);
    if (draw.gpuRenderGraph && draw.gpuRenderGraph->program) {
        const auto& gpu = *draw.gpuRenderGraph;
        full.hasProgram = 1;
        full.stride = gpu.program->stride;
        full.instructions = gpu.program->instructions;
        full.registers = gpu.program->registers;
        std::copy(gpu.program->slots.begin(), gpu.program->slots.end(), full.slots);
        full.customStride = gpu.customStride;
        full.inputCount = static_cast<std::uint32_t>(gpu.inputs.size());
        full.positionSource = static_cast<std::uint32_t>(gpu.positionSource);
        full.sizeSource = static_cast<std::uint32_t>(gpu.sizeSource);
        full.particleLayout = gpu.particleLayout;
        full.sizeConstant[0] = gpu.sizeConstant[0];
        full.sizeConstant[1] = gpu.sizeConstant[1];
    }
    const auto size = std::min<std::uint32_t>(info->structSize, sizeof(full));
    std::memcpy(info, &full, size);
    info->structSize = size;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_pack(const LiberaCpuSpriteGpuInput* inputs, uint32_t inputCount,
    uint32_t customStride, uint32_t particleLayout, const LiberaRenderParticle* values, uint64_t count, const double* custom, uint32_t customSlots,
    uint32_t* particleWords, float* customWords, const float* randoms)
{
    if ((inputCount && !inputs) || customStride > 64 || count > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto program = CpuSpriteProgram{};
    program.customStride = customStride;
    program.particleLayout = particleLayout;
    program.inputs.reserve(inputCount);
    for (auto index = 0u; index < inputCount; ++index) {
        const auto& input = inputs[index];
        if (input.source > LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM || input.offset + input.width > customStride)
            return LIBERA_INVALID_ARGUMENT;
        program.inputs.push_back({static_cast<Source>(input.source), input.index, input.offset, input.width});
    }
    return interop_detail::toLiberaResult(packCpuSpriteGpuParticles(program, particles(values), static_cast<std::size_t>(count),
        custom, customSlots, particleWords, customWords, randoms));
}

LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_position_box(const LiberaRenderParticle* values, uint64_t count,
    const double rows[12], LiberaCpuSpriteGpuBox* outBox)
{
    if ((count && !values) || !rows || !outBox || count > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    const auto result = cpuSpriteGpuPositionBox(particles(values), static_cast<std::size_t>(count), rows);
    *outBox = LiberaCpuSpriteGpuBox{};
    std::copy(result.min, result.min + 3, outBox->min);
    std::copy(result.max, result.max + 3, outBox->max);
    outBox->valid = result.valid ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_reach(const float* instances, uint64_t count, const double meshCentre[3],
    const double meshExtent[3], const LiberaCpuSpriteGpuBox* positions, double* outReach)
{
    if ((count && !instances) || !meshCentre || !meshExtent || !positions || !outReach || count > SIZE_MAX)
        return LIBERA_INVALID_ARGUMENT;
    *outReach = cpuSpriteGpuReach(instances, static_cast<std::size_t>(count), meshCentre, meshExtent, box(*positions));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_size_reach(uint32_t sizeSource, const double sizeConstant[2],
    const LiberaRenderParticle* values, uint64_t count, double sizeScale, double lengthScale, double* outReach)
{
    if (sizeSource > LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT || (count && !values) || !outReach || count > SIZE_MAX ||
        (sizeSource == LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT && !sizeConstant))
        return LIBERA_INVALID_ARGUMENT;
    auto program = CpuSpriteProgram{};
    program.sizeSource = static_cast<CpuSpriteProgram::SizeSource>(sizeSource);
    if (sizeConstant) {
        program.sizeConstant[0] = sizeConstant[0];
        program.sizeConstant[1] = sizeConstant[1];
    }
    *outReach = cpuSpriteGpuSizeReach(program, particles(values), static_cast<std::size_t>(count), sizeScale, lengthScale);
    return LIBERA_OK;
}
#endif
