// #151 fix 2b: CpuSpriteGpu's main-thread API (LiberaFxGodotGpuCpuSprites.h); the render-thread chain is
// LiberaFxGodotGpuCpuSprites.cpp.
#include "LiberaFxGodotGpuCpuSpritesState.h"

namespace liberafx::godot_adapter {
namespace gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;
using namespace cpu_sprite_gpu_detail;

namespace {
// Main thread: runs task on the render thread and waits for it.
auto runAndWait(std::function<Result()> task, String& error) -> Result
{
    auto result = Result::NotReady;
    if (!enqueue([&result, &task]() { result = task(); }))
        return fail(error, "Godot RenderingServer is unavailable", Result::NotReady);
    if (auto* server = RenderingServer::get_singleton()) server->force_sync();
    return result;
}
} // namespace

CpuSpriteGpu::CpuSpriteGpu(CpuSpriteGpuConfig config) : state_(std::make_shared<State>())
{
    state_->config = std::move(config);
    state_->channelTexture.instantiate();
    state_->slotTexture.instantiate();
    state_->valuesTexture.instantiate();
}

CpuSpriteGpu::~CpuSpriteGpu()
{
    if (!state_) return;
    state_->channelTexture->set_texture_rd_rid(RID{});
    state_->slotTexture->set_texture_rd_rid(RID{});
    state_->valuesTexture->set_texture_rd_rid(RID{});
    auto state = state_;
    // Frees after every queued frame; a download still in flight finds the state gone and drops its rows.
    enqueue([state]() mutable {
        state->releaseAll();
        state.reset();
    });
}

auto CpuSpriteGpu::reserve(std::uint32_t count, String& error) -> Result
{
    if (!state_->config.program || !state_->config.program->program) return fail(error, "No CPU sprite GPU program", Result::InvalidBinary);
    if (count <= state_->capacity && state_->capacity != 0) return Result::Ok;
    // The material's textures let go of the old images first (Texture2DRD updates on the render thread, in order).
    state_->channelTexture->set_texture_rd_rid(RID{});
    state_->slotTexture->set_texture_rd_rid(RID{});
    auto& state = *state_;
    const auto result = runAndWait([&state, count, &error]() { return state.grow(count, error); }, error);
    if (result != Result::Ok) return result;
    state_->channelTexture->set_texture_rd_rid(state_->channels);
    state_->slotTexture->set_texture_rd_rid(state_->sort.slotImage);
    return Result::Ok;
}

void CpuSpriteGpu::submit(const RID& multiMesh, std::shared_ptr<const CpuSpriteGpuFrame> frame, const RID& mirrorMultiMesh)
{
    if (!frame || frame->count == 0) return;
    auto state = state_;
    enqueue([state, multiMesh, mirrorMultiMesh, frame]() { state->record(multiMesh, mirrorMultiMesh, *frame, state); });
}

auto CpuSpriteGpu::mirrored() const -> bool
{
    return !state_->mirrorRead || state_->mirrored;
}

auto CpuSpriteGpu::parts() const -> std::uint32_t
{
    return state_->parts();
}

auto CpuSpriteGpu::config() const -> const CpuSpriteGpuConfig&
{
    return state_->config;
}

auto CpuSpriteGpu::chainHash() const -> std::uint64_t
{
    if (chainHash_ != 0) return chainHash_;
    const auto& config = state_->config;
    auto hash = std::uint64_t{1469598103934665603ull};
    const auto mix = [&hash](const void* data, std::size_t bytes) {
        const auto* p = static_cast<const std::uint8_t*>(data);
        for (auto index = std::size_t{}; index < bytes; ++index) hash = (hash ^ p[index]) * 1099511628211ull;
    };
    if (config.program && config.program->program)
    {
        const auto& program = *config.program->program;
        mix(program.packet.data(), program.packet.size());
        mix(&program.stride, sizeof program.stride);
        mix(&program.registers, sizeof program.registers);
        mix(program.slots.data(), sizeof(program.slots[0]) * program.slots.size());
        mix(&config.program->customStride, sizeof config.program->customStride);
    }
    mix(&config.parts, sizeof config.parts);
    if (!config.timeline.empty()) mix(config.timeline.data(), config.timeline.size() * sizeof(float));
    const std::uint32_t flags[]{config.frameBlend ? 1u : 0u, config.sortMode, config.sortMethod, config.sortResolution,
        config.sortBox ? 1u : 0u};
    mix(flags, sizeof flags);
    if (config.sortBox)
    {
        mix(config.sortCenter.data(), sizeof config.sortCenter);
        mix(config.sortExtent.data(), sizeof config.sortExtent);
    }
    chainHash_ = hash == 0 ? 1 : hash;
    return chainHash_;
}

void appendSegment(const CpuSpriteGpuFrame& frame, const std::array<double, 3>& offset, std::vector<float>& segments)
{
    segments.insert(segments.end(), frame.renderRows.begin(), frame.renderRows.end()); // view rows, then draw rows
    segments.push_back(static_cast<float>(offset[0]));
    segments.push_back(static_cast<float>(offset[1]));
    segments.push_back(static_cast<float>(offset[2]));
    segments.push_back(frame.sizeScale);
    // #249: as the gpu-render-graph LodFade constant stores it (1 - fade, 1 - progress, direction, 0).
    segments.push_back(1.0f - frame.lodFade[0]);
    segments.push_back(1.0f - frame.lodFade[1]);
    segments.push_back(frame.lodFade[2]);
    segments.push_back(0.0f);
    auto tier = 0.0f;
    std::memcpy(&tier, &frame.qualityTier, sizeof tier);
    segments.push_back(tier);
    segments.push_back(0.0f);
    segments.push_back(0.0f);
    segments.push_back(0.0f);
}

auto CpuSpriteGpu::sorted() const -> bool
{
    return state_->sorted();
}

auto CpuSpriteGpu::channelTexture() const -> Ref<Texture2DRD>
{
    return state_->channelTexture;
}

auto CpuSpriteGpu::reserveValues(std::uint32_t count, String& error) -> Result
{
    if (count <= state_->valuesCapacity && state_->valuesCapacity != 0) return Result::Ok;
    if (state_->capacity == 0) return fail(error, "The CPU sprite chain has no buffers yet", Result::NotReady);
    state_->valuesTexture->set_texture_rd_rid(RID{});
    auto& state = *state_;
    const auto result = runAndWait([&state, count, &error]() { return state.growValues(count, error); }, error);
    if (result != Result::Ok) return result;
    state_->valuesTexture->set_texture_rd_rid(state_->valuesImage);
    return Result::Ok;
}

auto CpuSpriteGpu::valuesTexture() const -> Ref<Texture2DRD>
{
    return state_->valuesTexture;
}

void CpuSpriteGpu::releaseFrameValues()
{
    for (auto& frame : frames_)
        if (frame && frame.use_count() == 1 && !frame->values.is_empty()) frame->values = PackedByteArray{};
}

auto CpuSpriteGpu::slotTexture() const -> Ref<Texture2DRD>
{
    return state_->slotTexture;
}

auto CpuSpriteGpu::instanceChannels() const -> RID
{
    return state_->spriteCustom;
}

auto CpuSpriteGpu::takeFrame() -> std::shared_ptr<CpuSpriteGpuFrame>
{
    for (auto& frame : frames_)
    {
        if (!frame || frame.use_count() != 1) continue;
        // Reset like a new frame, keeping the arrays' storage (resized by the caller, mostly to the same size).
        auto particles = std::move(frame->particles);
        auto custom = std::move(frame->custom);
        *frame = CpuSpriteGpuFrame{};
        frame->particles = std::move(particles);
        frame->custom = std::move(custom);
        return frame;
    }
    auto made = std::make_shared<CpuSpriteGpuFrame>();
    for (auto& frame : frames_)
        if (!frame || frame.use_count() != 1) { if (!frame) { frame = made; break; } }
    return made;
}

auto CpuSpriteGpu::reachMargin(double estimate, double& out) const -> bool
{
    std::lock_guard<std::mutex> guard(state_->lock);
    state_->reach.estimate(estimate);
    if (!state_->reach.known()) return false;
    out = state_->reach.margin();
    return true;
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto CpuSpriteGpu::readInstances(const RID& multiMesh, std::uint32_t count, std::vector<float>& instances,
    std::vector<float>& channels) -> bool
{
    instances.clear();
    channels.clear();
    auto& state = *state_;
    auto error = String{};
    const auto total = count * state.parts();
    const auto result = runAndWait([&]() -> Result {
        auto* server = RenderingServer::get_singleton();
        if (!state.device || !server || total == 0) return Result::NotReady;
        const auto buffer = server->multimesh_get_buffer_rd_rid(multiMesh);
        const auto bytes = state.device->buffer_get_data(buffer, 0, total * kLbInstanceBytes);
        const auto image = state.device->texture_get_data(state.channels, 0);
        if (bytes.size() != static_cast<std::int64_t>(total) * kLbInstanceBytes) return Result::NotReady;
        instances.resize(std::size_t{total} * 16);
        std::memcpy(instances.data(), bytes.ptr(), instances.size() * 4);
        const auto* texels = reinterpret_cast<const float*>(image.ptr());
        channels.resize(std::size_t{total} * 16);
        for (auto instance = 0u; instance < total; ++instance)
        {
            const auto row = instance / sprites::kLbInstancesPerRow, column = instance % sprites::kLbInstancesPerRow;
            const auto offset = (std::size_t{row} * sprites::kLbInstancesPerRow * 4 + column * 4) * 4;
            if ((offset + 16) * 4 > static_cast<std::size_t>(image.size())) return Result::NotReady;
            std::memcpy(channels.data() + std::size_t{instance} * 16, texels + offset, 16 * 4);
        }
        return Result::Ok;
    }, error);
    return result == Result::Ok;
}
#endif

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
