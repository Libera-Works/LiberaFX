// LiberaEffectPlayer verification hooks (LIBERAFX_GODOT_TEST_HOOKS).
#include "LiberaFxGodotPlayer.h"

namespace liberafx::godot_adapter {

#ifdef LIBERAFX_GODOT_TEST_HOOKS
Dictionary LiberaEffectPlayer::_test_selected_gpu_spatial(std::int64_t operation)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || operation < 0 || operation > 22)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testSelectedSpatial(static_cast<std::uint32_t>(operation), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaEffectPlayer::_test_read_gpu_particles(std::int64_t emitter)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadParticleState(static_cast<std::size_t>(emitter), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaEffectPlayer::_test_read_gpu_topology(std::int64_t emitter, std::int64_t topology)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0 || topology < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadTopology(static_cast<std::size_t>(emitter), static_cast<std::size_t>(topology),
        fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

PackedFloat64Array LiberaEffectPlayer::_test_read_cpu_particles(const String& systemId)
{
    auto values = PackedFloat64Array{};
    auto id = std::array<std::uint8_t, 16>{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost || !parse_node_id(systemId, id)) return values;
    auto count = std::size_t{};
    if (playback_->packageHost->cpuParticleCount(SpawnableScope{}, id.data(), count) != Result::Ok) return values;
    auto batch = std::array<CpuParticleSnapshot, 256>{};
    for (auto first = std::size_t{}; first < count; first += batch.size()) {
        auto written = std::size_t{};
        if (playback_->packageHost->cpuParticleRead(SpawnableScope{}, id.data(), first, batch.data(), nullptr,
                std::min(batch.size(), count - first), written) != Result::Ok) break;
        for (auto index = std::size_t{}; index < written; ++index) {
            const auto& particle = batch[index];
            for (const auto value : {static_cast<double>(particle.id), particle.position[0], particle.position[1],
                     particle.position[2], particle.color[0], particle.color[1], particle.color[2], particle.color[3],
                     particle.size[0], particle.size[1]}) values.push_back(value);
        }
    }
    return values;
}

Dictionary LiberaEffectPlayer::_test_read_fluid_fields()
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        fields["result"] = code(Result::NotReady);
        fields["error"] = "No active Fluid2D package on the main thread";
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadFluidFields(fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

int LiberaEffectPlayer::_test_disable_fluid_source_and_zero_forces()
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        gpuError_ = "No active Fluid2D package on the main thread";
        return code(Result::NotReady);
    }
    return code(playback_->gpu->testDisableFluidSourceAndZeroForces(gpuError_));
}

int LiberaEffectPlayer::_test_set_fluid_pressure_iterations(std::int64_t iterations)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu ||
        iterations < 1 || iterations > 128) {
        gpuError_ = "Invalid test pressure iteration count or inactive Fluid2D package";
        return code(Result::InvalidArgument);
    }
    return code(playback_->gpu->testSetFluidPressureIterations(
        static_cast<std::uint32_t>(iterations), gpuError_));
}

int LiberaEffectPlayer::_test_set_fluid_draw_matrix(const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        gpuError_ = "No active Fluid2D package on the main thread";
        return code(Result::NotReady);
    }
    return code(playback_->gpu->testSetFluidDrawMatrix(values, gpuError_));
}
#endif

} // namespace liberafx::godot_adapter
