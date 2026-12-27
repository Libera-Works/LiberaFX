#pragma once

// #300 a draw's or GPU renderer's material parameter blocks as LiberaMaterialParameterBlock rows (the two descriptions' C ABI).
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/LiberaFX.h"

#include <array>
#include <cstring>

namespace liberafx::draw::detail {

inline auto copyMaterialParameterBlocks(const MaterialParameters& parameters, void* destination, std::uint64_t capacity,
    std::uint64_t* outCount) -> LiberaResult
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    const auto count = parameters.blocks.size();
    *outCount = count;
    if (count == 0) return LIBERA_OK;
    if (!destination || capacity < count) return LIBERA_INSUFFICIENT_WORK;
    auto* rows = static_cast<LiberaMaterialParameterBlock*>(destination);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& block = parameters.blocks[index];
        rows[index].channel = parameters.firstChannel + static_cast<std::uint32_t>(index) * 4u;
        rows[index].offset = block.offset;
        rows[index].use = static_cast<std::uint32_t>(parameters.use(index));
        std::memcpy(rows[index].value, block.value, sizeof(block.value));
    }
    return LIBERA_OK;
}

} // namespace liberafx::draw::detail

// The C description of a pass, for libera_material_parameter_constants and the GPU work lists.
namespace liberafx::interop_detail {

using MaterialParameterCopies = std::array<draw::MaterialParameterBlock, draw::kLbMaxMaterialParameterBlocks>;

// from points into copies and into pass. False: invalid.
auto readMaterialParameterPass(const LiberaMaterialParameterPass* pass, const LiberaMaterialParameterBlock* blocks, std::uint32_t blockCount,
    MaterialParameterCopies& copies, draw::MaterialParameterPass& from) -> bool;

} // namespace liberafx::interop_detail
