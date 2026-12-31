#include "LbRenderGraphBatch.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include <algorithm>
#include <cmath>
#include <new>

namespace liberafx {
namespace render_graph_evaluator_detail {
using namespace render_graph_detail;

auto enqueueInline(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}

struct AlignedDoubles final {
    double* data = nullptr;
    std::size_t alignment = alignof(double);
    AlignedDoubles() = default;
    AlignedDoubles(const AlignedDoubles&) = delete;
    AlignedDoubles& operator=(const AlignedDoubles&) = delete;
    ~AlignedDoubles() { if (data) ::operator delete(data, std::align_val_t{alignment}); }
    bool allocate(std::size_t count, std::size_t align) noexcept
    {
        alignment = std::max<std::size_t>({align, alignof(double), 16});
        data = static_cast<double*>(::operator new(std::max<std::size_t>(count, 1) * sizeof(double),
            std::align_val_t{alignment}, std::nothrow));
        if (data) std::fill_n(data, std::max<std::size_t>(count, 1), 0.0);
        return data != nullptr;
    }
};

// The values one particle's input takes (Particle and Particle Custom sources), in double, as Instance::setParameter
// receives them. Both the one-particle path and the block path read their inputs here.
void particleValues(const RenderGraphInput& input, const RenderParticle& particle, const double* customRow,
    const double* m, double drawScale, double values[4]) noexcept
{
    switch (input.source) {
    case RenderGraphInputSource::ViewRow:
    case RenderGraphInputSource::DrawRow:
    case RenderGraphInputSource::ViewProjection:
    case RenderGraphInputSource::Clock:
        return;
    case RenderGraphInputSource::ParticleCustom:
        values[0] = customRow[input.index];
        break;
    case RenderGraphInputSource::Particle:
        switch (static_cast<RenderParticleAttribute>(input.index)) {
        case RenderParticleAttribute::Position:
            for (auto row = 0u; row < 3; ++row)
                values[row] = m[row * 4] * particle.position[0] + m[row * 4 + 1] * particle.position[1] +
                    m[row * 4 + 2] * particle.position[2] + m[row * 4 + 3];
            break;
        case RenderParticleAttribute::LocalPosition:
            std::copy_n(particle.position, 3, values);
            break;
        case RenderParticleAttribute::Velocity:
            for (auto row = 0u; row < 3; ++row)
                values[row] = m[row * 4] * particle.velocity[0] + m[row * 4 + 1] * particle.velocity[1] +
                    m[row * 4 + 2] * particle.velocity[2];
            break;
        case RenderParticleAttribute::Color:
            std::copy_n(particle.color, 4, values);
            break;
        case RenderParticleAttribute::Size:
            values[0] = particle.size[0] * drawScale;
            values[1] = particle.size[1] * drawScale;
            break;
        case RenderParticleAttribute::Age: values[0] = particle.age; break;
        case RenderParticleAttribute::Life: values[0] = particle.life; break;
        case RenderParticleAttribute::NormalizedAge:
            values[0] = particle.life > 0 ? std::clamp(particle.age / particle.life, 0.0, 1.0) : 0.0;
            break;
        case RenderParticleAttribute::Id: values[0] = static_cast<double>(particle.id); break;
        case RenderParticleAttribute::Seed: values[0] = particle.random; break;
        case RenderParticleAttribute::Rotation: values[0] = particle.rotation; break;
        case RenderParticleAttribute::Orientation: {
            // #127: unit quaternion; a zero (or non-finite length) one reads identity.
            const auto* q = particle.orientation;
            const auto length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (std::isfinite(length) && length > 1e-12) {
                for (auto lane = 0u; lane < 4; ++lane) values[lane] = q[lane] / length;
            } else {
                values[3] = 1;
            }
            break;
        }
        case RenderParticleAttribute::Tangent: {
            // #128: turned by the draw matrix like Velocity, then unit length (zero stays zero).
            for (auto row = 0u; row < 3; ++row)
                values[row] = m[row * 4] * particle.tangent[0] + m[row * 4 + 1] * particle.tangent[1] +
                    m[row * 4 + 2] * particle.tangent[2];
            const auto length = std::sqrt(values[0] * values[0] + values[1] * values[1] + values[2] * values[2]);
            if (std::isfinite(length) && length > 1e-12) {
                for (auto lane = 0u; lane < 3; ++lane) values[lane] /= length;
            } else {
                values[0] = values[1] = values[2] = 0;
            }
            break;
        }
        }
        break;
    }
}
} // namespace render_graph_evaluator_detail
using namespace render_graph_evaluator_detail;

struct RenderGraphEvaluator::Impl final {
    std::shared_ptr<const RenderGraphProgram> program;
    AlignedDoubles work, defaults;
    Instance instance;
    struct Input final {
        const RenderGraphInput* source = nullptr;
        ParameterHandle lanes[4]{};
    };
    std::vector<Input> inputs;
    std::vector<ValueHandle> outputs;
    double draw[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double drawScale = 1;
    float time = 0; // what Time nodes give (setClock)
    // #151 fix 2a: the graph decoded into block steps (usable when batchFallback is None).
    render_graph_batch_detail::RenderGraphBatch batch;
    RenderGraphBatchFallback batchFallback = RenderGraphBatchFallback::None;
    bool batching = true;

    auto evaluateParticle(const RenderParticle& particle, const double* customRow, double* target) noexcept -> Result;
    std::vector<float> carried; // #487: per group, the columns that its particles read
    auto evaluateBlocks(const RenderParticle* particles, std::size_t count, const double* custom, std::size_t customStride,
        double* out, const RenderParticleGroups* groups) noexcept -> Result;
    auto evaluateGroups(const RenderParticle* particles, const RenderParticleGroups& groups) noexcept -> bool;
    auto load(const std::vector<render_graph_batch_detail::ParticleInput>& from, std::size_t place, const RenderParticle& particle,
        const double* customRow) noexcept -> bool;

    auto set(const Input& input, const double* values) noexcept -> Result
    {
        for (auto lane = 0u; lane < input.source->width; ++lane) {
            const auto status = instance.setParameter(input.lanes[lane], values[lane]);
            if (status != Result::Ok) return status;
        }
        return Result::Ok;
    }
    // Matrix rows (index = row), the view projection (index 0, one Float4) or the clocks (index = the number).
    auto setRows(RenderGraphInputSource source, const double* matrix) noexcept -> Result
    {
        for (const auto& input : inputs) {
            if (input.source->source != source) continue;
            const auto status = set(input, matrix + input.source->index * (source == RenderGraphInputSource::Clock ? 1 : 4));
            if (status != Result::Ok) return status;
        }
        return Result::Ok;
    }
};

RenderGraphEvaluator::RenderGraphEvaluator(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
RenderGraphEvaluator::~RenderGraphEvaluator()
{
    if (impl_) impl_->instance.deinitialize();
}

auto RenderGraphEvaluator::create(std::shared_ptr<const RenderGraphProgram> program,
    std::unique_ptr<RenderGraphEvaluator>& out) noexcept -> Result
{
    out.reset();
    if (!program) return Result::InvalidArgument;
    auto impl = std::unique_ptr<Impl>(new (std::nothrow) Impl{});
    if (!impl) return Result::InsufficientWork;
    const auto& source = program->impl();
    const auto alignment = source.program.workAlignment();
    const auto workCount = (source.program.workBytes() + sizeof(double) - 1) / sizeof(double);
    const auto defaultCount = source.program.parameterValueCount();
    if (!impl->work.allocate(workCount, alignment) ||
        !impl->defaults.allocate(defaultCount, source.program.defaultsAlignment()))
        return Result::InsufficientWork;
    auto status = impl->instance.initialize(source.program, impl->work.data, workCount,
        impl->defaults.data, defaultCount);
    if (status != Result::Ok) return status;
    try {
        impl->inputs.resize(source.inputs.size());
        impl->outputs.resize(source.outputs.size());
    } catch (...) {
        return Result::InsufficientWork;
    }
    for (auto index = std::size_t{}; index < source.inputs.size(); ++index) {
        auto& input = impl->inputs[index];
        input.source = &source.inputs[index];
        for (auto lane = 0u; lane < input.source->width; ++lane) {
            status = impl->instance.bindParameter(input.source->node.data(), 0, static_cast<std::uint8_t>(lane), input.lanes[lane]);
            if (status != Result::Ok) return Result::InvalidBinary;
        }
    }
    for (auto index = std::size_t{}; index < source.outputs.size(); ++index) {
        status = impl->instance.bindValue(source.outputs[index].node.data(), impl->outputs[index]);
        if (status != Result::Ok || impl->outputs[index].componentCount != source.outputs[index].output.width)
            return Result::InvalidBinary;
    }
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    status = impl->setRows(RenderGraphInputSource::ViewRow, identity);
    if (status == Result::Ok) status = impl->setRows(RenderGraphInputSource::DrawRow, identity);
    if (status == Result::Ok) status = impl->setRows(RenderGraphInputSource::ViewProjection, kLbDefaultRenderProjection);
    if (status != Result::Ok) return status;
    try {
        impl->batchFallback = render_graph_batch_detail::decode(source, impl->batch);
        if (impl->batchFallback == RenderGraphBatchFallback::None) impl->batch.work.use(impl->batch.plan, cpu_particle_detail::kLbBatchLanes);
    } catch (const std::bad_alloc&) {
        impl->batchFallback = RenderGraphBatchFallback::OutOfMemory;
    }
    impl->program = std::move(program);
    out.reset(new (std::nothrow) RenderGraphEvaluator(std::move(impl)));
    return out ? Result::Ok : Result::InsufficientWork;
}

auto RenderGraphEvaluator::program() const noexcept -> const RenderGraphProgram& { return *impl_->program; }

auto RenderGraphEvaluator::setView(const double cameraToWorld[16], const double projection[4]) noexcept -> Result
{
    if (!cameraToWorld || !projection) return Result::InvalidArgument;
    const auto finite = [](double value) { return std::isfinite(value); };
    if (!std::all_of(cameraToWorld, cameraToWorld + 16, finite) || !std::all_of(projection, projection + 4, finite))
        return Result::NonFinite;
    if (!validRenderProjection(projection)) return Result::InvalidArgument;
    const auto status = impl_->setRows(RenderGraphInputSource::ViewRow, cameraToWorld);
    return status == Result::Ok ? impl_->setRows(RenderGraphInputSource::ViewProjection, projection) : status;
}

auto RenderGraphEvaluator::setContext(const double drawMatrix[16], double drawScale) noexcept -> Result
{
    if (!drawMatrix) return Result::InvalidArgument;
    if (!std::isfinite(drawScale) ||
        !std::all_of(drawMatrix, drawMatrix + 16, [](double value) { return std::isfinite(value); }))
        return Result::NonFinite;
    std::copy_n(drawMatrix, 16, impl_->draw);
    impl_->drawScale = drawScale;
    return impl_->setRows(RenderGraphInputSource::DrawRow, drawMatrix);
}

auto RenderGraphEvaluator::setQuality(const HostQualitySnapshot& snapshot) noexcept -> Result
{
    return impl_->instance.setHostQuality(snapshot);
}

auto RenderGraphEvaluator::setFinishState(const EffectFinishState& state) noexcept -> Result
{
    auto quality = impl_->instance.hostQuality();
    quality.finish = state;
    return impl_->instance.setHostQuality(quality);
}

auto RenderGraphEvaluator::setClock(const ScopeClock& clock) noexcept -> Result
{
    double values[ScopeClock::kLbShared];
    clock.shared(values);
    const auto finite = [](double value) { return std::isfinite(static_cast<float>(value)); };
    if (!finite(clock.age) || !std::all_of(values, values + ScopeClock::kLbShared, finite)) return Result::NonFinite;
    impl_->time = static_cast<float>(clock.age);
    vfx_runtime_detail::InstanceAccess::setTimeNode(impl_->instance, clock.age);
    return impl_->setRows(RenderGraphInputSource::Clock, values);
}

auto RenderGraphEvaluator::Impl::evaluateParticle(const RenderParticle& particle, const double* customRow,
    double* target) noexcept -> Result
{
    for (const auto& input : inputs) {
        if (input.source->source != RenderGraphInputSource::Particle &&
            input.source->source != RenderGraphInputSource::ParticleCustom)
            continue;
        double values[4]{};
        particleValues(*input.source, particle, customRow, draw, drawScale, values);
        const auto status = set(input, values);
        if (status != Result::Ok) return status;
    }
    auto status = instance.updateAsync(0, render_graph_evaluator_detail::enqueueInline, nullptr);
    if (status == Result::Ok) status = instance.result();
    if (status != Result::Ok) return status;
    const auto& source = program->impl();
    for (auto index = std::size_t{}; index < outputs.size(); ++index) {
        double values[4]{};
        status = instance.value(outputs[index], values);
        if (status != Result::Ok) return status;
        const auto& output = source.outputs[index].output;
        std::copy_n(values, output.width, target + output.offset);
    }
    return Result::Ok;
}

// The input columns of one particle, at `place` of the block. False when Instance::setParameter would refuse a value.
auto RenderGraphEvaluator::Impl::load(const std::vector<render_graph_batch_detail::ParticleInput>& from, std::size_t place,
    const RenderParticle& particle, const double* customRow) noexcept -> bool
{
    auto valid = true;
    for (const auto& particleInput : from) {
        const auto& input = program->impl().inputs[particleInput.input];
        double values[4]{};
        particleValues(input, particle, customRow, draw, drawScale, values);
        for (auto component = 0u; component < input.width; ++component)
            valid &= std::isfinite(values[component]) && std::isfinite(static_cast<float>(values[component]));
        for (auto lane = particleInput.firstLane; lane < particleInput.endLane; ++lane)
            batch.work.column(batch.lanes[lane].column)[place] = static_cast<float>(values[batch.lanes[lane].component]);
    }
    return valid;
}

// #487: the steps that a group shares, for one particle of each group, and what the others read of them into `carried`. False:
// a value or a step failed, or there is no memory; the caller then evaluates every particle on its own.
auto RenderGraphEvaluator::Impl::evaluateGroups(const RenderParticle* particles, const RenderParticleGroups& groups) noexcept -> bool
{
    constexpr auto lanes = cpu_particle_detail::kLbBatchLanes;
    const auto& split = batch.split;
    const auto words = split.carried.size();
    try {
        if (carried.size() < groups.count * words) carried.resize(groups.count * words);
    } catch (const std::bad_alloc&) {
        return false;
    }
    for (auto first = std::size_t{}; first < groups.count; first += lanes) {
        const auto size = std::min(lanes, groups.count - first);
        auto valid = true;
        for (auto place = std::size_t{}; place < size; ++place)
            valid &= load(split.sharedInputs, place, particles[groups.first[first + place]], nullptr);
        if (!valid || render_graph_batch_detail::run(batch, split.shared, instance, time, size) != Result::Ok) return false;
        for (auto word = std::size_t{}; word < words; ++word) {
            const auto* column = batch.work.column(split.carried[word]);
            for (auto place = std::size_t{}; place < size; ++place) carried[(first + place) * words + word] = column[place];
        }
    }
    return true;
}

// Blocks of kLbBatchLanes particles through the decoded steps. A block whose inputs Instance::setParameter would
// refuse, or whose steps fail, runs again one particle at a time: that reports the same first error and leaves the
// same outputs written.
auto RenderGraphEvaluator::Impl::evaluateBlocks(const RenderParticle* particles, std::size_t count, const double* custom,
    std::size_t customStride, double* out, const RenderParticleGroups* groups) noexcept -> Result
{
    constexpr auto lanes = cpu_particle_detail::kLbBatchLanes;
    const auto& source = program->impl();
    const auto& plan = batch.plan;
    const auto& split = batch.split;
    auto& columns = batch.work;
    columns.plan = &plan;
    const auto* constants = vfx_runtime_detail::InstanceAccess::constants(instance);
    for (const auto& uniform : plan.uniforms)
        std::fill_n(columns.column(uniform.column), lanes, constants[uniform.word]);
    // #487: what depends on no particle runs once, for every lane that a block uses. When it fails, every particle reports it in its turn.
    const auto usable = render_graph_batch_detail::run(batch, split.once, instance, time, std::min(lanes, count)) == Result::Ok;
    // A step costs about as much as eight carried words.
    const auto words = split.carried.size();
    const auto grouped = usable && groups && groups->group && groups->first && groups->count != 0 && groups->count < count &&
        (count - groups->count) * split.shared.size() * 8 > count * words && evaluateGroups(particles, *groups);
    const auto& steps = grouped ? split.each : split.most;
    const auto& loaded = grouped ? split.eachInputs : batch.particleInputs;
    for (auto first = std::size_t{}; first < count; first += lanes) {
        const auto size = std::min(lanes, count - first);
        auto valid = usable;
        for (auto p = std::size_t{}; valid && p < size; ++p)
            valid &= load(loaded, p, particles[first + p], custom ? custom + (first + p) * customStride : nullptr);
        if (grouped && valid) {
            for (auto word = std::size_t{}; word < words; ++word) {
                auto* column = columns.column(split.carried[word]);
                for (auto p = std::size_t{}; p < size; ++p) column[p] = carried[groups->group[first + p] * words + word];
            }
        }
        if (!valid || render_graph_batch_detail::run(batch, steps, instance, time, size) != Result::Ok) {
            for (auto p = std::size_t{}; p < size; ++p) {
                const auto index = first + p;
                const auto status = evaluateParticle(particles[index], custom ? custom + index * customStride : nullptr,
                    out + index * source.stride);
                if (status != Result::Ok) return status;
            }
            continue;
        }
        for (const auto& output : batch.outputs) {
            for (auto word = 0u; word < output.width; ++word) {
                const auto* column = columns.column(output.column + word);
                auto* target = out + first * source.stride + output.offset + word;
                if (output.type == vfx_runtime_detail::kLbTypeInt32) {
                    for (auto p = std::size_t{}; p < size; ++p)
                        target[p * source.stride] = static_cast<double>(vfx_runtime_detail::wordToInt(column[p]));
                } else {
                    for (auto p = std::size_t{}; p < size; ++p) target[p * source.stride] = static_cast<double>(column[p]);
                }
            }
        }
    }
    return Result::Ok;
}

auto RenderGraphEvaluator::evaluate(const RenderParticle* particles, std::size_t count,
    const double* custom, std::size_t customStride, double* out, const RenderParticleGroups* groups) noexcept -> Result
{
    auto& impl = *impl_;
    const auto& source = impl.program->impl();
    if (count == 0) return Result::Ok;
    if (!particles || !out || customStride < source.customSlots || (source.customSlots && !custom))
        return Result::InvalidArgument;
    if (impl.batching && impl.batchFallback == RenderGraphBatchFallback::None &&
        vfx_runtime_detail::InstanceAccess::plain(impl.instance))
        return impl.evaluateBlocks(particles, count, custom, customStride, out, groups);
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto status = impl.evaluateParticle(particles[index], custom ? custom + index * customStride : nullptr,
            out + index * source.stride);
        if (status != Result::Ok) return status;
    }
    return Result::Ok;
}

auto RenderGraphEvaluator::batchFallback() const noexcept -> RenderGraphBatchFallback
{
    const auto& impl = *impl_;
    if (!impl.batching) return RenderGraphBatchFallback::Disabled;
    if (impl.batchFallback != RenderGraphBatchFallback::None) return impl.batchFallback;
    return vfx_runtime_detail::InstanceAccess::plain(impl.instance) ? RenderGraphBatchFallback::None
                                                                    : RenderGraphBatchFallback::InstanceState;
}

void RenderGraphEvaluator::setBatching(bool enabled) noexcept { impl_->batching = enabled; }

auto RenderGraphEvaluator::stepCounts() const noexcept -> RenderGraphStepCounts
{
    const auto& split = impl_->batch.split;
    return {static_cast<std::uint32_t>(split.once.size()), static_cast<std::uint32_t>(split.shared.size()),
        static_cast<std::uint32_t>(split.each.size())};
}

const char* renderGraphBatchFallbackName(RenderGraphBatchFallback reason) noexcept
{
    switch (reason) {
    case RenderGraphBatchFallback::None: return "None";
    case RenderGraphBatchFallback::Disabled: return "Disabled";
    case RenderGraphBatchFallback::StatefulGraph: return "StatefulGraph";
    case RenderGraphBatchFallback::NodeKind: return "NodeKind";
    case RenderGraphBatchFallback::Operation: return "Operation";
    case RenderGraphBatchFallback::CustomNode: return "CustomNode";
    case RenderGraphBatchFallback::InputNode: return "InputNode";
    case RenderGraphBatchFallback::Columns: return "Columns";
    case RenderGraphBatchFallback::Output: return "Output";
    case RenderGraphBatchFallback::InstanceState: return "InstanceState";
    case RenderGraphBatchFallback::OutOfMemory: return "OutOfMemory";
    }
    return "Unknown";
}
}
