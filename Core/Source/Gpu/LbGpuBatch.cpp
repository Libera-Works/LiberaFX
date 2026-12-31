// #274: which GPU programs run their instances together (liberafx/engine/Gpu/LbGpuBatch.h).
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"

#include <cstring>

namespace liberafx::gpu_batch {
namespace {

using Op = gpu::LbGpuInstruction;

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
        const auto op = Op{word(packet, 16 + std::size_t(n) * 8) & 0xffffu};
        if (op == Op::WorldField || (op >= Op::PointSetSample && op <= Op::PointSetCount)) return true;
        if (op == Op::EmitEvent) events = true;
    }
    return false;
}

// Word `index` of a slot's Instances rows.
constexpr auto kLbStartWord = std::uint32_t{0}, kLbCountWord = std::uint32_t{1}, kLbFirstThreadWord = std::uint32_t{29};

auto rowAt(std::uint32_t slot, std::uint32_t index) noexcept -> std::size_t
{
    return (std::size_t{slot} * kLbInstanceRows * 4 + index) * 4;
}

auto rowWord(const std::uint8_t* rows, std::uint32_t slot, std::uint32_t index) noexcept -> std::uint32_t
{
    auto value = std::uint32_t{0};
    std::memcpy(&value, rows + rowAt(slot, index), sizeof(value));
    return value;
}

} // namespace

auto assignSpawnThreads(std::uint8_t* rows, std::uint32_t slots, std::uint32_t capacity) noexcept -> std::uint32_t
{
    auto threads = std::uint32_t{0};
    for (auto slot = std::uint32_t{0}; slot < slots; ++slot) {
        std::memcpy(rows + rowAt(slot, kLbFirstThreadWord), &threads, sizeof(threads));
        threads += spawnThreads(rowWord(rows, slot, kLbCountWord), capacity);
    }
    return threads;
}

auto spawnThread(const std::uint8_t* rows, std::uint32_t slots, std::uint32_t capacity, std::uint32_t n) noexcept -> std::uint32_t
{
    if (slots == 0 || capacity == 0) return 0xffffffffu;
    auto slot = std::uint32_t{0};
    for (auto end = slots; end - slot > 1;) {
        const auto middle = slot + (end - slot) / 2;
        if (rowWord(rows, middle, kLbFirstThreadWord) <= n) slot = middle;
        else end = middle;
    }
    const auto offset = n - rowWord(rows, slot, kLbFirstThreadWord);
    if (offset >= spawnThreads(rowWord(rows, slot, kLbCountWord), capacity)) return 0xffffffffu;
    return slot * capacity + (rowWord(rows, slot, kLbStartWord) + offset) % capacity;
}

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
    if (!program.constraints.empty()) return Fallback::Constraints;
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
