#pragma once

#include "liberafx/LbCpuRibbonOwner.h"

namespace liberafx::topology {

// Experimental explicit profile. Invalid defaults force callers to provide
// every choice; this type is not a wire format or an authoring setting.
enum class CpuTopologyScalarSource : std::uint8_t { ParticleAlpha = 1 };
enum class CpuTopologyScalarDestination : std::uint8_t { SpriteAlpha = 1 };
enum class CpuTopologySelf : std::uint8_t { Exclude = 1, Include = 2 };
struct CpuTopologyAlphaOperation final {
    CpuTopologyScalarSource source = static_cast<CpuTopologyScalarSource>(0);
    CpuTopologyScalarDestination destination = static_cast<CpuTopologyScalarDestination>(0);
    Direction direction = static_cast<Direction>(255);
    Aggregate aggregate = static_cast<Aggregate>(255);
    EmptyNeighbors empty = static_cast<EmptyNeighbors>(255);
    std::uint32_t relation = 0;
    std::size_t budget = 0;
    CpuTopologySelf self = static_cast<CpuTopologySelf>(0);
};

inline constexpr std::size_t cpuTopologyAlphaMaxParticles = 256;
inline constexpr std::size_t cpuTopologyAlphaMaxEdges = 256;
inline constexpr std::size_t cpuTopologyAlphaMaxBudget = 256 * 257;

struct CpuTopologyAlphaWorkspace final {
    std::size_t* alignment = nullptr;
    std::size_t alignmentCapacity = 0;
    std::size_t* neighbors = nullptr;
    std::size_t neighborCapacity = 0;
    double* input = nullptr;
    double* result = nullptr;
    std::size_t valueCapacity = 0;
};

// Call synchronously inside visitChain. Evaluates one pass using current
// captured, finite [0,1] alpha and the specified Chain relation/direction;
// weights are ignored and empty handling is explicit. Only relation 1 and
// the source/destination above are supported. Output is a complete copy in
// the captured CPU active order, with only color[3] replaced. It is render
// data, never a simulation mutation. On any failure output and written are
// unchanged; workspace is unspecified. All active spans, frame, operation
// and written must be mutually disjoint. They are checked before
// writes. No allocation, retained pointer, callback or renderer submission.
// The caller must discard results after any epoch/scope invalidation and
// independently establish material interpretation and consumer retirement.
LIBRA_RUNTIME_CORE_API Result evaluateCpuTopologyAlpha(const CpuTopologyChainFrame& frame,
    const CpuTopologyAlphaOperation& operation, CpuTopologyAlphaWorkspace workspace,
    CpuParticleSnapshot* output, std::size_t capacity, std::size_t& written) noexcept;

}
