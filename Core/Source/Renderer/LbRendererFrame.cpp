// #302 one frame for a project's own renderer (LbRendererFrame.h, docs/design/project-renderers.md section 5).
#include "liberafx/engine/Renderer/LbRendererFrame.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Particles/LbParticleSort.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <optional>
#include <utility>

namespace liberafx::draw {

namespace renderer_frame_detail {
constexpr auto kLbIdentity = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr auto kLbReadChunk = std::size_t{256};

auto finite(const double* values, std::size_t count) noexcept -> bool
{
    return std::all_of(values, values + count, [](double value) { return std::isfinite(value); });
}
} // namespace renderer_frame_detail
using namespace renderer_frame_detail;

// What the frame keeps of its draw, and the memory it works in.
struct RendererFrame::Source final {
    Id systemNodeId{};
    Bounds bounds;
    ParticleSortSettings sort;
    std::uint32_t viewDependent = 0;
    std::uint32_t position = 0; // the output's offset
    std::ptrdiff_t positionColumn = -1;
    std::optional<std::array<Id, 4>> drawMatrix;
    std::shared_ptr<const RenderGraphProgram> program;
    std::unique_ptr<RenderGraphEvaluator> evaluator;
    std::vector<RenderParticle> particles;
    std::vector<double> custom, outputs;
    std::vector<float> keys;
    std::vector<std::uint32_t> work, order;
};

RendererFrame::RendererFrame(std::unique_ptr<Source> source) noexcept
    : source_(std::move(source)), drawMatrix_(kLbIdentity), camera_(kLbIdentity)
{
}

RendererFrame::~RendererFrame() = default;

auto RendererFrame::create(const Draw& draw, std::unique_ptr<RendererFrame>& out) noexcept -> Result
{
    out.reset();
    if ((draw.kind != Kind::Project && draw.kind != Kind::Light && draw.kind != Kind::RadialBlur) || !draw.renderGraph) return Result::InvalidArgument;
    try
    {
        auto source = std::make_unique<Source>();
        source->systemNodeId = draw.systemNodeId;
        source->bounds = draw.bounds;
        source->sort = {draw.sortMode, draw.sortMethod, draw.sortResolution};
        source->viewDependent = draw.viewDependent;
        source->drawMatrix = draw.drawMatrix;
        source->program = draw.renderGraph;
        source->positionColumn = source->program->find("position");
        const auto* position = source->positionColumn < 0 ? nullptr
            : source->program->output(static_cast<std::size_t>(source->positionColumn));
        if (!position || position->width != 3) return Result::InvalidBinary;
        source->position = position->offset;
        if (const auto made = RenderGraphEvaluator::create(source->program, source->evaluator); made != Result::Ok) return made;
        out.reset(new RendererFrame(std::move(source)));
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

void RendererFrame::clear() noexcept
{
    count_ = 0;
    hasCamera_ = false;
    hasBounds_ = false;
}

auto RendererFrame::columnCount() const noexcept -> std::size_t { return source_->program->outputCount(); }

auto RendererFrame::columnInfo(std::size_t index) const noexcept -> const RenderGraphOutput*
{
    return index < columnCount() ? source_->program->output(index) : nullptr;
}

auto RendererFrame::columnValues(std::size_t index) const noexcept -> const float*
{
    const auto* output = columnInfo(index);
    return output && count_ ? values_.data() + output->offset * count_ : nullptr;
}

auto RendererFrame::findColumn(std::string_view id) const noexcept -> std::ptrdiff_t
{
    for (auto index = std::size_t{}; index < columnCount(); ++index)
        if (id == source_->program->output(index)->id) return static_cast<std::ptrdiff_t>(index);
    return -1;
}

auto RendererFrame::update(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view) noexcept -> Result
{
    clear();
    auto result = Result::InsufficientWork;
    try
    {
        result = read(host, scope, view);
    }
    catch (...)
    {
    }
    if (result != Result::Ok) clear();
    return result;
}

auto RendererFrame::read(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view) -> Result
{
    auto& source = *source_;
    const auto& program = *source.program;
    if (!view.cameraToWorld != !view.projection) return Result::InvalidArgument;
    const auto basis = host.coordinateBasis();
    double effectOrigin[3]{};
    if (const auto got = host.origin(effectOrigin); got != Result::Ok) return got;
    if (const auto got = host.hostOrigin(origin_.data()); got != Result::Ok) return got;

    // The Draw Matrix in effect space, relative to the origin, as the Render Graph reads it.
    auto context = kLbIdentity;
    for (auto row = std::size_t{}; source.drawMatrix && row < 4; ++row)
    {
        auto width = std::uint8_t{};
        const auto* node = (*source.drawMatrix)[row].data();
        const auto got = scope.kind == SpawnableScopeKind::Effect ? host.rootValue(node, context.data() + row * 4, width)
            : host.childValue(scope.containerId, scope.instanceId, node, context.data() + row * 4, width);
        if (got != Result::Ok) return got;
        if (width != 4) return Result::InvalidValueType;
    }
    if (!finite(context.data(), context.size())) return Result::NonFinite;
    if (const auto turned = convertCoordinates(basis, SpatialValueKind::Transform, true, context.data(), 16, drawMatrix_.data());
        turned != Result::Ok)
        return turned;
    for (auto axis = std::size_t{}; axis < 3; ++axis) drawMatrix_[axis * 4 + 3] += origin_[axis];

    auto effectView = kLbIdentity;
    auto effectProjection = std::array<double, 4>{};
    std::copy(kLbDefaultRenderProjection, kLbDefaultRenderProjection + 4, effectProjection.begin());
    if (view.cameraToWorld)
    {
        if (const auto turned = renderViewFromHost(basis, view.cameraToWorld, effectView.data(), effectOrigin); turned != Result::Ok)
            return turned;
        if (const auto turned = renderProjectionFromHost(basis, view.projection, effectProjection.data()); turned != Result::Ok)
            return turned;
        if (source.viewDependent != 0)
        {
            hasCamera_ = true;
            std::copy(view.cameraToWorld, view.cameraToWorld + 16, camera_.begin());
            std::copy(view.projection, view.projection + 4, projection_.begin());
        }
    }

    auto count = std::size_t{};
    if (const auto got = host.cpuParticleCount(scope, source.systemNodeId.data(), count); got != Result::Ok) return got;
    if (count == 0) return Result::Ok;
    const auto stride = static_cast<std::size_t>(program.stride());
    const auto customStride = static_cast<std::size_t>(program.customSlotCount());
    if (!rendererFrameFits(count, stride) || !rendererFrameFits(count, customStride)) return Result::InsufficientWork;

    source.particles.resize(count);
    source.custom.assign(count * customStride, 0.0);
    source.outputs.resize(count * stride);
    for (auto first = std::size_t{}; first < count; first += kLbReadChunk)
    {
        const auto chunk = std::min(kLbReadChunk, count - first);
        auto written = std::size_t{};
        const auto got = host.cpuParticleReadRender(scope, source.systemNodeId.data(), first, source.particles.data() + first, chunk,
            written, customStride ? source.custom.data() + first * customStride : nullptr, customStride);
        if (got != Result::Ok) return got;
        if (written != chunk) return Result::InvalidBinary;
    }
    auto& evaluator = *source.evaluator;
    auto result = evaluator.setView(effectView.data(), effectProjection.data());
    if (result == Result::Ok) result = evaluator.setContext(context.data(), 1);
    if (result == Result::Ok) result = evaluator.setQuality(host.hostQuality()); // the Finish State too
    if (result == Result::Ok)
        result = evaluator.evaluate(source.particles.data(), count, customStride ? source.custom.data() : nullptr, customStride,
            source.outputs.data());
    if (result != Result::Ok) return result;

    // The order comes from the effect-space positions, as for every other renderer.
    source.order.resize(count);
    source.keys.resize(count);
    source.work.resize(particleSortWorkWords(source.sort, count));
    result = sortParticles(source.sort, effectView.data(), source.outputs.data(), stride, source.position, source.particles.data(),
        count, source.keys.data(), source.work.empty() ? nullptr : source.work.data(), source.order.data());
    if (result == Result::Ok) result = convertRenderOutputsToHost(program, basis, source.outputs.data(), count);
    if (result != Result::Ok) return result;

    values_.resize(count * stride);
    ids_.resize(count);
    ages_.resize(count);
    lives_.resize(count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& particle = source.particles[source.order[index]];
        ids_[index] = particle.id;
        ages_[index] = static_cast<float>(particle.age);
        lives_[index] = static_cast<float>(particle.life);
    }
    for (auto column = std::size_t{}; column < program.outputCount(); ++column)
    {
        const auto& output = *program.output(column);
        auto* target = values_.data() + output.offset * count;
        for (auto index = std::size_t{}; index < count; ++index)
        {
            const auto* row = source.outputs.data() + source.order[index] * stride + output.offset;
            for (auto lane = std::size_t{}; lane < output.width; ++lane) *target++ = static_cast<float>(row[lane]);
        }
    }
    count_ = count;
    measure(host, view);
    return Result::Ok;
}

void RendererFrame::measure(SpawnableHost& host, const RendererFrameView& view) noexcept
{
    const auto& bounds = source_->bounds;
    if ((bounds.mode == BoundsMode::Fixed && !view.ownerToWorld) || (bounds.mode == BoundsMode::Camera && !view.cameraToWorld)) return;
    auto measured = host::Box{};
    if (bounds.mode == BoundsMode::Auto)
    {
        auto any = false;
        const auto* positions = columnValues(static_cast<std::size_t>(source_->positionColumn));
        for (auto index = std::size_t{}; index < count_; ++index, positions += 3)
        {
            if (!std::isfinite(positions[0]) || !std::isfinite(positions[1]) || !std::isfinite(positions[2])) continue;
            for (auto axis = std::size_t{}; axis < 3; ++axis)
            {
                const auto value = static_cast<double>(positions[axis]);
                measured.min[axis] = any ? std::min(measured.min[axis], value) : value;
                measured.max[axis] = any ? std::max(measured.max[axis], value) : value;
            }
            any = true;
        }
        if (!any) return;
    }
    auto owner = kLbIdentity, instance = kLbIdentity;
    if (view.ownerToWorld) std::copy(view.ownerToWorld, view.ownerToWorld + 16, owner.begin());
    auto camera = std::array<double, 3>{};
    for (auto axis = std::size_t{}; axis < 3; ++axis)
    {
        if (view.cameraToWorld) camera[axis] = view.cameraToWorld[axis * 4 + 3];
        instance[axis * 4 + 3] = origin_[axis];
    }
    auto box = host::Box{};
    if (!host::resolveBounds(bounds, host::axesOf(host.coordinateBasis()), owner, {&camera, 1}, instance, measured, box)) return;
    boundsMin_ = box.min;
    boundsMax_ = box.max;
    hasBounds_ = true;
}

} // namespace liberafx::draw
