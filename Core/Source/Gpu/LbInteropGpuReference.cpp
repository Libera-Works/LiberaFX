// #291: the GPU interpreter's operand-only operations, compiled from the shader sources (GpuShared/LiberaMath.lsl,
// Random.lsl, GradientNoise.lsl, GpuSupport.lsl, GpuInterpreterCore.lsl; see GpuReference.cmake and LbLslCpp.h), behind the C ABI
// libera_gpu_pure_operation. The converter's tests and the engine GPU reference cases read the GPU's values here, so
// no hand-written copy of the shader maths exists (decision 2 of docs/design/shared-contracts.md).
#include "../Math/LbFloatPolicy.h"
#include "LbLslCpp.h"
#include "liberafx/LiberaFX.h"

#include <cstdint>
#include <type_traits>

namespace liberafx::gpu_reference
{
// The buffers the shader modules declare. Only Curve LUT (opcode 77) reads Instructions, for its constant pool: the
// packet seen here is a header with no instructions, then the caller's constant words.
struct ReferencePacket final
{
    const std::uint32_t* constants = nullptr;
    std::uint32_t constantWords = 0;
};

thread_local ReferencePacket gPacket{};
static_assert(std::is_trivially_destructible_v<decltype(gPacket)>);

inline auto loadInstructions(uint row) noexcept -> uint4
{
    if (row < 4u) return {};
    const auto first = (row - 4u) * 4u;
    auto word = [first](uint lane) noexcept -> uint
    { return first + lane < gPacket.constantWords ? gPacket.constants[first + lane] : 0u; };
    return {word(0u), word(1u), word(2u), word(3u)};
}

inline auto loadRegisters(uint) noexcept -> uint { return 0u; }
inline void storeRegisters(uint, uint) noexcept {}

#define LIBERA_DECLARATIONS
#define LIBERA_LOOP
#define LIBERA_LOAD(buffer, index) load##buffer(index)
#define LIBERA_STORE(buffer, index, value) store##buffer(index, value)
#include "LiberaMath.lsl.inl"
#include "Random.lsl.inl"
#include "VmFormulas.generated.lsl.inl"
#include "GradientNoise.lsl.inl"
#include "GpuSupport.lsl.inl"
#include "GpuLayout.generated.lsl.inl"
#include "GpuOperations.generated.lsl.inl"
#include "GpuInterpreterCore.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_LOOP
#undef LIBERA_LOAD
#undef LIBERA_STORE
} // namespace liberafx::gpu_reference

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pure_operation(const uint32_t instruction[8],
    const uint32_t operands[16], const uint32_t* constants, uint32_t constantWords, uint32_t result[4])
{
    using namespace liberafx::gpu_reference;
    if (!instruction || !operands || !result || (constantWords != 0 && !constants)) return LIBERA_INVALID_ARGUMENT;
    const auto first = uint4{instruction[0], instruction[1], instruction[2], instruction[3]};
    const auto second = uint4{instruction[4], instruction[5], instruction[6], instruction[7]};
    // The lanes that the operand's type does not have are 0, as LiberaGpuLoadOperand gives them to the shader.
    auto operand = [operands, instruction](unsigned index) noexcept
    {
        const auto lanes = LiberaGpuLanes(LiberaGpuOperandType(instruction[2u + index]));
        auto word = [&](unsigned lane) noexcept { return lane < lanes ? operands[index * 4u + lane] : 0u; };
        return uint4{word(0u), word(1u), word(2u), word(3u)};
    };
    gPacket = {constants, constantWords};
    auto value = uint4{};
    const auto known = LiberaGpuPureOperation(first.x & 0xffffu, first.x >> 16u, first, second, operand(0), operand(1),
        operand(2), operand(3), value);
    gPacket = {};
    if (!known) return LIBERA_INVALID_ARGUMENT;
    result[0] = value.x;
    result[1] = value.y;
    result[2] = value.z;
    result[3] = value.w;
    return LIBERA_OK;
}
