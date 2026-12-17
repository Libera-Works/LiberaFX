// #278: the world scope, pools stepped across players (LiberaFxGodotGpuWorldBatch.h).
#include "LiberaFxGodotGpuWorldBatch.h"
#include "LiberaFxGodotGpuPool.h"
#include "liberafx/gpu/LbGpuBatch.h"

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
struct World
{
    int depth = 0;
    GpuWorldBatchContext context;
    std::vector<GpuBatchCandidate> candidates;
    std::vector<std::function<Result()>> rests;
    std::vector<GpuBatchRound> rounds;
};

World& world()
{
    static World instance;
    return instance;
}

} // namespace

void beginGpuWorldBatch() noexcept
{
    ++world().depth;
}

auto gpuWorldBatchOpen() noexcept -> bool
{
    return world().depth > 0 && gpuBatching();
}

void addGpuWorldBatch(const GpuWorldBatchContext& context, std::vector<Emitter>& emitters, double elapsed, double delta,
    double spawnPerSecond, std::vector<bool>& batched, std::function<Result()> rest)
{
    auto& state = world();
    if (!state.context.device) state.context = context;
    batched.assign(emitters.size(), false);
    for (auto index = std::size_t{}; index < emitters.size(); ++index)
    {
        if (!canJoinGpuBatch(emitters[index])) continue;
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
        auto batched = std::vector<bool>{};
        const auto onePlayer = state.rests.size() == 1 && state.context.rounds != nullptr;
        auto& rounds = onePlayer ? *state.context.rounds : state.rounds;
        rounds.clear();
        if (!prepareGpuBatchCandidates(device, state.context.shader, state.context.fieldSampler, state.context.emptyField,
                state.context.standIns, state.candidates, 1, rounds, batched))
            return Result::NotReady;
        if (!onePlayer && !state.rounds.empty())
        {
            const auto list = device.compute_list_begin();
            if (list < 0) return Result::NotReady;
            countGpuDispatch(1, 0, 0);
            device.compute_list_bind_compute_pipeline(list, state.context.pipeline);
            auto parameters = godot::PackedByteArray{};
            parameters.resize(kLbPushConstantBytes);
            recordGpuBatches(device, list, parameters, state.rounds);
            device.compute_list_end();
        }
        auto result = Result::Ok;
        for (auto& rest : state.rests)
        {
            const auto part = rest();
            if (result == Result::Ok) result = part;
        }
        return result;
    });
    state.candidates.clear();
    state.rests.clear();
    state.rounds.clear();
    state.context = {}; // the next scope takes its first player's (this one's may be gone by then)
    return result;
}

void releaseGpuWorldBatch()
{
    auto& state = world();
    state.candidates.clear();
    state.rests.clear();
    state.rounds.clear();
    state.context = {};
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
