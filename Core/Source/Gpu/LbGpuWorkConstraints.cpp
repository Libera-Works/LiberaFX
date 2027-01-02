// The GPU constraint solver as work lists (#108, #193, #469, #574; docs/design/constraint-domain.md, GpuConstraint.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

enum ConstraintKernel : std::uint32_t { BeginKernel, SolveKernel, FinishKernel, ResetKernel, GatherKernel, LinkKernel };

// GpuConstraint.shader.json: resources and constants in its order.
struct ConstraintConstants {
    std::uint32_t capacity, spawnTotal, idOffset, prevOffset, restOffset, invMassOffset, linkOffset;
    std::uint32_t restScaleOffset, tensionOffset, pass, iterations, substeps, linkClass, segmentCapacity, pointCapacity;
    float deltaTime, substepTime, compliance, bendCompliance, damping, breakStretch, relaxation;
    std::uint32_t shapeCount;
    float collideRadius, collideFriction;
    std::uint32_t breakEvents, firstNew, further, particleLayout;
    float tetherLength;
    std::uint32_t reserved[2];
};
static_assert(sizeof(ConstraintConstants) == 128 && offsetof(ConstraintConstants, deltaTime) == 60);

// One list's passes of a Constraint: the bindings that all of them share, and their constants but for what a pass changes.
struct ConstraintPasses {
    static constexpr auto module = Module::Constraint;
    Builder& builder;
    std::uint32_t bound[7]; // Particles, Positions, Links, TopologyPoints, TopologySegments, TopologyCounters, Events
    ConstraintConstants constants{};
    std::uint32_t threads, step = 0;

    ConstraintPasses(Builder& to, const ConstraintSettings& settings, const ConstraintStep& input, const ConstraintBuffers& buffers) : builder(to)
    {
        const std::uint32_t externals[7] = {buffers.particles, buffers.positions, buffers.links, buffers.noPoints,
            buffers.noWords, buffers.noWords, buffers.events};
        for (auto slot = 0u; slot < 7; ++slot) bound[slot] = given(builder, externals[slot], module, slot);
        constants = {input.capacity, input.spawnTotal, settings.idOffset, settings.prevOffset, settings.restOffset,
            settings.invMassOffset, settings.linkOffset, settings.restScaleOffset, settings.tensionOffset, 0, settings.iterations,
            settings.substeps, 0, 0, 0, 0, 0, settings.compliance, settings.bendCompliance, settings.damping, settings.breakStretch,
            1.5f, // GpuConstraints.Relaxation
            settings.shapeCount, settings.collideRadius, settings.collideFriction, input.breakEvents,
            input.spawnTotal - input.spawnCount + 1u, input.constraint, input.particleLayout, settings.tetherLength, {}};
        threads = input.capacity;
    }

    void add(std::uint32_t kernel, std::uint32_t bindings, std::uint32_t count)
    {
        addDispatch(builder, module, kernel, Stage::None, step++, bindings, append(builder.data, &constants, sizeof constants), sizeof constants,
            groupsFor(count));
    }

    auto bindAll() -> std::uint32_t
    {
        const auto first = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), bound, bound + 7);
        return first;
    }
};

inline auto runs(const ConstraintStep& step) noexcept -> bool { return step.capacity != 0; }

} // namespace gpu_work_detail

using namespace gpu_work_detail;

auto constraintSpawnTotal(std::uint32_t previousTotal, std::uint32_t spawnStart, std::uint32_t spawnCount, std::uint32_t capacity) noexcept -> std::uint32_t
{
    if (capacity == 0) return previousTotal;
    auto total = previousTotal + spawnCount;
    const auto cursor = (spawnStart % capacity + spawnCount) % capacity;
    if (total % capacity != cursor) total += (cursor + capacity - total % capacity) % capacity;
    return total;
}

void addConstraintBegin(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step, const ConstraintBuffers& buffers)
{
    if (!runs(step)) return;
    auto passes = ConstraintPasses(builder, settings, step, buffers);
    passes.add(BeginKernel, passes.bindAll(), passes.threads);
}

void addConstraintLinks(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step, const ConstraintBuffers& buffers,
    const ConstraintGather* gathers, std::uint32_t gatherCount)
{
    if (!runs(step)) return;
    auto passes = ConstraintPasses(builder, settings, step, buffers);
    const auto plain = passes.bindAll();
    passes.add(ResetKernel, plain, passes.threads);
    const auto constants = passes.constants;
    for (auto index = 0u; index < gatherCount; ++index)
    {
        const auto& gather = gathers[index];
        const auto topology = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), passes.bound, passes.bound + 7);
        const std::uint32_t externals[3] = {gather.points, gather.segments, gather.counters};
        for (auto slot = 0u; slot < 3; ++slot) builder.bindings[topology + 3 + slot] = given(builder, externals[slot], Module::Constraint, 3 + slot);
        passes.constants.linkClass = gather.kind;
        passes.constants.segmentCapacity = gather.segmentCapacity;
        passes.constants.pointCapacity = gather.pointCapacity;
        passes.add(GatherKernel, topology, gather.segmentCapacity);
    }
    passes.constants = constants;
    passes.add(LinkKernel, plain, passes.threads);
}

void addConstraintSolve(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step, const ConstraintBuffers& buffers)
{
    const auto count = settings.iterations * settings.substeps;
    if (count == 0 || !runs(step)) return;
    auto passes = ConstraintPasses(builder, settings, step, buffers);
    passes.constants.deltaTime = step.deltaTime;
    passes.constants.substepTime = step.deltaTime / static_cast<float>(settings.substeps);
    const auto plain = passes.bindAll();
    auto solve = plain;
    if (buffers.shapes != kLbUnbound)
    {
        solve = passes.bindAll();
        builder.bindings[solve + 3] = given(builder, buffers.shapes, Module::Constraint, 3);
    }
    for (auto pass = 0u; pass < count; ++pass)
    {
        passes.constants.pass = pass;
        passes.add(SolveKernel, solve, passes.threads);
    }
    passes.constants.pass = count;
    passes.add(FinishKernel, plain, passes.threads);
}

auto constraintSettings(const gpu_payload::Constraints& from) noexcept -> ConstraintSettings
{
    auto out = ConstraintSettings{};
    out.iterations = from.iterations;
    out.substeps = from.substeps;
    out.idOffset = from.idOffset;
    out.prevOffset = from.prevOffset;
    out.restOffset = from.restOffset;
    out.invMassOffset = from.invMassOffset;
    out.linkOffset = from.linkOffset;
    out.restScaleOffset = from.restScaleOffset;
    out.tensionOffset = from.tensionOffset;
    out.shapeCount = from.shapeCount;
    out.compliance = from.compliance;
    out.bendCompliance = from.bendCompliance;
    out.damping = from.damping;
    out.breakStretch = from.breakStretch;
    out.collideRadius = from.collideRadius;
    out.collideFriction = from.collideFriction;
    out.tetherLength = from.tetherLength;
    return out;
}

auto constraintBreakEvents(const gpu_payload::Program& program, std::uint32_t capacity) noexcept -> std::uint32_t
{
    for (const auto& set : program.pointSetPublishes)
        if (gpu_point_set::eventKinds(set.events) == gpu_point_set::kLbEventLinks) return capacity * gpu_point_set::kLbEventCopies;
    return 0;
}

} // namespace liberafx::gpu_work
