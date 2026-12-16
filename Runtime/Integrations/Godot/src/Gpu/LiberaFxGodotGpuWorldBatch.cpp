// #278 prototype B: pools across the players of one package (LiberaFxGodotGpuWorldBatch.h).
#include "LiberaFxGodotGpuWorldBatch.h"
#include "liberafx/gpu/LbGpuBatch.h"

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
struct World
{
    bool across = false;
    int depth = 0;
    GpuWorldBatchContext context;
    std::vector<GpuBatchCandidate> candidates;
    std::vector<std::function<Result()>> rests;
    std::deque<GpuBatchPool> pools;
    std::vector<GpuBatchRound> rounds;
    GpuWorldBatchMemory memory;
};

World& world()
{
    static World instance;
    return instance;
}

} // namespace

void setGpuBatchAcrossPlayers(bool enabled) noexcept
{
    world().across = enabled;
}

auto gpuBatchAcrossPlayers() noexcept -> bool
{
    return world().across;
}

void beginGpuWorldBatch() noexcept
{
    ++world().depth;
}

auto gpuWorldBatchOpen() noexcept -> bool
{
    return world().across && world().depth > 0 && gpuBatching();
}

void addGpuWorldBatch(const GpuWorldBatchContext& context, std::vector<Emitter>& emitters, double elapsed, double delta,
    double spawnPerSecond, std::vector<bool>& batched, std::function<Result()> rest)
{
    auto& state = world();
    if (!state.context.device) state.context = context;
    batched.assign(emitters.size(), false);
    for (auto index = std::size_t{}; index < emitters.size(); ++index)
    {
        if (!fitsGpuBatch(emitters[index])) continue;
        batched[index] = true;
        state.candidates.push_back({&emitters[index], elapsed, delta, spawnPerSecond});
    }
    state.rests.push_back(std::move(rest));
}

auto endGpuWorldBatch() -> Result
{
    auto& state = world();
    if (state.depth <= 0 || --state.depth > 0) return Result::Ok;
    if (state.rests.empty() || !state.context.run) return Result::Ok;
    const auto result = state.context.run([&]() -> Result {
        auto& device = *state.context.device;
        state.rounds.clear();
        for (auto& pool : state.pools) pool.used = false;
        auto batched = std::vector<bool>{};
        if (!prepareGpuBatchCandidates(device, state.context.shader, state.context.fieldSampler, state.context.emptyField,
                state.context.standIns, state.candidates, 1, state.pools, state.rounds, batched))
            return Result::NotReady;
        if (!state.rounds.empty())
        {
            const auto list = device.compute_list_begin();
            if (list < 0) return Result::NotReady;
            countGpuDispatch(1, 0, 0);
            device.compute_list_bind_compute_pipeline(list, state.context.pipeline);
            auto parameters = godot::PackedByteArray{};
            parameters.resize(kLbPushConstantBytes);
            recordGpuBatches(device, list, parameters, state.rounds);
            device.compute_list_end();
            if (!finishGpuBatches(device, state.rounds)) return Result::NotReady;
        }
        auto result = Result::Ok;
        for (auto& rest : state.rests)
        {
            const auto part = rest();
            if (result == Result::Ok) result = part;
        }
        state.memory = {};
        for (const auto& pool : state.pools)
        {
            state.memory.bytes += gpuBatchPoolBytes(pool);
            state.memory.slotsAllocated += pool.slots;
            state.memory.pools += pool.particles.is_valid() ? 1 : 0;
        }
        for (const auto& round : state.rounds) state.memory.slotsUsed += round.members.size();
        return result;
    });
    state.candidates.clear();
    state.rests.clear();
    state.rounds.clear();
    return result;
}

auto gpuWorldBatchMemory() noexcept -> GpuWorldBatchMemory
{
    return world().memory;
}

void releaseGpuWorldBatch()
{
    auto& state = world();
    if (state.context.run && !state.pools.empty())
        (void)state.context.run([&]() -> Result {
            releaseGpuBatchPools(*state.context.device, state.pools);
            return Result::Ok;
        });
    state.pools.clear();
    state.context = {};
    state.memory = {};
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
