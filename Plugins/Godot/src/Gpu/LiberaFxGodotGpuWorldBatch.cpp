// #278, #574: what the pooled systems put off, across players (LiberaFxGodotGpuWorldBatch.h).
#include "LiberaFxGodotGpuWorldBatch.h"
#include "LiberaFxGodotGpuBlend.h"
#include "LiberaFxGodotGpuPool.h"
#include "liberafx/engine/Gpu/LbGpuStepOrder.h"

#include <array>
#include <cstring>

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
using Mappings = std::array<float, kLbFieldMappingBytes / 4>;

struct Entry
{
    Emitter* emitter = nullptr;
    bool copy = false;
    std::size_t step = 0; // of inputs and mappings
};

struct World
{
    int depth = 0;
    std::uint64_t number = 1; // of what waits now; another one after each run
    GpuWorldBatchContext context;
    gpu_batch::StepOrder order;
    std::vector<Entry> entries; // by the numbers of order
    std::vector<gpu_work::ParticleStepInput> inputs;
    std::vector<Mappings> mappings;
    std::vector<std::function<Result()>> rests;
    // What goes into one compute list: first the copies, then the steps.
    std::vector<Emitter*> copies;
    std::vector<const Entry*> alone;
    std::vector<GpuBatchMember> members;
    std::vector<GpuBatchRound> batches;
    std::uint64_t list = 0;

    void clear()
    {
        order.clear();
        entries.clear();
        inputs.clear();
        mappings.clear();
        rests.clear();
        copies.clear();
        alone.clear();
        batches.clear();
        context = {}; // the next one takes its first player's (this one's may be gone by then)
        ++number;
    }
};

World& world()
{
    static World instance;
    return instance;
}

void add(Emitter& emitter, bool step, std::size_t index)
{
    const auto& resources = emitter.particleResources();
    const auto& place = resources.poolPlace.place;
    auto entry = gpu_batch::StepEntry{};
    entry.system = std::uint64_t{place.chunk} << 32 | place.slot; // a slot has one system
    entry.step = step;
    entry.place = place;
    for (auto slot = std::size_t{}; slot < entry.textures.size(); ++slot) entry.textures[slot] = static_cast<std::uint64_t>(resources.flowMaps[slot].get_id());
    world().order.add(entry);
    world().entries.push_back({&emitter, !step, index});
}

// The copies and steps collected so far, in one compute list.
auto runList(RenderingDevice& device, const GpuStepContext& context) -> bool
{
    auto& state = world();
    auto ok = true;
    for (auto* emitter : state.copies) ok = captureRenderPrevious(device, *emitter) && ok;
    for (const auto* entry : state.alone)
    {
        const auto& resources = entry->emitter->particleResources();
        auto rows = PackedByteArray{};
        rows.resize(kLbFieldMappingBytes);
        std::memcpy(rows.ptrw(), state.mappings[entry->step].data(), kLbFieldMappingBytes);
        ok = device.buffer_update(resources.fieldMappingStorage, 0, kLbFieldMappingBytes, rows) == OK && ok;
        countGpuDispatch(0, 0, 1);
    }
    if (!state.alone.empty() || !state.batches.empty())
    {
        auto list = device.compute_list_begin();
        if (list >= 0)
        {
            countGpuDispatch(1, 0, 0);
            for (const auto* entry : state.alone) ok = recordParticleStep(device, list, context, *entry->emitter, state.inputs[entry->step]) && ok;
            for (auto* batch : state.batches) ok = recordGpuBatch(device, context, list, batch) && ok;
            device.compute_list_end();
        }
        else ok = false;
    }
    state.copies.clear();
    state.alone.clear();
    state.batches.clear();
    ++state.list;
    return ok;
}
} // namespace

void beginGpuWorldBatch() noexcept
{
    ++world().depth;
}

auto gpuWorldBatchOpen() noexcept -> bool
{
    return world().depth > 0;
}

void addGpuWorldCopy(Emitter& emitter)
{
    add(emitter, false, 0);
}

void addGpuWorldStep(Emitter& emitter, const gpu_work::ParticleStepInput& input)
{
    auto& state = world();
    state.inputs.push_back(input);
    std::memcpy(state.mappings.emplace_back().data(), emitter.particleResources().fieldMappingData.ptr(), kLbFieldMappingBytes);
    add(emitter, true, state.inputs.size() - 1);
}

auto addGpuWorldRest(GpuWorldBatchContext context, std::function<Result()> rest) -> std::uint64_t
{
    auto& state = world();
    if (!state.context.device) state.context = std::move(context);
    if (rest) state.rests.push_back(std::move(rest));
    return state.number;
}

auto runGpuWorldBatch() -> Result
{
    auto& state = world();
    if (!state.context.device) return Result::Ok;
    auto& device = *state.context.device;
    const auto& context = state.context.step;
    for (auto index = std::size_t{}; index < state.inputs.size(); ++index) state.inputs[index].fieldMappings = state.mappings[index].data();
    auto ok = true;
    ++state.list;
    beginGpuBatches();
    const auto& runs = state.order.plan();
    const auto& order = state.order.entries();
    for (const auto& run : runs)
    {
        // One list holds a system once: its next step, or a copy of it, reads what this one wrote.
        for (auto index = run.first; index < run.first + run.count; ++index)
            if (state.entries[order[index]].emitter->particleResources().stepList == state.list)
            {
                ok = runList(device, context) && ok;
                break;
            }
        const auto& first = state.entries[order[run.first]];
        if (first.copy)
        {
            state.copies.push_back(first.emitter);
            continue;
        }
        state.members.clear();
        for (auto index = run.first; index < run.first + run.count; ++index)
        {
            const auto& entry = state.entries[order[index]];
            entry.emitter->particleResources().stepList = state.list;
            state.members.push_back({entry.emitter, &state.inputs[entry.step]});
        }
        if (!run.batch) state.alone.push_back(&first);
        else if (auto* batch = prepareGpuBatch(device, context, state.members)) state.batches.push_back(batch);
        else ok = false;
    }
    ok = runList(device, context) && ok;
    auto result = ok ? Result::Ok : Result::NotReady;
    for (auto& rest : state.rests)
    {
        const auto part = rest();
        if (result == Result::Ok) result = part;
    }
    state.clear();
    return result;
}

void settleGpuWorldBatch(std::uint64_t added)
{
    auto& state = world();
    if (added != state.number || !state.context.run) return;
    const auto run = state.context.run; // the context goes with the run
    (void)run([] { return runGpuWorldBatch(); });
}

auto endGpuWorldBatch() -> Result
{
    auto& state = world();
    if (state.depth <= 0 || --state.depth > 0 || !state.context.run) return Result::Ok;
    const auto run = state.context.run;
    return run([] { return runGpuWorldBatch(); });
}

void releaseGpuWorldBatch()
{
    world().clear();
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
