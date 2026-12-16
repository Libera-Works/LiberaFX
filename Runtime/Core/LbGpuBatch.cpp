// #274: which GPU programs run their instances together (liberafx/gpu/LbGpuBatch.h).
#include "liberafx/gpu/LbGpuBatch.h"

namespace liberafx::gpu_batch {
namespace {

auto word(const std::vector<std::uint8_t>& packet, std::size_t index) noexcept -> std::uint32_t
{
    const auto at = index * 4;
    if (at + 4 > packet.size()) return 0;
    return std::uint32_t(packet[at]) | std::uint32_t(packet[at + 1]) << 8 | std::uint32_t(packet[at + 2]) << 16 |
        std::uint32_t(packet[at + 3]) << 24;
}

// LGPK: 16 header words (instruction count word 3, records-events flag word 14), then 8 words per instruction.
auto readsWorldOrEvents(const std::vector<std::uint8_t>& packet, bool& events) noexcept -> bool
{
    events = events || word(packet, 14) != 0;
    const auto count = word(packet, 3);
    for (std::uint32_t n = 0; n < count && 16 + std::size_t(n) * 8 < packet.size() / 4; ++n) {
        const auto op = word(packet, 16 + std::size_t(n) * 8) & 0xffffu;
        if (op == 54 || (op >= 57 && op <= 59)) return true; // World Field, Point Set sample / read / count
        if (op == 69) events = true;                          // Emit Event
    }
    return false;
}

} // namespace

auto fallbackName(Fallback value) noexcept -> const char*
{
    switch (value) {
    case Fallback::None: return "batch";
    case Fallback::Single: return "single";
    case Fallback::Disabled: return "disabled";
    case Fallback::Topology: return "topology";
    case Fallback::Constraints: return "constraints";
    case Fallback::Events: return "events";
    case Fallback::PointSetPublish: return "pointSetPublish";
    case Fallback::ParticleFields: return "particleFields";
    case Fallback::InstanceFluid: return "instanceFluid";
    case Fallback::WorldFields: return "worldFields";
    case Fallback::Count: break;
    }
    return "unknown";
}

auto programFallback(const gpu_payload::Program& program) noexcept -> Fallback
{
    if (!program.topologyDraws.empty()) return Fallback::Topology;
    if (program.constraints) return Fallback::Constraints;
    auto events = program.eventSpawn.has_value();
    auto world = false;
    for (const auto& kernel : program.kernels) world = readsWorldOrEvents(kernel.packet, events) || world;
    if (events) return Fallback::Events;
    if (!program.pointSetPublishes.empty()) return Fallback::PointSetPublish;
    if (!program.particleFields.empty() || program.fieldSource) return Fallback::ParticleFields;
    for (const auto& resource : program.resources)
        if (resource.producer) return Fallback::InstanceFluid;
    if (world) return Fallback::WorldFields;
    return Fallback::None;
}

} // namespace liberafx::gpu_batch
