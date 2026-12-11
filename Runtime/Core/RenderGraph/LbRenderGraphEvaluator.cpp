#include "LbRenderGraphInternal.h"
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

// Stable per-particle random in [0, 1): SplitMix64 of the particle ID.
auto seedOf(std::uint64_t id) noexcept -> double
{
    auto value = id + 0x9e3779b97f4a7c15ull;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    value ^= value >> 31;
    return static_cast<double>(value >> 11) * 0x1.0p-53;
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

    auto set(const Input& input, const double* values) noexcept -> Result
    {
        for (auto lane = 0u; lane < input.source->width; ++lane) {
            const auto status = instance.setParameter(input.lanes[lane], values[lane]);
            if (status != Result::Ok) return status;
        }
        return Result::Ok;
    }
    // Matrix rows (index = row) or the view projection (index 0, one Float4).
    auto setRows(RenderGraphInputSource source, const double* matrix) noexcept -> Result
    {
        for (const auto& input : inputs) {
            if (input.source->source != source) continue;
            const auto status = set(input, matrix + input.source->index * 4);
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

auto RenderGraphEvaluator::evaluate(const RenderParticle* particles, std::size_t count,
    const double* custom, std::size_t customStride, double* out) noexcept -> Result
{
    auto& impl = *impl_;
    const auto& source = impl.program->impl();
    if (count == 0) return Result::Ok;
    if (!particles || !out || customStride < source.customSlots || (source.customSlots && !custom))
        return Result::InvalidArgument;
    const auto* m = impl.draw;
    for (auto particleIndex = std::size_t{}; particleIndex < count; ++particleIndex) {
        const auto& particle = particles[particleIndex];
        for (const auto& input : impl.inputs) {
            double values[4]{};
            switch (input.source->source) {
            case RenderGraphInputSource::ViewRow:
            case RenderGraphInputSource::DrawRow:
            case RenderGraphInputSource::ViewProjection:
                continue;
            case RenderGraphInputSource::ParticleCustom:
                values[0] = custom[particleIndex * customStride + input.source->index];
                break;
            case RenderGraphInputSource::Particle:
                switch (static_cast<RenderParticleAttribute>(input.source->index)) {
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
                    values[0] = particle.size[0] * impl.drawScale;
                    values[1] = particle.size[1] * impl.drawScale;
                    break;
                case RenderParticleAttribute::Age: values[0] = particle.age; break;
                case RenderParticleAttribute::Life: values[0] = particle.life; break;
                case RenderParticleAttribute::NormalizedAge:
                    values[0] = particle.life > 0 ? std::clamp(particle.age / particle.life, 0.0, 1.0) : 0.0;
                    break;
                case RenderParticleAttribute::Id: values[0] = static_cast<double>(particle.id); break;
                case RenderParticleAttribute::Seed: values[0] = seedOf(particle.id); break;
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
            const auto status = impl.set(input, values);
            if (status != Result::Ok) return status;
        }
        auto status = impl.instance.updateAsync(0, render_graph_evaluator_detail::enqueueInline, nullptr);
        if (status == Result::Ok) status = impl.instance.result();
        if (status != Result::Ok) return status;
        auto* target = out + particleIndex * source.stride;
        for (auto index = std::size_t{}; index < impl.outputs.size(); ++index) {
            double values[4]{};
            status = impl.instance.value(impl.outputs[index], values);
            if (status != Result::Ok) return status;
            const auto& output = source.outputs[index].output;
            std::copy_n(values, output.width, target + output.offset);
        }
    }
    return Result::Ok;
}
}
