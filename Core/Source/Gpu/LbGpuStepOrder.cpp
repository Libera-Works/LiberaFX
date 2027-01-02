#include "liberafx/engine/Gpu/LbGpuStepOrder.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <tuple>

namespace liberafx::gpu_batch {

auto StepOrder::add(const StepEntry& entry) -> std::uint32_t
{
    reported_.push_back({entry, 0, false});
    return static_cast<std::uint32_t>(reported_.size() - 1);
}

auto StepOrder::waits(std::uint64_t system) const noexcept -> bool
{
    return std::any_of(reported_.begin(), reported_.end(), [system](const Reported& each) { return each.entry.system == system; });
}

auto StepOrder::plan() -> const std::vector<StepRun>&
{
    const auto count = static_cast<std::uint32_t>(reported_.size());
    entries_.clear();
    runs_.clear();
    order_.resize(count);
    std::iota(order_.begin(), order_.end(), 0u);

    // The round of an entry: how many steps the same system reported before it. In a round the lone entries run first, in the order of
    // the report, so what comes before a step also runs before it.
    std::sort(order_.begin(), order_.end(), [this](std::uint32_t a, std::uint32_t b) {
        return std::tie(reported_[a].entry.system, a) < std::tie(reported_[b].entry.system, b);
    });
    for (auto at = std::uint32_t{}; at < count; ++at)
    {
        auto& each = reported_[order_[at]];
        const auto* before = at == 0 ? nullptr : &reported_[order_[at - 1]];
        each.round = !before || before->entry.system != each.entry.system ? 0 : before->round + (before->entry.step ? 1 : 0);
        each.alone = !each.entry.step || each.entry.fallback != Fallback::None || each.entry.place.chunk == gpu_pool::kLbNone;
    }

    // Side by side what can be one batch; a number at the end, so that the order is the same everywhere.
    const auto group = [this](std::uint32_t index) {
        const auto& each = reported_[index];
        return std::tie(each.round, each.alone, each.entry.place.chunk, each.entry.sceneDepth);
    };
    std::sort(order_.begin(), order_.end(), [&](std::uint32_t a, std::uint32_t b) {
        const auto left = group(a), right = group(b);
        return left != right ? left < right : std::tie(reported_[a].entry.place.slot, a) < std::tie(reported_[b].entry.place.slot, b);
    });
    for (auto first = std::uint32_t{}; first < count;)
    {
        auto end = first + 1;
        if (!reported_[order_[first]].alone)
            while (end < count && group(order_[end]) == group(order_[first])) ++end;
        runs_.push_back({first, end - first, end - first > 1});
        first = end;
    }
    entries_.assign(order_.begin(), order_.end());

    // order_ is free now: the first reported entry of each run, by the place where the run starts.
    for (const auto& run : runs_)
        order_[run.first] = *std::min_element(entries_.begin() + run.first, entries_.begin() + run.first + run.count);
    std::sort(runs_.begin(), runs_.end(), [this](const StepRun& a, const StepRun& b) {
        return std::tie(reported_[order_[a.first]].round, a.batch, order_[a.first]) < std::tie(reported_[order_[b.first]].round, b.batch, order_[b.first]);
    });
    return runs_;
}

} // namespace liberafx::gpu_batch

// ---- The frame (LbGpuFrame.h) ----

namespace liberafx::gpu {

namespace gpu_frame_detail {
// A sum of products that stays at the largest number instead of beginning again at 0.
struct Bytes final {
    static constexpr auto kLbMost = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t sum = 0;
    void add(std::uint64_t count, std::uint64_t each = 1) noexcept
    {
        const auto fits = each == 0 || count <= (kLbMost - sum) / each;
        sum = fits ? sum + count * each : kLbMost;
    }
};

// The table of the coarse cells and its read-back.
auto sourceBytes(const std::optional<gpu_payload::FieldSource>& source) noexcept -> std::uint64_t
{
    return source ? (16 + std::uint64_t{source->slots} * 20) * 4 : 0;
}
} // namespace gpu_frame_detail

auto programBytes(const gpu_payload::Program& program) noexcept -> std::uint64_t
{
    const auto capacity = std::uint64_t{program.capacity};
    auto registers = std::uint64_t{};
    auto bytes = gpu_frame_detail::Bytes{};
    for (const auto& kernel : program.kernels)
    {
        registers = std::max<std::uint64_t>(registers, kernel.registers);
        bytes.add(kernel.packet.size());
    }
    bytes.add(capacity, gpuParticleBytes(program.particleLayout) + registers * 4);
    // Each renderer's Render Graph has registers and a row for every particle.
    for (const auto& renderer : program.renderers)
        if (!renderer.renderGraph.packet.empty())
            bytes.add(capacity, (std::uint64_t{renderer.renderGraph.registers} + renderer.renderGraph.stride) * 4);
    for (const auto& draw : program.topologyDraws)
    {
        const auto rows = std::uint64_t{draw.valueRows};
        // The points with their values, and the copy of those for a material (#341).
        bytes.add(draw.pointCapacity(program.capacity), 52 + rows * 32);
        // What the rule keeps: history, one row a particle, counters with the draw arguments, and the tables of a rule graph.
        const auto input = gpu_work::topologyInput(draw, program.capacity);
        const auto sizes = gpu_work::topologySizes(input);
        bytes.add(std::uint64_t{sizes.history} + sizes.meta, 16);
        bytes.add(std::uint64_t{sizes.counters} + sizes.drawnCounters + sizes.ranks + sizes.outputs, 4);
        bytes.add(capacity, std::uint64_t{gpu_work::customTopologyRegisters(input)} * 4);
        // #409: with Interpolate the build has points of its own, each with a word for where its strip starts.
        if (draw.subdivisions > 1) bytes.add(draw.builtCapacity(program.capacity), 56 + rows * 16);
        if (draw.renderGraph) bytes.add(draw.pointCapacity(program.capacity), (std::uint64_t{draw.renderGraph->registers} + draw.renderGraph->stride) * 4);
    }
    if (!program.constraints.empty())
    {
        // The links and the solver's rows, once for all Constraints of the system, and the shapes of each.
        const auto& constraints = program.constraints[0];
        bytes.add(capacity, std::uint64_t{constraints.linkWordsPerParticle} * 4 + std::uint64_t{constraints.scratchFloat4PerParticle} * 16);
        bytes.add(4, 4);
        for (const auto& each : program.constraints) bytes.add(each.shapeCount, 32);
    }
    bytes.add(gpu_frame_detail::sourceBytes(program.fieldSource));
    for (const auto& field : program.particleFields) bytes.add(std::uint64_t{field.dims[0]} * field.dims[1], std::uint64_t{field.dims[2]} * 16 * 4);
    auto events = std::uint32_t{}; // one buffer, as large as the set that needs the most copies of the particles
    for (const auto& set : program.pointSetPublishes)
    {
        bytes.add(std::uint64_t{set.regionWords} * 4 + set.scratchWords, 4);
        if (set.events != 0) events = std::max(events, set.slots);
    }
    bytes.add(events, kLbGpuFullParticleBytes);
    return bytes.sum;
}

auto fluidBytes(const gpu_payload::Fluid2D& fluid) noexcept -> std::uint64_t { return std::uint64_t{fluid.settings.width} * fluid.settings.height * 144; }

auto fluidBytes(const gpu_payload::Fluid3D& fluid) noexcept -> std::uint64_t
{
    // Seven grids of four floats and one of eight, the nodes, the light.
    auto bytes = gpu_frame_detail::Bytes{};
    bytes.add(fluid3DCellCount(fluid.settings), 144);
    bytes.add(std::uint64_t{kLbFluid3DNodeVectors} * 16 + fluid3DLightBytes(fluid.settings) + gpu_frame_detail::sourceBytes(fluid.fieldSource));
    for (const auto& events : fluid.surfaceEvents) // #399
    {
        bytes.add(events.publish.slots, kLbGpuFullParticleBytes);
        bytes.add(std::uint64_t{events.publish.regionWords} + events.publish.scratchWords, 4);
    }
    return bytes.sum;
}

auto scopeBytes(const gpu_payload::ScopePayload& payload) noexcept -> std::uint64_t
{
    auto bytes = gpu_frame_detail::Bytes{};
    for (const auto& program : payload.programs) bytes.add(programBytes(program));
    for (const auto& fluid : payload.fluids2D) bytes.add(fluidBytes(fluid));
    for (const auto& fluid : payload.fluids3D) bytes.add(fluidBytes(fluid));
    return bytes.sum;
}

struct GpuSystem::Private final {
    std::shared_ptr<const gpu_payload::ScopePayload> payload;
    GpuSystemKind kind;
    std::uint32_t index;
    std::uint64_t user;
};

GpuSystem::GpuSystem(const Private& from) : payload_(from.payload), kind_(from.kind), index_(from.index), user_(from.user)
{
    const auto fluid = [&](const auto& description) {
        node_ = &description.nodeId;
        drawMatrix_ = &description.drawMatrix;
        bytes_ = fluidBytes(description);
        order_ = description.settings.stepOrder;
        readsFields_ = description.settings.pushedBy >= 0;
    };
    if (kind_ == GpuSystemKind::Fluid2D) fluid(payload_->fluids2D[index_]);
    else if (kind_ == GpuSystemKind::Fluid3D)
    {
        fluid(payload_->fluids3D[index_]);
        readsFields_ = readsFields_ || payload_->fluids3D[index_].settings.filledBy >= 0;
        publishes_ = !payload_->fluids3D[index_].surfaceEvents.empty();
    }
    else
    {
        program_ = &payload_->programs[index_];
        node_ = &program_->nodeId;
        drawMatrix_ = &program_->drawMatrix;
        bytes_ = programBytes(*program_);
        order_ = 0xffffffffu;
        const auto& spawn = program_->kernels[0].packet;
        const auto& update = program_->kernels[1].packet;
        if (spawn.size() >= 64 && update.size() >= 64) remembers_ = gpu_work::packetRemembers(spawn.data(), update.data()); // else not read from a package
        publishes_ = !program_->pointSetPublishes.empty();
        for (const auto& set : program_->pointSetPublishes) records_ = records_ || set.events != 0;
    }
}

auto GpuSystem::create(std::shared_ptr<const gpu_payload::ScopePayload> payload, GpuSystemKind kind, std::uint32_t index, std::uint64_t user)
    -> std::shared_ptr<GpuSystem>
{
    if (!payload) return {};
    const auto count = kind == GpuSystemKind::Particles ? payload->programs.size() : kind == GpuSystemKind::Fluid2D ? payload->fluids2D.size() :
        kind == GpuSystemKind::Fluid3D ? payload->fluids3D.size() : std::size_t{};
    if (index >= count) return {};
    return std::make_shared<GpuSystem>(Private{std::move(payload), kind, index, user});
}

void GpuSystem::burst(double count, double each, bool keep) noexcept
{
    if (!std::isfinite(count)) return;
    const auto total = std::floor(count);
    const auto triggers = std::max(0.0, total - now_.counter);
    now_.counter = total;
    if (keep && triggers > 0 && each > 0) now_.births.addBurst(static_cast<std::uint32_t>(std::min(triggers * each, 4294967295.0)), program_->capacity);
}

auto GpuFrames::begin() -> Result
{
    const auto guard = std::lock_guard<std::mutex>(lock_);
    if (made_ || closed_) return Result::NotReady;
    auto* free = static_cast<Frame*>(nullptr);
    for (const auto& frame : frames_)
        if (frame->state == Frame::State::Free) free = frame.get();
    if (!free)
    {
        if (frames_.size() >= kLbMost) return Result::Busy;
        frames_.push_back(std::make_unique<Frame>());
        free = frames_.back().get();
    }
    free->state = Frame::State::Made;
    free->scopes.clear();
    free->systems.clear();
    free->steps.clear();
    free->topologies.clear();
    free->views.clear();
    free->words.clear();
    free->mappings.clear();
    made_ = free;
    return Result::Ok;
}

auto GpuFrames::end() noexcept -> Result
{
    if (!made_) return Result::NotReady;
    auto& frame = *made_;
    // The tables grow no more, so the steps can name their rows.
    for (auto& step : frame.steps)
        if (frame.systems[step.system].kind == LIBERA_GPU_SYSTEM_PARTICLES) step.values.fieldMappings = frame.mappings.data() + step.mappings;
    const auto size = [](const auto& table) { return static_cast<std::uint32_t>(table.size()); };
    frame.record = {sizeof(LiberaGpuFrame), size(frame.scopes), size(frame.systems), size(frame.steps), size(frame.topologies), size(frame.views),
        frame.words.size(), frame.mappings.size(), ++number_, frame.scopes.data(), frame.systems.data(), frame.steps.data(), frame.topologies.data(),
        frame.views.data(), frame.words.data(), frame.mappings.data()};
    const auto guard = std::lock_guard<std::mutex>(lock_);
    frame.state = Frame::State::Ready;
    made_ = nullptr;
    return Result::Ok;
}

auto GpuFrames::take() noexcept -> const LiberaGpuFrame*
{
    const auto guard = std::lock_guard<std::mutex>(lock_);
    auto* oldest = static_cast<Frame*>(nullptr);
    for (const auto& frame : frames_)
        if (frame->state == Frame::State::Ready && (!oldest || frame->record.number < oldest->record.number)) oldest = frame.get();
    if (!oldest) return nullptr;
    oldest->state = Frame::State::Taken;
    return &oldest->record;
}

auto GpuFrames::taken() const noexcept -> bool
{
    return std::any_of(frames_.begin(), frames_.end(), [](const auto& frame) { return frame->state == Frame::State::Taken; });
}

auto GpuFrames::giveLast(const LiberaGpuFrame* given, std::uint64_t number, bool& last) noexcept -> bool
{
    last = false;
    const auto guard = std::lock_guard<std::mutex>(lock_);
    for (const auto& frame : frames_)
        if (&frame->record == given && frame->state == Frame::State::Taken && frame->record.number == number)
        {
            frame->state = Frame::State::Free;
            last = closed_ && !taken();
            return true;
        }
    return false;
}

auto GpuFrames::give(const LiberaGpuFrame* given, std::uint64_t number) noexcept -> bool
{
    auto last = false;
    return giveLast(given, number, last);
}

auto GpuFrames::close() noexcept -> bool
{
    const auto guard = std::lock_guard<std::mutex>(lock_);
    closed_ = true;
    made_ = nullptr;
    for (const auto& frame : frames_)
        if (frame->state != Frame::State::Taken) frame->state = Frame::State::Free;
    return !taken();
}

auto frameView(const CoordinateBasis& basis, const double* effectOrigin, const LiberaGpuFrameCamera* camera, LiberaGpuFrameView& out) noexcept -> bool
{
    std::copy(kLbGpuIdentityRows.begin(), kLbGpuIdentityRows.end(), out.view);
    for (auto lane = 0u; lane < kLbRenderProjectionLanes; ++lane) out.projection[lane] = static_cast<float>(kLbDefaultRenderProjection[lane]);
    if (!camera) return true;
    double view[16]{}, projection[4]{};
    if (renderViewFromHost(basis, camera->cameraToWorld, view, effectOrigin) != Result::Ok ||
        renderProjectionFromHost(basis, camera->projection, projection) != Result::Ok) return false;
    for (auto column = 0u; column < 3u; ++column)
    {
        const auto length = std::sqrt(view[column] * view[column] + view[4 + column] * view[4 + column] + view[8 + column] * view[8 + column]);
        if (!(length > 1e-20) || !std::isfinite(length)) return false;
        for (auto row = 0u; row < 3u; ++row) view[row * 4 + column] /= length;
    }
    if (!std::all_of(view, view + 16, [](double value) { return std::isfinite(static_cast<float>(value)); })) return false;
    for (auto lane = 0u; lane < 16u; ++lane) out.view[lane] = static_cast<float>(view[lane]);
    for (auto lane = 0u; lane < 4u; ++lane) out.projection[lane] = static_cast<float>(projection[lane]);
    return true;
}

auto frameDepth(const CoordinateBasis& basis, const double* effectOrigin, const float draw[16], const LiberaGpuFrameDepth& picture, float rows[16]) noexcept -> bool
{
    std::fill_n(rows, 16, 0.0f);
    // Simulation to host, column by column, then into the view: in double, for the origin may be far away.
    float out[16]{};
    for (auto column = 0u; column < 4u; ++column)
    {
        double at[3]{}, placed[3]{};
        for (auto axis = 0u; axis < 3u; ++axis) at[axis] = double{draw[axis * 4 + column]} + (column == 3 && effectOrigin ? effectOrigin[axis] : 0.0);
        if (convertCoordinates(basis, column == 3 ? SpatialValueKind::Position : SpatialValueKind::Vector, true, at, 3, placed) != Result::Ok) return false;
        for (auto row = 0u; row < 3u; ++row)
        {
            const auto* view = picture.worldToView + row * 4;
            out[row * 4 + column] = static_cast<float>(view[0] * placed[0] + view[1] * placed[1] + view[2] * placed[2] + (column == 3 ? view[3] : 0.0));
        }
    }
    // #627: both negative without perspective, where the view is as wide at each depth.
    const auto sign = picture.orthographic != 0 ? -1.0 : 1.0;
    out[12] = static_cast<float>(sign * std::abs(picture.projection[0]));
    out[13] = static_cast<float>(sign * std::abs(picture.projection[1]));
    out[14] = 1;
    out[15] = picture.width == 0 ? 0.0f : 1.0f / static_cast<float>(picture.width);
    if (out[12] == 0 || out[13] == 0 || out[15] == 0 || !std::all_of(out, out + 16, [](float value) { return std::isfinite(value); })) return false;
    std::copy(out, out + 16, rows);
    return true;
}

} // namespace liberafx::gpu
