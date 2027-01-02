// See LiberaFxGodotFluidGrids.h.
#include "LiberaFxGodotFluidGrids.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto makeFluidField(const gpu_payload::FluidField& described) -> std::shared_ptr<FluidField>
{
    auto source = gpu::GpuSource::fluidGrid(gpu::loneReadbacks(), described);
    if (!source) return {}; // no tags
    auto field = std::make_shared<FluidField>();
    field->source = std::move(source);
    field->gpuGrid = described.gpuGrid;
    return field;
}

namespace {
auto fluidGrids() -> liberafx::gpu::FluidGridShare<RID>&
{
    static auto grids = liberafx::gpu::FluidGridShare<RID>{};
    return grids;
}
} // namespace

auto fluidStepSeconds(const SpawnableHost& host, const std::array<std::uint8_t, 16>& containerId, GeneratorInstanceId instanceId, int fixedStep,
    double elapsed, double delta, double& startTime) -> double
{
    auto stepped = delta;
    if (instanceId != 0)
    {
        auto scope = SpawnableScope{};
        scope.kind = SpawnableScopeKind::Instance;
        std::copy(containerId.begin(), containerId.end(), scope.containerId);
        scope.instanceId = instanceId;
        if (const auto pause = host.scopePause(scope); pause.can)
        {
            startTime = pause.start;
            auto ran = GpuStep{};
            if (fixedStep >= 0) return host.gpuStep(scope, static_cast<std::uint32_t>(fixedStep), ran) == Result::Ok && ran.runs ? ran.delta : 0;
            stepped = pause.stood < delta ? delta - pause.stood : 0;
        }
    }
    return std::min(stepped, std::max(0.0, elapsed - startTime));
}

auto fluidGridFrame() -> std::uint64_t
{
    return Engine::get_singleton()->get_process_frames();
}

static bool stepsApart = false;

auto fluidPicture() -> std::uint64_t { return stepsApart ? 0 : fluidGridFrame() + 1; }

static void waitForGraphicsCard()
{
    auto* device = RenderingServer::get_singleton()->get_rendering_device();
    if (!device) return;
    const auto last = device->storage_buffer_create(4);
    if (!last.is_valid()) return;
    device->buffer_get_data(last); // all that was sent before is done then
    device->free_rid(last);
}

FluidStepApart::FluidStepApart() { stepsApart = true; }
FluidStepApart::~FluidStepApart()
{
    stepsApart = false;
    if (auto* server = RenderingServer::get_singleton()) server->call_on_render_thread(callable_mp_static(&waitForGraphicsCard));
}

void beginFluidGrid(RenderingDevice& device, FluidField& field)
{
    const auto bytes = field.gpuGrid.cellCount() * 16u;
    fluidGrids().beginStep(field.source->gridId(), [&](const RID& now, RID& before) {
        if (!before.is_valid()) before = device.storage_buffer_create(bytes);
        return before.is_valid() && device.buffer_copy(now, before, 0, 0, bytes) == OK;
    });
}

void fluidGridMade(FluidField& field, const RID& grid, const std::array<double, 16>& domainToEffect)
{
    fluidGrids().made(field.source->gridId(), grid, field.gpuGrid, domainToEffect, field.frame.load());
    ++field.grids;
}

void removeFluidGrid(RenderingDevice& device, FluidField& field)
{
    const auto before = fluidGrids().remove(field.source->gridId());
    if (before.is_valid()) device.free_rid(before);
}

auto uploadWorldFieldWords(RenderingDevice& device, const RID& buffer, PackedByteArray& words, std::uint32_t count, std::uint32_t upload,
    std::uint64_t frame, bool late, SentStillWords& sent) -> bool
{
    struct Copy { RID source; std::uint32_t target, bytes; };
    auto copies = std::vector<Copy>{};
    if (liberafx::world_field_pack::fluidGridCount(reinterpret_cast<const std::uint32_t*>(words.ptr()), count) != 0)
        fluidGrids().place(reinterpret_cast<std::uint32_t*>(words.ptrw()), count, frame, late,
            [&](const RID& cells, std::uint32_t word, std::uint32_t cellCount) { copies.push_back({cells, word * 4u, cellCount * 16u}); });
    const auto still = liberafx::world_field_pack::stillWords(reinterpret_cast<const std::uint32_t*>(words.ptr()), count);
    const auto stillEnd = still.at + still.count;
    if (still.count != 0 && stillEnd <= upload && sent.buffer == buffer && sent.words == still)
    {
        if (device.buffer_update(buffer, 0, still.at * 4u, words) != OK) return false;
        if (stillEnd < upload && device.buffer_update(buffer, stillEnd * 4u, (upload - stillEnd) * 4u, words.slice(stillEnd * 4u, upload * 4u)) != OK)
            return false;
    }
    else
    {
        if (device.buffer_update(buffer, 0, upload * 4u, words) != OK) return false;
        sent = {buffer, still};
    }
    for (const auto& copy : copies)
        if (device.buffer_copy(copy.source, buffer, 0, copy.target, copy.bytes) != OK) return false;
    return true;
}

auto FluidWorldFields::upload(RenderingDevice& device, PackedByteArray& words, std::uint64_t frame, bool late, std::uint32_t& blockWords) -> bool
{
    const auto count = static_cast<std::uint32_t>(words.size() / 4);
    const auto wanted = liberafx::world_field_pack::blockWords(reinterpret_cast<const std::uint32_t*>(words.ptr()), count);
    constexpr auto most = std::numeric_limits<std::uint32_t>::max() / 4u; // a buffer is at most 4 GiB - 4 bytes
    if (wanted > most) return false;
    blockWords = static_cast<std::uint32_t>(wanted);
    if (blockWords > capacity)
    {
        const auto larger = std::max(blockWords, capacity > most / 2u ? most : capacity * 2u);
        const auto made = device.storage_buffer_create(larger * 4u);
        if (!made.is_valid()) return false;
        release(device); // the sets that name it go too
        buffer = made;
        capacity = larger;
    }
    return uploadWorldFieldWords(device, buffer, words, count, count, frame, late, sent);
}

void FluidWorldFields::release(RenderingDevice& device)
{
    if (buffer.is_valid()) device.free_rid(buffer);
    buffer = RID{};
    capacity = 0;
}

} // namespace liberafx::godot_adapter::gpu_detail
