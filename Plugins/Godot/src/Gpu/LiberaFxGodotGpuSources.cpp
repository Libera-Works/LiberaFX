// See LiberaFxGodotGpuSources.h.
#include "LiberaFxGodotGpuSources.h"
#include "LiberaFxGodotGpuDetail.h"

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto scopeOf(const std::array<std::uint8_t, 16>& container, std::uint64_t instance) -> SpawnableScope
{
    auto scope = SpawnableScope{};
    if (instance == 0) return scope;
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, container.data(), container.size());
    scope.instanceId = instance;
    return scope;
}

auto HostSource::add(SpawnableHost& host, const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
    const std::array<std::uint8_t, 16>& node, String& error) -> Result
{
    if (!source || known) return Result::Ok;
    if (host.addGpuSource(source, scopeOf(container, instance), node.data()) != Result::Ok)
        return fail(error, "Cannot tell the effect which GPU particles or fluid it can read", Result::NotReady);
    known = true;
    return Result::Ok;
}

auto particleSources(const gpu_payload::Program& program) -> std::vector<GpuParticleSource>
{
    auto out = std::vector<GpuParticleSource>{};
    const auto add = [&](std::shared_ptr<gpu::GpuSource> source) {
        if (source) out.emplace_back().source = std::move(source);
    };
    if (program.fieldSource) add(gpu::GpuSource::points(gpu::loneReadbacks(), *program.fieldSource));
    for (const auto& field : program.particleFields) add(gpu::GpuSource::particleGrid(gpu::loneReadbacks(), field));
    return out;
}

auto recordParticleSources(RenderingDevice& device, GpuWorkProgramSpan programs, Emitter& emitter) -> bool
{
    static thread_local auto builder = gpu_work::Builder{};
    for (auto& item : emitter.fieldSources)
    {
        builder.reset();
        if (item.source->kind() == gpu::GpuSourceKind::Points) item.source->addPoints(builder, 0, emitter.capacity, emitter.particleLayout);
        else item.source->addGrid(builder, 0, emitter.capacity, emitter.particleLayout);
        const auto list = builder.view();
        auto unused = RID{};
        // Empty: nobody reads it now, or all copies are on their way.
        if (list.dispatchCount != 0 && !recordGpuWork(device, programs, list, &emitter.particles, 1, item.kept, gpu_work::kLbUnbound, unused)) return false;
    }
    return true;
}

void releaseParticleSources(RenderingDevice& device, std::vector<GpuParticleSource>& sources)
{
    for (auto& item : sources) item.kept.release(device);
    sources.clear(); // the host lets go of them; what is on its way finds nobody
}

} // namespace liberafx::godot_adapter::gpu_detail
