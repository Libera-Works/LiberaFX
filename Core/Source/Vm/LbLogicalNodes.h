#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"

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

// #151: the Logical nodes whose state changes while Signals run, for the CPU particle batch path.
enum class GateKind : std::uint8_t {
    And,        // slots 0 a, 1 b, 2 reset. The inputs that arrived (bits 0 and 1) are kept between updates.
    AndUpdate,  // the same within one update
    Or,         // slots 0 a, 1 b, 2 reset
    Pulse,      // Signal to Number: slots 0 signal, 1 reset
    Latch,
    Counter,
    Quality     // Quality Branch: slot 0; branch 0 when the host's quality passes, else branch 1
};
struct GateSettings final {
    GateKind kind = GateKind::Or;
    std::uint8_t signalInputs = 0, branches = 0;
    std::uint8_t comparison = 0, tier = 0; // Quality
    // Whether an update leaves something for the next one (gateState).
    auto keepsState() const noexcept -> bool
    {
        return kind != GateKind::AndUpdate && kind != GateKind::Or && kind != GateKind::Pulse;
    }
};
// The count at which Signal to Number refuses another Signal.
inline constexpr double kLbGateCounterLimit = 9007199254740991.0;
// False when `descriptor` is none of them or would refuse the configuration.
LIBERA_RUNTIME_CORE_API bool gateSettings(const LogicalNodeDescriptor* descriptor, std::uint32_t configuration,
    GateSettings& out) noexcept;
// What the node's VM state keeps between updates: the inputs of And, the latch, the count, the last quality result.
LIBERA_RUNTIME_CORE_API double gateState(GateKind kind, const void* state) noexcept;
// Only for kinds that keep state.
LIBERA_RUNTIME_CORE_API void setGateState(GateKind kind, void* state, double value) noexcept;

// #151: a node of Previous Value, for the CPU particle batch path. A particle stage evaluates it at most once per step, at a
// later time each step, so all it needs of the last evaluation is that there was one and its input.
struct TemporalSettings final {
    std::uint8_t width = 0; // of the input; 0: Has previous
    bool snapshot = false;  // gives the input itself, not the one before
};
LIBERA_RUNTIME_CORE_API bool temporalSettings(const LogicalNodeDescriptor* descriptor, std::uint32_t configuration,
    TemporalSettings& out) noexcept;
// The last input inside the node's VM state; false when there was none.
LIBERA_RUNTIME_CORE_API bool temporalInput(const void* state, double out[4]) noexcept;
LIBERA_RUNTIME_CORE_API void setTemporalInput(void* state, bool evaluated, const double input[4]) noexcept;

}
