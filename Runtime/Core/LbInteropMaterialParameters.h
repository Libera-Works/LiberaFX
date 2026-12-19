#pragma once

// #300 a draw's or GPU renderer's material parameter blocks as LiberaMaterialParameterBlock rows (the two descriptions' C ABI).
#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbInteropDrawDescription.h"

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
        std::memcpy(rows[index].value, block.value, sizeof(block.value));
    }
    return LIBERA_OK;
}

} // namespace liberafx::draw::detail
