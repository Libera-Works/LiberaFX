#include "LiberaFxGodotFluid3DBridge.h"
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;
using liberafx::gpu::Fluid3DField;
namespace gpu_work = liberafx::gpu_work;

// The tags of the read-backs that a list asks for.
enum Copied : std::uint32_t { Cells, Grid };

auto fail(String& target, const String& message, Result result = Result::NotReady) -> Result
{
    target = message;
    return result;
}
} // namespace

void Bridge::enqueue(std::function<void()> task)
{
    if (!queue_->enqueue(std::move(task))) recordError("Godot RenderingServer is unavailable");
}

void Bridge::sync()
{
    if (auto* server = RenderingServer::get_singleton()) server->force_sync();
}

void Bridge::recordError(const String& detail)
{
    std::lock_guard<std::mutex> lock(errorMutex_);
    if (asyncError_.is_empty()) asyncError_ = detail;
}

auto Bridge::hasError(String& detail) -> bool
{
    std::lock_guard<std::mutex> lock(errorMutex_);
    if (asyncError_.is_empty()) return false;
    detail = asyncError_;
    asyncError_ = String{};
    return true;
}

auto Bridge::initialize(String& detail) -> Result
{
    if (!Thread::is_main_thread()) return fail(detail, "Godot Fluid 3D initialization must run on the main thread", Result::InvalidArgument);
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto self = shared_from_this();
    enqueue([self, result, message]() { *result = self->initializeOnRenderThread(*message); });
    sync();
    detail = *message;
    return *result;
}

auto Bridge::initializeOnRenderThread(String& detail) -> Result
{
    auto* server = RenderingServer::get_singleton();
    device_ = server ? server->get_rendering_device() : nullptr;
    if (!device_)
        return fail(detail, "Godot Fluid 3D requires a RenderingDevice renderer (Forward+ or Mobile); "
            "Compatibility and headless/null devices are unsupported");
    // #311: shared by every fluid and freed by the cache only.
    constexpr gpu_work::Module modules[]{gpu_work::Module::Fluid3D, gpu_work::Module::Fluid3DSurfaceEvents, gpu_work::Module::Fluid3DVolumeTexture};
    for (auto index = std::size_t{}; index < programs_.size(); ++index)
        if (programs_[index].create(*device_, modules[index], detail) != Result::Ok) return Result::NotReady;
    return Result::Ok;
}

auto Bridge::allocate(const liberafx::gpu::Fluid3DSettings& settings, const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& output,
    String& detail) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto resources = std::make_shared<Resources>();
    auto self = shared_from_this();
    enqueue([self, settings, collect, events, resources, result, message]() {
        *result = self->allocateOnRenderThread(settings, collect, events, *resources, *message);
    });
    sync();
    detail = *message;
    if (*result == Result::Ok) output = std::move(*resources);
    return *result;
}

auto Bridge::allocateOnRenderThread(const liberafx::gpu::Fluid3DSettings& settings, const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& resources,
    String& detail) -> Result
{
    if (!device_) return fail(detail, "Godot Fluid 3D RenderingDevice is not initialized");
    // #123: the grid set comes from the pool. The first list clears it.
    const auto key = liberafx::gpu::fluidGridKey(settings);
    auto grid = fluid_pool::Grid{};
    const auto acquired = fluid_pool::acquire(key, grid,
        [this](const liberafx::gpu::FluidGridKey& wanted, fluid_pool::Grid& out) { return allocateGrid(wanted, out); });
    if (acquired == liberafx::gpu::FluidGridAcquire::Dropped)
        return fail(detail, "The fluid grid pool is over its fluidMemoryMiB cap", kLbDroppedByPool);
    if (acquired == liberafx::gpu::FluidGridAcquire::Failed)
        return fail(detail, "Could not allocate a Fluid 3D grid buffer", Result::InsufficientWork);
    for (auto index = 0; index < liberafx::gpu::kLbFluid3DFieldCount; ++index)
        resources.fields[index] = grid.buffers[static_cast<std::size_t>(index)];
    resources.gridKey = key;
    resources.pooled = true;
    const auto nodes = liberafx::gpu::makeFluid3DNodes(settings);
    auto nodeBytes = PackedByteArray{};
    nodeBytes.resize(static_cast<std::int64_t>(sizeof(nodes)));
    std::memcpy(nodeBytes.ptrw(), nodes.data(), sizeof(nodes));
    resources.nodes = device_->storage_buffer_create(static_cast<std::uint32_t>(sizeof(nodes)), nodeBytes);
    if (!resources.nodes.is_valid())
    {
        releaseOnRenderThread(resources);
        return fail(detail, "Could not allocate the Fluid 3D node buffer", Result::InsufficientWork);
    }
    // Pushing Fields (#191): no World Field buffer yet; the first frame with words makes one of that size.
    if (!collect.tags.empty())
    {
        const auto created = gpu_detail::createFieldReadback(*device_, collect, resources.readback, detail);
        if (created != Result::Ok) { releaseOnRenderThread(resources); return created; }
    }
    // fluid-3d.md §5.1: the volume textures the ray march samples, W x H x D rgba16f.
    {
        auto format = Ref<RDTextureFormat>{};
        format.instantiate();
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_3D);
        format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
        format->set_width(settings.width);
        format->set_height(settings.height);
        format->set_depth(settings.depth);
        format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
            RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        resources.volumeFields = device_->texture_create(format, view);
        resources.volumeHeat = device_->texture_create(format, view);
        if (!resources.volumeFields.is_valid() || !resources.volumeHeat.is_valid())
        {
            releaseOnRenderThread(resources);
            return fail(detail, "Could not allocate the Fluid 3D volume textures", Result::InsufficientWork);
        }
        if (liberafx::gpu::fluid3DLit(settings) &&
            !createLightGrid(*device_, settings, resources.volumeFields, resources.volumeHeat, resources.light, detail))
        {
            releaseOnRenderThread(resources);
            return Result::InsufficientWork;
        }
    }
    if (!createSurfaceEvents(*device_, settings, events, resources.surfaceEvents, detail))
    {
        releaseOnRenderThread(resources);
        return Result::InsufficientWork;
    }
    return Result::Ok;
}

void Bridge::step(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings, double delta, std::uint32_t seed,
    PackedByteArray worldFields, std::array<float, 16> domainToEffect)
{
    auto self = shared_from_this();
    enqueue([self, resources, settings, delta, seed, worldFields, domainToEffect]() mutable {
        if (self->device_ && !self->stepOnRenderThread(resources, settings, delta, seed, worldFields, domainToEffect))
            self->recordError("Godot could not record the step of a Fluid 3D");
    });
}

auto Bridge::stepOnRenderThread(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings, double delta, std::uint32_t seed,
    PackedByteArray& worldFields, const std::array<float, 16>& domainToEffect) -> bool
{
    auto& simulation = *resources.simulation;
    const auto steps = delta > 0;
    auto blockWords = std::uint32_t{};
    if (steps && !worldFields.is_empty() && !simulation.worldFields.upload(*device_, worldFields, resources.frame, settings.inLoop != 0, blockWords)) return false;
    if (steps && resources.fluidField) gpu_detail::beginFluidGrid(*device_, *resources.fluidField);

    auto& given = simulation.given;
    given.clear();
    const auto give = [&](const RID& resource) {
        given.push_back(resource);
        return static_cast<std::uint32_t>(given.size() - 1);
    };
    auto input = gpu_work::Fluid3DStep{};
    input.delta = delta;
    const auto placed = gpu_detail::rowMajor(domainToEffect);
    for (auto index = std::size_t{}; index < placed.size(); ++index) input.domainToEffect[index] = static_cast<float>(placed[index]);
    for (auto index = std::size_t{}; index < resources.fields.size(); ++index) input.fields[index] = give(resources.fields[index]);
    input.nodes = give(resources.nodes);
    if (blockWords != 0)
    {
        input.worldFields = give(simulation.worldFields.buffer);
        input.worldFieldWords = blockWords;
    }
    input.seed = seed;
    // #399: the points that the water throws in this frame, or none, which clears those of the frame before.
    simulation.sprays.clear();
    for (const auto& item : resources.surfaceEvents) simulation.sprays.push_back({item->config.events, give(item->records)});
    input.sprays = simulation.sprays.data();
    input.sprayCount = static_cast<std::uint32_t>(simulation.sprays.size());
    input.volumeFields = give(resources.volumeFields);
    input.volumeHeat = give(resources.volumeHeat);
    // W6-3 and Fluid Field (field-kinds.md §7.1), once per frame while a Field collects the tags: dense cells into the table, the coarse
    // grids into the Divergence scratch.
    auto cellsSlot = steps && resources.readback ? gpu_detail::beginFieldReadback(*resources.readback) : -1;
    if (cellsSlot >= 0)
    {
        input.cells = give(resources.readback->cells);
        input.cellSlots = gpu_detail::GpuFieldReadbackState::Slots;
        input.cellSize = resources.readback->cell;
        input.cellsTag = Cells;
    }
    const auto readers = steps && resources.fluidField ? resources.fluidField->readers.load() : 0u;
    auto gridSlot = readers != 0 ? resources.fluidField->copies.begin(readers, placed) : -1;
    input.cpuGrid = gridSlot >= 0 ? 1 : 0;
    input.cpuGridTag = Grid;
    input.gpuGrid = (readers & liberafx::gpu::kLbFluidReadByGpu) != 0 ? 1 : 0;

    simulation.builder.reset();
    const auto made = gpu_work::addFluid3DStep(simulation.builder, simulation.work, settings, input);
    const auto list = simulation.builder.view();
    auto unused = RID{};
    // Whoever queues a copy frees its slot when that fails.
    const auto readBack = [&](const gpu_work::Readback& wanted, const RID& buffer) {
        if (wanted.tag == Cells) gpu_detail::queueFieldReadback(*device_, resources.readback, std::exchange(cellsSlot, -1));
        else gpu_detail::queueFluidFieldReadback(*device_, resources.fluidField, buffer, std::exchange(gridSlot, -1));
    };
    const auto done = made.valid && (list.dispatchCount == 0 || gpu_detail::recordGpuWork(*device_, programs_, list, given.data(),
        static_cast<std::uint32_t>(given.size()), simulation.kept, gpu_work::kLbUnbound, unused, nullptr, -1, std::ref(readBack)));
    if (cellsSlot >= 0)
    {
        std::lock_guard<std::mutex> guard(resources.readback->lock);
        resources.readback->pending[cellsSlot] = false;
    }
    if (gridSlot >= 0) resources.fluidField->copies.abandon(gridSlot);
    if (done && input.gpuGrid != 0)
        gpu_detail::fluidGridMade(*resources.fluidField, resources.fields[static_cast<std::size_t>(Fluid3DField::Divergence)], placed);
    return done;
}

void Bridge::stop(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings)
{
    auto self = shared_from_this();
    enqueue([self, resources, settings]() {
        if (self->device_ && !self->stopOnRenderThread(resources, settings)) self->recordError("Godot could not clear the spray of a Fluid 3D");
    });
}

auto Bridge::stopOnRenderThread(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings) -> bool
{
    if (resources.fluidField) gpu_detail::forgetFluidGrid(*device_, *resources.fluidField);
    if (resources.readback) gpu_detail::forgetFieldReadback(*resources.readback); // its points
    auto& simulation = *resources.simulation;
    auto& given = simulation.given;
    given.assign(1, resources.fields[static_cast<std::size_t>(Fluid3DField::Published)]);
    auto input = gpu_work::Fluid3DStep{}; // every field is 0, the first given buffer: the list takes only Published
    simulation.sprays.clear();
    for (const auto& item : resources.surfaceEvents)
    {
        simulation.sprays.push_back({item->config.events, static_cast<std::uint32_t>(given.size())});
        given.push_back(item->records);
    }
    input.sprays = simulation.sprays.data();
    input.sprayCount = static_cast<std::uint32_t>(simulation.sprays.size());
    simulation.builder.reset();
    gpu_work::addFluid3DStop(simulation.builder, simulation.work, settings, input);
    const auto list = simulation.builder.view();
    auto unused = RID{};
    return list.dispatchCount == 0 || gpu_detail::recordGpuWork(*device_, programs_, list, given.data(), static_cast<std::uint32_t>(given.size()),
        simulation.kept, gpu_work::kLbUnbound, unused);
}

void Bridge::dispatchLight(const Resources& resources, const liberafx::gpu::Fluid3DLightPlan& plan)
{
    auto self = shared_from_this();
    enqueue([self, light = resources.light, plan]() {
        if (self->device_ && !dispatchLightGrid(*self->device_, light, plan)) self->recordError("Godot could not fill the light grid of a Fluid 3D");
    });
}

void Bridge::release(Resources resources)
{
    auto self = shared_from_this();
    enqueue([self, resources]() mutable { self->releaseOnRenderThread(resources); });
}

void Bridge::releaseOnRenderThread(Resources& resources)
{
    if (!device_)
    {
        if (resources.pooled) fluid_pool::forget(resources.gridKey);
        resources = Resources{};
        return;
    }
    resources.simulation->kept.release(*device_);
    resources.simulation->worldFields.release(*device_);
    if (resources.fluidField) gpu_detail::removeFluidGrid(*device_, *resources.fluidField);
    gpu_detail::releaseFieldReadback(*device_, resources.readback);
    releaseLightGrid(*device_, resources.light);
    releaseSurfaceEvents(*device_, resources.surfaceEvents);
    for (auto* rid : {&resources.nodes, &resources.volumeFields, &resources.volumeHeat})
        if (rid->is_valid()) { device_->free_rid(*rid); *rid = RID{}; }
    if (resources.pooled)
    {
        // #123: the grid set goes back to the pool for the next play.
        auto grid = fluid_pool::Grid{};
        grid.buffers.assign(resources.fields.begin(), resources.fields.end());
        fluid_pool::release(resources.gridKey, std::move(grid));
        resources.pooled = false;
        resources.fields = {};
    }
    for (auto& field : resources.fields)
        if (field.is_valid()) { device_->free_rid(field); field = RID{}; }
}

auto Bridge::allocateGrid(const liberafx::gpu::FluidGridKey& key, fluid_pool::Grid& grid) -> bool
{
    if (!device_) return false;
    const auto cells = liberafx::gpu::fluidGridCells(key);
    for (auto index = 0; index < liberafx::gpu::kLbFluid3DFieldCount; ++index)
    {
        // Published holds two vectors per cell (motion, then heat).
        const auto bytes = cells * 16 * (index == static_cast<int>(Fluid3DField::Published) ? 2 : 1);
        const auto rid = bytes <= std::numeric_limits<std::int32_t>::max() ? device_->storage_buffer_create(static_cast<std::uint32_t>(bytes)) : RID{};
        if (!rid.is_valid())
        {
            for (const auto& created : grid.buffers) device_->free_rid(created);
            grid.buffers.clear();
            return false;
        }
        grid.buffers.push_back(rid);
    }
    return true;
}

auto Bridge::prewarmGrids(const liberafx::gpu::FluidGridKey& key, std::uint32_t count) -> std::uint32_t
{
    auto ready = std::make_shared<std::uint32_t>(0);
    auto self = shared_from_this();
    enqueue([self, key, count, ready]() {
        *ready = fluid_pool::prewarm(key, count,
            [&self](const liberafx::gpu::FluidGridKey& wanted, fluid_pool::Grid& out) { return self->allocateGrid(wanted, out); });
    });
    sync();
    return *ready;
}

namespace {
auto sharedSlot() -> std::shared_ptr<Bridge>&
{
    static std::shared_ptr<Bridge> bridge;
    return bridge;
}
} // namespace

auto sharedBridge(std::shared_ptr<Bridge>& out, String& detail) -> Result
{
    auto& slot = sharedSlot();
    if (!slot)
    {
        auto bridge = std::make_shared<Bridge>();
        const auto result = bridge->initialize(detail);
        if (result != Result::Ok)
        {
            bridge->shutdown();
            return result;
        }
        slot = std::move(bridge);
    }
    out = slot;
    return Result::Ok;
}

void releaseSharedBridge()
{
    auto bridge = std::move(sharedSlot());
    sharedSlot().reset();
    if (bridge && RenderingServer::get_singleton()) bridge->shutdown();
}

void Bridge::shutdown()
{
    auto self = shared_from_this();
    enqueue([self]() {
        if (!self->device_) return;
        self->programs_ = {};
    });
    sync();
}

} // namespace liberafx::godot_adapter::fluid3d
