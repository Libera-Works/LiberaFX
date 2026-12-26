#include "LiberaFxGodotFluid3DBridge.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "LiberaFluid3DShaderSource.h"
#include "LiberaFluid3DVolumeTextureShader.h"
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <algorithm>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;
using liberafx::gpu::Fluid3DConstants;
using liberafx::gpu::Fluid3DDispatch;
using liberafx::gpu::Fluid3DField;
using liberafx::gpu::Fluid3DPass;

// The fluid-3d module emits one GLSL source per kernel, in Fluid3DPass order (Collect, then the two FieldGrid, then the four of water).
auto source(std::uint32_t kernel) noexcept -> const char*
{
    namespace shaders = liberafx::gpu::shaders;
    static const char* const sources[kLbKernelCount] = {
        shaders::kLbFluid3DClear, shaders::kLbFluid3DInitializeWater, shaders::kLbFluid3DAdvectVelocity, shaders::kLbFluid3DApplyForces,
        shaders::kLbFluid3DDivergence, shaders::kLbFluid3DJacobi, shaders::kLbFluid3DProjectVelocity, shaders::kLbFluid3DAdvectState,
        shaders::kLbFluid3DPublish, shaders::kLbFluid3DOutput, shaders::kLbFluid3DCollect, shaders::kLbFluid3DFieldGrid,
        shaders::kLbFluid3DFieldGridGpu, shaders::kLbFluid3DWaterSides, shaders::kLbFluid3DMoveWater, shaders::kLbFluid3DWaterNormal,
        shaders::kLbFluid3DSharpenWater};
    return kernel < kLbKernelCount ? sources[kernel] : "";
}

auto storage(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto image(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto constantBuffer(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto zeros(std::uint64_t bytes, PackedByteArray& out) -> bool
{
    if (bytes > std::numeric_limits<std::int32_t>::max() || out.resize(static_cast<std::int64_t>(bytes)) != OK) return false;
    out.fill(0);
    return true;
}

auto fail(String& target, const String& message, Result result = Result::NotReady) -> Result
{
    target = message;
    return result;
}

// Collect reads Published; its uniform set key is unused by the plan.
constexpr Fluid3DDispatch collectDispatch = {Fluid3DPass::Output, Fluid3DField::Published, Fluid3DField::None, Fluid3DField::None};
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
    for (auto kernel = 0u; kernel < kLbKernelCount; ++kernel)
        if (!sharedCompute(*device_, source(kernel), "LiberaFX Fluid 3D pass", shaders_[kernel], pipelines_[kernel], detail))
            return Result::NotReady;
    if (!sharedCompute(*device_, liberafx::gpu::shaders::kLbFluid3DVolumeTexture, "LiberaFX Fluid 3D volume texture copy",
            copyShader_, copyPipeline_, detail))
        return Result::NotReady;
    auto zero = PackedByteArray{};
    if (!zeros(32, zero)) return fail(detail, "Could not allocate Fluid 3D stand-ins", Result::InsufficientWork);
    dummy_ = device_->storage_buffer_create(32, zero);
    dummyCells_ = device_->storage_buffer_create(32, zero);
    dummyWorld_ = device_->storage_buffer_create(32, zero);
    if (!dummy_.is_valid() || !dummyCells_.is_valid() || !dummyWorld_.is_valid())
        return fail(detail, "Could not create Fluid 3D stand-in storage");
    return Result::Ok;
}

auto Bridge::allocate(const liberafx::gpu::Fluid3DSettings& settings, const liberafx::gpu::Fluid3DPlan& plan,
    const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& output,
    String& detail) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto resources = std::make_shared<Resources>();
    auto self = shared_from_this();
    enqueue([self, settings, plan, collect, events, resources, result, message]() {
        *result = self->allocateOnRenderThread(settings, plan, collect, events, *resources, *message);
    });
    sync();
    detail = *message;
    if (*result == Result::Ok) output = std::move(*resources);
    return *result;
}

auto Bridge::allocateOnRenderThread(const liberafx::gpu::Fluid3DSettings& settings, const liberafx::gpu::Fluid3DPlan& plan,
    const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& resources,
    String& detail) -> Result
{
    if (!device_) return fail(detail, "Godot Fluid 3D RenderingDevice is not initialized");
    resources.cells = liberafx::gpu::fluid3DCellCount(settings);
    // #123: the grid set comes from the pool (a reused one is cleared to zero like a new one).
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
    if (acquired == liberafx::gpu::FluidGridAcquire::Reused) clearOnRenderThread(resources);
    resources.gridKey = key;
    resources.pooled = true;
    const auto nodes = liberafx::gpu::makeFluid3DNodes(settings);
    auto nodeBytes = PackedByteArray{};
    nodeBytes.resize(static_cast<std::int64_t>(sizeof(nodes)));
    std::memcpy(nodeBytes.ptrw(), nodes.data(), sizeof(nodes));
    resources.nodes = device_->storage_buffer_create(static_cast<std::uint32_t>(sizeof(nodes)), nodeBytes);
    auto zero = PackedByteArray{};
    zeros(kLbUniformBytes, zero);
    resources.uniforms = device_->uniform_buffer_create(static_cast<std::uint32_t>(kLbUniformBytes), zero);
    if (!resources.nodes.is_valid() || !resources.uniforms.is_valid())
    {
        releaseOnRenderThread(resources);
        return fail(detail, "Could not allocate Fluid 3D node and constant buffers", Result::InsufficientWork);
    }
    // Pushing Fields (#191): no World Field buffer yet; the first frame with words makes one of that size.
    if (!collect.tags.empty())
    {
        const auto created = gpu_detail::createFieldReadback(*device_, collect, resources.readback, detail);
        if (created != Result::Ok) { releaseOnRenderThread(resources); return created; }
    }
    // fluid-3d.md §5.1: the volume textures the ray march samples, W x H x D rgba16f, filled by Copy.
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
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storage(0, resources.fields[static_cast<std::size_t>(Fluid3DField::Published)]));
        bindings.append(image(1, resources.volumeFields));
        bindings.append(image(2, resources.volumeHeat));
        resources.copySet = resources.volumeFields.is_valid() && resources.volumeHeat.is_valid()
            ? device_->uniform_set_create(bindings, copyShader_, 0) : RID{};
        if (!resources.copySet.is_valid())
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
    if (!createSurfaceEvents(*device_, settings, resources.fields[static_cast<std::size_t>(Fluid3DField::Published)], events,
            resources.surfaceEvents, detail))
    {
        releaseOnRenderThread(resources);
        return Result::InsufficientWork;
    }
    // Every set is made here: dispatches run on copies of Resources and only look sets up.
    const Fluid3DDispatch start = {Fluid3DPass::InitializeWater, Fluid3DField::None, Fluid3DField::None, Fluid3DField::State};
    if (!uniformSet(resources, start).is_valid() || (resources.readback && !uniformSet(resources, collectDispatch).is_valid()) ||
        !uniformSet(resources, liberafx::gpu::kLbFluid3DFieldGridDispatch).is_valid())
    {
        releaseOnRenderThread(resources);
        return fail(detail, "Godot could not create a Fluid 3D uniform set");
    }
    for (auto index = 0u; index < plan.count; ++index)
        if (!uniformSet(resources, plan.passes[index]).is_valid())
        {
            releaseOnRenderThread(resources);
            return fail(detail, "Godot could not create a Fluid 3D uniform set");
        }
    return Result::Ok;
}

auto Bridge::uniformSet(Resources& resources, const Fluid3DDispatch& dispatch) -> RID
{
    const auto key = std::make_tuple(static_cast<int>(dispatch.read0), static_cast<int>(dispatch.read1),
        static_cast<int>(dispatch.write0), static_cast<int>(dispatch.write1));
    if (const auto found = resources.sets.find(key); found != resources.sets.end()) return found->second;
    const auto set = createSet(resources, key);
    if (set.is_valid()) resources.sets.emplace(key, set);
    return set;
}

auto Bridge::createSet(const Resources& resources, const std::tuple<int, int, int, int>& key) -> RID
{
    const auto field = [&](int value) {
        return static_cast<Fluid3DField>(value) == Fluid3DField::None ? dummy_ : resources.fields[static_cast<std::size_t>(value)];
    };
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storage(0, field(std::get<0>(key))));
    bindings.append(storage(1, field(std::get<1>(key))));
    bindings.append(storage(2, field(std::get<2>(key))));
    bindings.append(storage(3, field(std::get<3>(key))));
    bindings.append(storage(4, resources.nodes));
    bindings.append(storage(5, resources.readback ? resources.readback->cells : dummyCells_));
    bindings.append(storage(6, resources.worldFields.is_valid() ? resources.worldFields : dummyWorld_));
    bindings.append(constantBuffer(7, resources.uniforms));
    // Every kernel declares the same resources, so one layout serves all pipelines.
    return device_->uniform_set_create(bindings, shaders_[0], 0);
}

auto Bridge::reserveWorldFields(Resources& resources, std::uint32_t words, String& detail) -> Result
{
    if (words <= resources.worldFieldCapacity) return Result::Ok;
    if (!Thread::is_main_thread()) return fail(detail, "Fluid 3D World Fields grow on the main thread", Result::InvalidArgument);
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto grown = std::make_shared<Resources>(resources);
    auto self = shared_from_this();
    enqueue([self, grown, words, result, message]() { *result = self->growWorldFieldsOnRenderThread(*grown, words, *message); });
    sync();
    detail = *message;
    if (*result == Result::Ok) resources = std::move(*grown);
    return *result;
}

auto Bridge::growWorldFieldsOnRenderThread(Resources& resources, std::uint32_t words, String& detail) -> Result
{
    if (!device_) return fail(detail, "Godot Fluid 3D RenderingDevice is not initialized");
    // Geometric growth from the first frame's exact size; a buffer is at most 4 GiB - 4 bytes.
    constexpr auto maximum = std::numeric_limits<std::uint32_t>::max() / 4u;
    if (words > maximum) return fail(detail, "The Fluid 3D World Fields exceed Godot's 4 GiB buffer limit", Result::InsufficientWork);
    const auto capacity = std::max(words, resources.worldFieldCapacity > maximum / 2u ? maximum : resources.worldFieldCapacity * 2u);
    auto zero = PackedByteArray{};
    const auto buffer = zeros(std::uint64_t{capacity} * 4u, zero) ? device_->storage_buffer_create(capacity * 4u, zero) : RID{};
    if (!buffer.is_valid()) return fail(detail, "Could not allocate the Fluid 3D World Field buffer", Result::InsufficientWork);
    // Every set binds the World Fields: build the replacements before letting go of the old ones.
    auto replaced = resources;
    replaced.worldFields = buffer;
    replaced.worldFieldCapacity = capacity;
    replaced.sets.clear();
    for (const auto& [key, prior] : resources.sets)
    {
        const auto set = createSet(replaced, key);
        if (!set.is_valid())
        {
            for (const auto& [unused, created] : replaced.sets) device_->free_rid(created);
            device_->free_rid(buffer);
            return fail(detail, "Godot could not rebind a Fluid 3D uniform set to the grown World Fields");
        }
        replaced.sets.emplace(key, set);
    }
    for (const auto& [key, prior] : resources.sets)
        if (prior.is_valid() && device_->uniform_set_is_valid(prior)) device_->free_rid(prior);
    if (resources.worldFields.is_valid()) device_->free_rid(resources.worldFields);
    resources = std::move(replaced);
    return Result::Ok;
}

void Bridge::dispatch(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings,
    const liberafx::gpu::Fluid3DPlan& plan, const liberafx::gpu::Fluid3DFrame& frame,
    PackedByteArray worldFields, std::array<float, 16> domainToEffect)
{
    auto self = shared_from_this();
    enqueue([self, resources, settings, plan, frame, worldFields, domainToEffect]() {
        self->dispatchOnRenderThread(resources, settings, plan, frame, worldFields, domainToEffect);
    });
}

void Bridge::dispatchOnRenderThread(Resources resources, const liberafx::gpu::Fluid3DSettings& settings,
    const liberafx::gpu::Fluid3DPlan& plan, const liberafx::gpu::Fluid3DFrame& frame,
    const PackedByteArray& worldFields, const std::array<float, 16>& domainToEffect)
{
    if (!device_ || !resources.uniforms.is_valid()) return;
    const auto uploadWords = static_cast<std::uint32_t>(worldFields.size() / 4);
    const auto worldWords = static_cast<std::uint32_t>(liberafx::world_field_pack::blockWords(
        reinterpret_cast<const std::uint32_t*>(worldFields.ptr()), uploadWords));
    // reserveWorldFields made the buffer large enough on the main thread; never drop words quietly.
    if (worldWords != 0 && (!resources.worldFields.is_valid() || worldWords > resources.worldFieldCapacity))
    {
        recordError("The Fluid 3D World Fields are larger than their buffer");
        return;
    }
    auto words = worldFields;
    if (worldWords != 0 && !gpu_detail::uploadWorldFieldWords(*device_, resources.worldFields, words, uploadWords, uploadWords,
            resources.frame, settings.inLoop != 0))
    {
        recordError("Could not upload the Fluid 3D World Fields");
        return;
    }
    // effectToDomain: the inverse of the affine domainToEffect (column-major).
    auto effectToDomain = std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    {
        const auto& m = domainToEffect;
        const auto a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
        const auto det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
        if (std::abs(det) > 1e-20f)
        {
            const float inv[9] = {(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
                (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
            for (auto row = 0; row < 3; ++row)
            {
                for (auto column = 0; column < 3; ++column) effectToDomain[column * 4 + row] = inv[row * 3 + column];
                effectToDomain[12 + row] = -(inv[row * 3] * m[12] + inv[row * 3 + 1] * m[13] + inv[row * 3 + 2] * m[14]);
            }
        }
    }
    const auto groups = [&](std::uint32_t n) { return (n + 3u) / 4u; };
    const auto upload = [&](float delta, bool collect = false) {
        auto constants = liberafx::gpu::makeFluid3DConstants(settings, delta, *resources.time);
        constants.domainToEffect = domainToEffect;
        constants.effectToDomain = effectToDomain;
        auto bytes = PackedByteArray{};
        bytes.resize(static_cast<std::int64_t>(kLbUniformBytes));
        bytes.fill(0);
        std::memcpy(bytes.ptrw(), &constants, sizeof(constants));
        // SlotCount, Cell, Threshold, WorldFieldWordCount.
        const std::uint32_t tail[4] = {collect ? gpu_detail::GpuFieldReadbackState::Slots : 0u, 0u, 0u, worldWords};
        std::memcpy(bytes.ptrw() + sizeof(constants), tail, sizeof(tail));
        const float scalars[2] = {collect ? resources.readback->cell : 1.0f, settings.publishThreshold};
        std::memcpy(bytes.ptrw() + sizeof(constants) + 4, scalars, sizeof(scalars));
        return device_->buffer_update(resources.uniforms, 0, static_cast<std::uint32_t>(kLbUniformBytes), bytes) == OK;
    };
    // Published -> the volume textures (fluid-3d.md §5.1), after the start passes and after every frame's steps.
    const auto copyVolume = [&]() {
        const auto list = device_->compute_list_begin();
        if (list < 0) { recordError("Godot could not begin the Fluid 3D volume texture copy"); return; }
        const std::uint32_t grid[4] = {settings.width, settings.height, settings.depth, 0u};
        auto push = PackedByteArray{};
        push.resize(sizeof(grid));
        std::memcpy(push.ptrw(), grid, sizeof(grid));
        device_->compute_list_bind_compute_pipeline(list, copyPipeline_);
        device_->compute_list_bind_uniform_set(list, resources.copySet, 0);
        device_->compute_list_set_push_constant(list, push, static_cast<std::uint32_t>(sizeof(grid)));
        device_->compute_list_dispatch(list, groups(settings.width), groups(settings.height), groups(settings.depth));
        device_->compute_list_end();
    };
    const auto run = [&](const Fluid3DDispatch* passes, std::uint32_t count, bool collect = false) {
        const auto list = device_->compute_list_begin();
        if (list < 0) { recordError("Godot could not begin a Fluid 3D compute list"); return false; }
        for (auto index = 0u; index < count; ++index)
        {
            const auto found = resources.sets.find(std::make_tuple(static_cast<int>(passes[index].read0),
                static_cast<int>(passes[index].read1), static_cast<int>(passes[index].write0), static_cast<int>(passes[index].write1)));
            if (found == resources.sets.end()) { device_->compute_list_end(); recordError("A Fluid 3D pass has no uniform set"); return false; }
            const auto set = found->second;
            device_->compute_list_bind_compute_pipeline(list,
                pipelines_[collect ? kLbCollectKernel : static_cast<std::size_t>(passes[index].pass)]);
            device_->compute_list_bind_uniform_set(list, set, 0);
            device_->compute_list_dispatch(list, groups(settings.width), groups(settings.height), groups(settings.depth));
            device_->compute_list_add_barrier(list);
        }
        device_->compute_list_end();
        return true;
    };
    if (frame.substeps == 0)
    {
        // Start: water fills its level, then Published holds the initial state.
        if (!upload(0)) { recordError("Could not upload the Fluid 3D constants"); return; }
        const Fluid3DDispatch start[2] = {
            {Fluid3DPass::InitializeWater, Fluid3DField::None, Fluid3DField::None, Fluid3DField::State},
            {Fluid3DPass::Output, Fluid3DField::Velocity, Fluid3DField::State, Fluid3DField::Published}};
        if (run(settings.model == 2 ? start : start + 1, settings.model == 2 ? 2u : 1u)) copyVolume();
        return;
    }
    if (resources.fluidField) gpu_detail::beginFluidGrid(*device_, *resources.fluidField);
    for (auto substep = 0u; substep < frame.substeps; ++substep)
    {
        if (!upload(frame.stepDelta)) { recordError("Could not upload the Fluid 3D constants"); return; }
        *resources.time += frame.stepDelta;
        if (!run(plan.passes.data(), plan.count)) return;
    }
    copyVolume();
    // Fluid Field (field-kinds.md §7.1): once per frame while a Field collects the tags, the coarse grid
    // into the Divergence scratch (rewritten by the next step's Divergence pass), then its download for the CPU.
    if (resources.fluidField && resources.fluidField->readers.load() != 0)
    {
        const auto& pass = liberafx::gpu::kLbFluid3DFieldGridDispatch; // FieldGridGpu has the same buffers
        const auto found = resources.sets.find(std::make_tuple(static_cast<int>(pass.read0), static_cast<int>(pass.read1),
            static_cast<int>(pass.write0), static_cast<int>(pass.write1)));
        const auto reduce = [&](Fluid3DPass kernel, const liberafx::gpu::FluidFieldGrid& grid) {
            const auto list = found != resources.sets.end() ? device_->compute_list_begin() : -1;
            if (list < 0) return false;
            device_->compute_list_bind_compute_pipeline(list, pipelines_[static_cast<std::size_t>(kernel)]);
            device_->compute_list_bind_uniform_set(list, found->second, 0);
            device_->compute_list_dispatch(list, groups(grid.dims[0]), groups(grid.dims[1]), groups(grid.dims[2]));
            device_->compute_list_end();
            return true;
        };
        gpu_detail::reduceFluidField(*device_, resources.fluidField, resources.fields[static_cast<std::size_t>(Fluid3DField::Divergence)],
            gpu_detail::rowMajor(domainToEffect), [&](const auto& grid) { return reduce(Fluid3DPass::FieldGrid, grid); },
            [&](const auto& grid) { return reduce(Fluid3DPass::FieldGridGpu, grid); });
    }
    // W6-3: once per frame while a Field collects the tags, dense cells into the table, then its download.
    if (!resources.readback) return;
    const auto slot = gpu_detail::beginFieldReadback(*resources.readback);
    if (slot < 0) return;
    const auto filled = device_->buffer_clear(resources.readback->cells, 0, gpu_detail::GpuFieldReadbackState::Words * 4) == OK &&
        upload(frame.stepDelta, true) && run(&collectDispatch, 1, true);
    if (!filled || !gpu_detail::queueFieldReadback(*device_, resources.readback, slot))
    {
        std::lock_guard<std::mutex> guard(resources.readback->lock);
        resources.readback->pending[slot] = false;
    }
}

void Bridge::clearOnRenderThread(const Resources& resources)
{
    for (auto index = 0; index < liberafx::gpu::kLbFluid3DFieldCount; ++index)
        device_->buffer_clear(resources.fields[index], 0,
            static_cast<std::uint32_t>(resources.cells * 16 * (index == static_cast<int>(Fluid3DField::Published) ? 2 : 1)));
}

void Bridge::restart(const Resources& resources)
{
    auto self = shared_from_this();
    enqueue([self, resources]() {
        if (!self->device_ || !resources.uniforms.is_valid()) return;
        self->clearOnRenderThread(resources);
        *resources.time = 0;
        if (resources.fluidField) gpu_detail::forgetFluidGrid(*self->device_, *resources.fluidField);
        if (resources.readback) gpu_detail::forgetFieldReadback(*resources.readback); // its points
    });
}

void Bridge::dispatchLight(const Resources& resources, const liberafx::gpu::Fluid3DLightPlan& plan)
{
    auto self = shared_from_this();
    enqueue([self, light = resources.light, plan]() {
        if (self->device_ && !dispatchLightGrid(*self->device_, light, plan)) self->recordError("Godot could not fill the light grid of a Fluid 3D");
    });
}

void Bridge::dispatchEvents(std::shared_ptr<SurfaceEvents> item, const liberafx::gpu::Fluid3DSettings& settings,
    const liberafx::gpu::Fluid3DEventConstants& constants)
{
    auto self = shared_from_this();
    enqueue([self, item, settings, constants]() {
        if (self->device_ && item->records.is_valid() && !dispatchSurfaceEvents(*self->device_, *item, settings, constants))
            self->recordError("Godot could not make the spray of a Fluid 3D");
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
    for (auto& [key, set] : resources.sets)
        if (set.is_valid() && device_->uniform_set_is_valid(set)) device_->free_rid(set);
    resources.sets.clear();
    gpu_detail::releaseFieldReadback(*device_, resources.readback);
    if (resources.copySet.is_valid() && device_->uniform_set_is_valid(resources.copySet)) device_->free_rid(resources.copySet);
    resources.copySet = RID{};
    releaseLightGrid(*device_, resources.light);
    releaseSurfaceEvents(*device_, resources.surfaceEvents);
    for (auto* rid : {&resources.nodes, &resources.uniforms, &resources.worldFields, &resources.volumeFields, &resources.volumeHeat})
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
        auto zero = PackedByteArray{};
        const auto rid = zeros(bytes, zero) ? device_->storage_buffer_create(static_cast<std::uint32_t>(bytes), zero) : RID{};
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
        for (auto& pipeline : self->pipelines_) pipeline = RID{};
        for (auto& shader : self->shaders_) shader = RID{};
        self->copyPipeline_ = self->copyShader_ = RID{};
        for (auto* rid : {&self->dummy_, &self->dummyCells_, &self->dummyWorld_})
            if (rid->is_valid()) { self->device_->free_rid(*rid); *rid = RID{}; }
    });
    sync();
}

} // namespace liberafx::godot_adapter::fluid3d
