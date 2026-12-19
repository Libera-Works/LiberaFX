#pragma once

#include "liberafx/LbVfxRuntime.h"

namespace liberafx {

// Immutable logical descriptors registered by the v9 bytecode reader.
LIBERA_RUNTIME_CORE_API const LogicalNodeDescriptor* logicalNodes(std::size_t& count) noexcept;

// #151: the Compare node for the CPU particle batch path, which keeps each particle's previous condition in a column of
// its own (LbCpuParticleBatch.cpp). The operation codes are the node's: 0 <, 1 <=, 2 ==, 3 !=, 4 >=, 5 >.
struct CompareSettings final {
    std::uint8_t operation = 0;
    bool risingEdge = false; // emits only when the condition turns true; else on every update it is true
};
// False when `descriptor` is not Compare or its update would refuse the configuration.
LIBERA_RUNTIME_CORE_API bool compareSettings(const LogicalNodeDescriptor* descriptor, std::uint32_t configuration,
    CompareSettings& out) noexcept;
// The previous condition inside a Compare node's VM state.
LIBERA_RUNTIME_CORE_API bool comparePrevious(const void* state) noexcept;
LIBERA_RUNTIME_CORE_API void setComparePrevious(void* state, bool condition) noexcept;

}
