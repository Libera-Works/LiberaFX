#include "LiberaFxGodotFluid2DBridge.h"
#include "../Gpu/LiberaFxGodotGpuDetail.h"
#include "../Gpu/LiberaFxGodotTestReadback.h"

namespace {
// Output textures: sampled, written by compute, copied by GPU particle consumers (FlowMaps) and cleared on
// reuse from the fluid grid pool (#123).
const std::int64_t outputTextureUsage = godot::RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
    godot::RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | godot::RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
    godot::RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT;

}

namespace liberafx::godot_adapter {
namespace detail {

auto error(String& target, const String& message, Result result) -> Result
{
    target = message;
    return result;
}

auto FluidRenderBridge::initialize(String& detail) -> Result
{
    if (!Thread::is_main_thread()) {
        return error(detail, "Godot Fluid2D initialization must run on the main thread",
            Result::InvalidArgument);
    }
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    enqueue([this, result, message]() {
        *result = initializeOnRenderThread(*message);
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    }
    detail = *message;
    return *result;
}

auto FluidRenderBridge::allocate(const Fluid2DSettings& settings, FluidResources& output, String& error, const RID& sourceMap) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto resources = std::make_shared<FluidResources>();
    resources->sourceMap = sourceMap;
    enqueue([this, settings, resources, result, message]() {
        *result = allocateOnRenderThread(settings, *resources, *message);
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    }
    error = *message;
    if (*result == Result::Ok) {
        output = std::move(*resources);
    }
    return *result;
}

auto FluidRenderBridge::uploadMap(const Ref<Texture2D>& texture, RID& output, String& error) -> Result
{
    if (texture.is_null()) return detail::error(error, "A Flow Map has no texture", Result::InvalidArgument);
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto map = std::make_shared<RID>();
    enqueue([this, texture, map, result, message]() {
        auto bytes = std::uint64_t{};
        *result = device_ ? gpu_runtime_detail::uploadFlowMap(*device_, texture, *map, bytes, *message)
            : detail::error(*message, "Godot Fluid2D RenderingDevice is not initialized");
    });
    if (auto* server = RenderingServer::get_singleton()) server->force_sync();
    error = *message;
    output = *map;
    return *result;
}

void FluidRenderBridge::releaseMaps(std::vector<RID> maps)
{
    enqueue([this, maps = std::move(maps)]() {
        if (!device_) return;
        for (const auto& map : maps) device_->free_rid(map);
    });
}

#if defined(LIBERAFX_GODOT_TEST_HOOKS)
auto FluidRenderBridge::testReadFields(const FluidResources& resources, std::uint64_t fieldBytes,
    std::array<PackedByteArray, kLbFieldCount>& output, String& detail) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto fields = std::make_shared<std::array<PackedByteArray, kLbFieldCount>>();
    enqueue([this, resources, fieldBytes, result, message, fields]() {
        if (!device_) {
            *message = "Global Fluid2D RenderingDevice is unavailable for test readback";
            return;
        }
        finishRecordedWork(*device_);
        for (auto index = std::size_t{}; index < kLbFieldCount; ++index) {
            (*fields)[index] = device_->buffer_get_data(resources.fields[index]);
            if (static_cast<std::uint64_t>((*fields)[index].size()) != fieldBytes) {
                *message = "Global Fluid2D field readback returned an unexpected byte count";
                return;
            }
        }
        *result = Result::Ok;
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    } else {
        return error(detail, "Godot RenderingServer is unavailable for Fluid2D test readback");
    }
    detail = *message;
    if (*result == Result::Ok) {
        output = std::move(*fields);
    }
    return *result;
}
#endif

#if defined(LIBERAFX_GODOT_TEST_HOOKS)
auto FluidRenderBridge::testZeroVelocity(const FluidResources& resources, std::uint64_t fieldBytes,
    String& detail) -> Result
{
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(fieldBytes)) != OK) {
        return error(detail, "Could not allocate Fluid2D test velocity reset", Result::InsufficientWork);
    }
    zero.fill(0);
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    enqueue([this, resources, zero, result, message]() {
        if (!device_) {
            *message = "Global Fluid2D RenderingDevice is unavailable";
            return;
        }
        for (const auto field : {Fluid2DField::Velocity, Fluid2DField::VelocityScratch}) {
            if (device_->buffer_update(resources.fields[static_cast<std::size_t>(field)],
                    0, static_cast<std::uint32_t>(zero.size()), zero) != OK) {
                *message = "Could not clear Fluid2D test velocity";
                return;
            }
        }
        *result = Result::Ok;
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    } else {
        return error(detail, "Godot RenderingServer is unavailable for Fluid2D test setup");
    }
    detail = *message;
    return *result;
}
#endif

auto FluidRenderBridge::release(FluidResources resources, String& error) -> Result
{
    auto result = std::make_shared<Result>(Result::Ok);
    auto message = std::make_shared<String>();
    enqueue([this, resources = std::move(resources), result, message]() mutable {
        releaseOnRenderThread(resources);
        *result = Result::Ok;
        *message = String{};
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    }
    error = *message;
    return *result;
}

void FluidRenderBridge::shutdown()
{
    enqueue([this]() {
        if (!device_) {
            return;
        }
        releasePipelineResources();
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    }
}

auto FluidRenderBridge::initializeOnRenderThread(String& detail) -> Result
{
    auto* server = RenderingServer::get_singleton();
    device_ = server ? server->get_rendering_device() : nullptr;
    if (!device_) {
        detail = "Godot GPU fluid requires a RenderingDevice renderer (Forward+ or Mobile); "
            "Compatibility and headless/null devices are unsupported";
        return Result::NotReady;
    }
    // #311: shared by every fluid and freed by the cache only.
    if (programs_.create(*device_, liberafx::gpu_work::Module::Fluid2D, detail) != Result::Ok) return Result::NotReady;
    auto sampler = Ref<RDSamplerState>{};
    sampler.instantiate();
    sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    sampler->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    sampler->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    sampler_ = device_->sampler_create(sampler);
    if (!sampler_.is_valid()) {
        releasePipelineResources();
        return error(detail, "Could not create the sampler of Fluid2D");
    }
    return Result::Ok;
}

auto FluidRenderBridge::allocateOnRenderThread(const Fluid2DSettings& settings, FluidResources& resources, String& detail) -> Result
{
    if (!device_) {
        return error(detail, "Godot Fluid2D RenderingDevice is not initialized");
    }
    const auto cells = static_cast<std::uint64_t>(settings.width) * settings.height;
    const auto fieldBytes = cells * 16;
    if (fieldBytes > std::numeric_limits<std::uint32_t>::max()) {
        return error(detail, "Fluid2D field allocation exceeds Godot's buffer limit",
            Result::InsufficientWork);
    }
    if (!device_->texture_is_format_supported_for_usage(
            RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT, outputTextureUsage)) {
        return error(detail, "Godot's RenderingDevice cannot sample and store RGBA16F Fluid2D output",
            Result::UnsupportedBinary);
    }
    if (!device_->texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, outputTextureUsage))
    {
        return error(detail, "Sampled RGBA32Float fluid fields are unsupported", Result::UnsupportedBinary);
    }
    // #123: the grid set (fields and the three outputs) comes from the pool. The first list clears it.
    const auto key = liberafx::gpu::fluidGridKey(settings);
    auto grid = fluid_pool::Grid{};
    const auto acquired = fluid_pool::acquire(key, grid,
        [this](const liberafx::gpu::FluidGridKey& wanted, fluid_pool::Grid& out) { return allocateGrid(wanted, out); });
    if (acquired == liberafx::gpu::FluidGridAcquire::Dropped) {
        return error(detail, "The fluid grid pool is over its fluidMemoryMiB cap", kLbFluid2DDroppedByPool);
    }
    if (acquired == liberafx::gpu::FluidGridAcquire::Failed) {
        return error(detail, "Could not allocate the Fluid2D grid buffers and output textures",
            Result::InsufficientWork);
    }
    for (auto index = std::size_t{}; index < kLbFieldCount; ++index) {
        resources.fields[index] = grid.buffers[index];
    }
    resources.output = grid.textures[0];
    resources.fieldOutput = grid.textures[1];
    resources.colorOutput = grid.textures[2];
    resources.gridKey = key;
    resources.pooled = true;
    // Zeroed grids (water fills its depth), then every texture once.
    auto noFields = PackedByteArray{};
    if (!stepOnRenderThread(resources, settings, 0, noFields, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1})) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not record how a Fluid2D begins");
    }
    return Result::Ok;
}

void FluidRenderBridge::restartOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings)
{
    if (!device_) {
        return;
    }
    if (resources.fluidField) gpu_detail::forgetFluidGrid(*device_, *resources.fluidField);
    resources.simulation->work = {};
    auto noFields = PackedByteArray{};
    if (!stepOnRenderThread(resources, settings, 0, noFields, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1})) {
        recordError("Godot could not record how a Fluid2D begins");
    }
}

auto FluidRenderBridge::stepOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings, double delta,
    PackedByteArray& worldFields, const std::array<double, 16>& domainToEffect) -> bool
{
    namespace gpu_work = liberafx::gpu_work;
    auto& simulation = *resources.simulation;
    const auto steps = delta > 0;
    const auto readers = steps && resources.fluidField ? resources.fluidField->readers.load() : 0u;
    // A Flow Map stands still: it is made once for each of its readers.
    if (steps && !gpu_work::fluid2DNeedsStep(simulation.work, settings, readers, resources.fluidField && resources.fluidField->copies.takeLost()))
        return true;
    auto blockWords = std::uint32_t{};
    if (steps && !worldFields.is_empty() &&
        !simulation.worldFields.upload(*device_, worldFields, resources.frame, settings.inLoop != 0, blockWords)) return false;
    if (steps && resources.fluidField) gpu_detail::beginFluidGrid(*device_, *resources.fluidField);

    auto& given = simulation.given;
    given.clear();
    const auto give = [&](const RID& resource) {
        given.push_back(resource);
        return static_cast<std::uint32_t>(given.size() - 1);
    };
    auto input = gpu_work::Fluid2DStep{};
    input.delta = delta;
    const auto placed = gpu_detail::rowMajor(domainToEffect);
    for (auto index = std::size_t{}; index < placed.size(); ++index) input.domainToEffect[index] = static_cast<float>(placed[index]);
    for (auto index = std::size_t{}; index < resources.fields.size(); ++index) input.fields[index] = give(resources.fields[index]);
    input.dye = give(resources.output);
    input.raw = give(resources.fieldOutput);
    input.color = give(resources.colorOutput);
    if (blockWords != 0) {
        input.worldFields = give(simulation.worldFields.buffer);
        input.worldFieldWords = blockWords;
    }
    if (resources.sourceMap.is_valid()) input.sourceMap = give(resources.sourceMap);
    // Fluid Field (field-kinds.md §7.1): once per frame while a Field collects the tags, the coarse grids into the Divergence scratch.
    auto slot = readers != 0 ? resources.fluidField->copies.begin(readers, placed) : -1;
    input.cpuGrid = slot >= 0 ? 1 : 0;
    input.gpuGrid = (readers & liberafx::gpu::kLbFluidReadByGpu) != 0 ? 1 : 0;

    simulation.builder.reset();
    const auto made = gpu_work::addFluid2DStep(simulation.builder, simulation.work, settings, input);
    const auto list = simulation.builder.view();
    simulation.kept.sampler = sampler_;
    auto unused = RID{};
    const auto readBack = [&](const gpu_work::Readback&, const RID& buffer) {
        gpu_detail::queueFluidFieldReadback(*device_, resources.fluidField, buffer, std::exchange(slot, -1));
    };
    const auto done = made.valid && (list.dispatchCount == 0 || gpu_detail::recordGpuWork(*device_, programs_, list, given.data(),
        static_cast<std::uint32_t>(given.size()), simulation.kept, gpu_work::kLbUnbound, unused, nullptr, -1, std::ref(readBack)));
    if (slot >= 0) resources.fluidField->copies.arrived(slot, nullptr, 0);
    if (done && input.gpuGrid != 0)
        gpu_detail::fluidGridMade(*resources.fluidField, resources.fields[static_cast<std::size_t>(Fluid2DField::Divergence)], placed);
    return done;
}

void FluidRenderBridge::releaseOnRenderThread(FluidResources& resources)
{
    if (!device_) {
        if (resources.pooled) {
            fluid_pool::forget(resources.gridKey);
        }
        resources = FluidResources{};
        return;
    }
    if (resources.fluidField) gpu_detail::removeFluidGrid(*device_, *resources.fluidField);
    resources.simulation->kept.release(*device_);
    resources.simulation->worldFields.release(*device_);
    if (resources.pooled) {
        // #123: the grid set goes back to the pool for the next play.
        auto grid = fluid_pool::Grid{};
        grid.buffers.assign(resources.fields.begin(), resources.fields.end());
        grid.textures = {resources.output, resources.fieldOutput, resources.colorOutput};
        fluid_pool::release(resources.gridKey, std::move(grid));
        resources.pooled = false;
        resources.fields = {};
        resources.output = resources.fieldOutput = resources.colorOutput = RID{};
    }
    if (resources.colorOutput.is_valid())
    {
        device_->free_rid(resources.colorOutput); resources.colorOutput = RID{};
    }
    if (resources.fieldOutput.is_valid())
    {
        device_->free_rid(resources.fieldOutput);
        resources.fieldOutput = RID{};
    }
    resources.sourceMap = RID{}; // releaseMaps
    if (resources.output.is_valid()) {
        device_->free_rid(resources.output);
        resources.output = RID{};
    }
    for (auto& field : resources.fields) {
        if (field.is_valid()) {
            device_->free_rid(field);
            field = RID{};
        }
    }
}

auto FluidRenderBridge::allocateGrid(const liberafx::gpu::FluidGridKey& key, fluid_pool::Grid& grid) -> bool
{
    if (!device_) {
        return false;
    }
    const auto discard = [&]() {
        for (const auto& rid : grid.textures) device_->free_rid(rid);
        for (const auto& rid : grid.buffers) device_->free_rid(rid);
        grid = fluid_pool::Grid{};
        return false;
    };
    const auto cells = liberafx::gpu::fluidGridCells(key);
    for (auto index = std::size_t{}; index < kLbFieldCount; ++index) {
        const auto field = device_->storage_buffer_create(static_cast<std::uint32_t>(cells * 16));
        if (!field.is_valid()) {
            return discard();
        }
        grid.buffers.push_back(field);
    }
    // Dye (RGBA16F), fields (RGBA32F) and straight colour (RGBA16F). The first list of a fluid writes all.
    const RenderingDevice::DataFormat formats[3] = {RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT,
        RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT};
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_width(key.width);
    format->set_height(key.height);
    format->set_depth(1);
    format->set_array_layers(1);
    format->set_mipmaps(1);
    format->set_samples(RenderingDevice::TEXTURE_SAMPLES_1);
    format->set_usage_bits(outputTextureUsage);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    for (auto index = 0; index < 3; ++index) {
        format->set_format(formats[index]);
        const auto texture = device_->texture_create(format, view);
        if (!texture.is_valid()) {
            return discard();
        }
        grid.textures.push_back(texture);
    }
    return true;
}

auto FluidRenderBridge::prewarmGrids(const liberafx::gpu::FluidGridKey& key, std::uint32_t count) -> std::uint32_t
{
    auto ready = std::make_shared<std::uint32_t>(0);
    enqueue([this, key, count, ready]() {
        *ready = fluid_pool::prewarm(key, count,
            [this](const liberafx::gpu::FluidGridKey& wanted, fluid_pool::Grid& out) { return allocateGrid(wanted, out); });
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    }
    return *ready;
}

namespace {
auto sharedSlot() -> Ref<FluidRenderBridge>&
{
    static Ref<FluidRenderBridge> bridge;
    return bridge;
}
} // namespace

auto sharedFluid2DBridge(Ref<FluidRenderBridge>& out, String& detail) -> Result
{
    auto& slot = sharedSlot();
    if (slot.is_null()) {
        auto bridge = Ref<FluidRenderBridge>{};
        bridge.instantiate();
        const auto result = bridge->initialize(detail);
        if (result != Result::Ok) {
            bridge->shutdown();
            return result;
        }
        slot = bridge;
    }
    out = slot;
    return Result::Ok;
}

void releaseSharedFluid2DBridge()
{
    auto bridge = sharedSlot();
    sharedSlot().unref();
    if (bridge.is_valid() && RenderingServer::get_singleton()) {
        bridge->shutdown();
    }
}

void FluidRenderBridge::releasePipelineResources()
{
    if (!device_) {
        return;
    }
    programs_ = {};
    if (sampler_.is_valid()) {
        device_->free_rid(sampler_);
        sampler_ = RID{};
    }
}

} // namespace detail
} // namespace liberafx::godot_adapter
