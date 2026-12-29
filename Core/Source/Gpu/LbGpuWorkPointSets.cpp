// GPU Point Set sources as work lists (#140, #574; docs/design/gpu-point-set-sources.md).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

namespace liberafx::gpu_work {

using namespace gpu_work_detail;

// Count (a chunk of 64 elements a thread), Scan (one thread over the chunks), Write.
static void addPublish(Builder& builder, Module module, std::uint32_t bindings, const std::uint32_t (&source)[4], std::uint32_t chunks,
    std::uint32_t particleLayout = 0)
{
    const std::uint32_t values[8] = {source[0], source[1], source[2], source[3], particleLayout};
    const auto size = particleLayout != 0 ? std::uint32_t{sizeof values} : std::uint32_t{sizeof source};
    const auto constants = append(builder.data, values, size);
    for (auto kernel = 0u; kernel < 3; ++kernel)
        addDispatch(builder, module, kernel, Stage::None, kernel, bindings, constants, size, kernel == 1 ? 1 : groupsFor(chunks));
}

void addPointSetParticles(Builder& builder, const PointSetParticlesInput& input, const PointSetParticlesBuffers& buffers)
{
    constexpr auto module = Module::PointSetParticles;
    const auto particles = given(builder, buffers.particles, module, 0), region = given(builder, buffers.region, module, 1);
    const auto scratch = given(builder, buffers.scratch, module, 2);
    const auto chunks = gpu_point_set::chunks(input.slots);
    addPublish(builder, module, bind(builder, {particles, region, scratch}), {input.slots, input.points, chunks, input.events}, chunks,
        gpu_point_set::eventKinds(input.events) != 0 ? gpu::kLbGpuFullParticleLayout : input.particleLayout);
}

void addPointSetTopology(Builder& builder, const PointSetTopologyInput& input, const PointSetTopologyBuffers& buffers)
{
    constexpr auto module = Module::PointSetTopology;
    const auto points = given(builder, buffers.points, module, 0), segments = given(builder, buffers.segments, module, 1);
    const auto counters = given(builder, buffers.counters, module, 2), region = given(builder, buffers.region, module, 3);
    const auto scratch = given(builder, buffers.scratch, module, 4);
    const auto chunks = gpu_point_set::chunks(input.slots);
    addPublish(builder, module, bind(builder, {points, segments, counters, region, scratch}), {input.slots, input.points, input.primitives, chunks}, chunks);
}

void addPointSetInstall(Builder& builder, std::uint32_t set, std::uint32_t regionWords, std::uint32_t region, std::uint32_t worldFields)
{
    constexpr auto module = Module::PointSetInstall;
    const std::uint32_t constants[4] = {set, regionWords, 0, 0};
    const auto from = given(builder, region, module, 0), to = given(builder, worldFields, module, 1);
    addStep(builder, module, 0, Stage::None, {from, to}, constants, regionWords);
}

} // namespace liberafx::gpu_work
