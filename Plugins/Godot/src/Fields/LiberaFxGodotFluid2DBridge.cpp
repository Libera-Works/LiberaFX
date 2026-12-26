#include "LiberaFxGodotFluid2DBridge.h"
#include "../Gpu/LiberaFxGodotGpuDetail.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "../Gpu/LiberaFxGodotTestReadback.h"
#include "LiberaFluid2DShaderSource.h"

namespace {
// Output textures: sampled, written by compute, copied by GPU particle consumers (FlowMaps) and cleared on
// reuse from the fluid grid pool (#123).
const std::int64_t outputTextureUsage = godot::RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
    godot::RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | godot::RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
    godot::RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT;

// The Fluid2D shader SDK module emits one GLSL source per kernel, in Fluid2DPass order.
auto fluid2DComputeSource(liberafx::gpu::Fluid2DPass pass) noexcept -> const char*
{
    namespace shaders = liberafx::gpu::shaders;
    using liberafx::gpu::Fluid2DPass;
    switch (pass) {
    case Fluid2DPass::Clear: return shaders::kLbFluid2DClear;
    case Fluid2DPass::AdvectVelocity: return shaders::kLbFluid2DAdvectVelocity;
    case Fluid2DPass::ApplyForces: return shaders::kLbFluid2DApplyForces;
    case Fluid2DPass::Divergence: return shaders::kLbFluid2DDivergence;
    case Fluid2DPass::Jacobi: return shaders::kLbFluid2DJacobi;
    case Fluid2DPass::ProjectVelocity: return shaders::kLbFluid2DProjectVelocity;
    case Fluid2DPass::AdvectDye: return shaders::kLbFluid2DAdvectDye;
    case Fluid2DPass::Publish: return shaders::kLbFluid2DPublish;
    case Fluid2DPass::RenderDye: return shaders::kLbFluid2DRenderDye;
    case Fluid2DPass::InitializeWater: return shaders::kLbFluid2DInitializeWater;
    case Fluid2DPass::ShallowWater: return shaders::kLbFluid2DShallowWater;
    case Fluid2DPass::RenderFields: return shaders::kLbFluid2DRenderFields;
    case Fluid2DPass::RenderColor: return shaders::kLbFluid2DRenderColor;
    case Fluid2DPass::FieldGrid: return shaders::kLbFluid2DFieldGrid;
    case Fluid2DPass::FieldGridGpu: return shaders::kLbFluid2DFieldGridGpu;
    case Fluid2DPass::FlowMap: return shaders::kLbFluid2DFlowMap;
    case Fluid2DPass::MoveWater: return shaders::kLbFluid2DMoveWater;
    case Fluid2DPass::WaterNormal: return shaders::kLbFluid2DWaterNormal;
    case Fluid2DPass::SharpenWater: return shaders::kLbFluid2DSharpenWater;
    }
    return "";
}
}

namespace liberafx::godot_adapter {
namespace detail {

auto error(String& target, const String& message, Result result) -> Result
{
    target = message;
    return result;
}

auto passIndex(Fluid2DPass pass) -> std::size_t
{
    return static_cast<std::size_t>(pass);
}

auto fieldIndex(Fluid2DField field) -> int
{
    return static_cast<int>(field);
}

auto fieldRid(const std::array<RID, kLbFieldCount>& fields, Fluid2DField field, const RID& dummy) -> RID
{
    const auto index = fieldIndex(field);
    return index >= 0 && static_cast<std::size_t>(index) < fields.size()
        ? fields[static_cast<std::size_t>(index)] : dummy;
}

auto storageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto bufferUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto imageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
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

auto FluidRenderBridge::allocate(const Fluid2DSettings& settings, const Fluid2DPlan& plan,
    FluidResources& output, String& error, const RID& sourceMap) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto resources = std::make_shared<FluidResources>();
    resources->sourceMap = sourceMap;
    enqueue([this, settings, plan, resources, result, message]() {
        *result = allocateOnRenderThread(settings, plan, *resources, *message);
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
auto FluidRenderBridge::testRebuildUniformSets(FluidResources& resources, const Fluid2DPlan& plan,
    String& detail) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    enqueue([this, &resources, &plan, result, message]() {
        if (!device_) {
            *message = "Global Fluid2D RenderingDevice is unavailable";
            return;
        }
        auto replacement = std::vector<RID>{};
        replacement.reserve(plan.count);
        for (auto index = 0u; index < plan.count; ++index) {
            const auto& dispatch = plan.passes[index];
            const auto pass = passIndex(dispatch.pass);
            auto bindings = TypedArray<RDUniform>{};
            bindings.append(storageUniform(0, fieldRid(resources.fields, dispatch.read0, dummy_)));
            bindings.append(storageUniform(1, fieldRid(resources.fields, dispatch.read1, dummy_)));
            bindings.append(storageUniform(2, fieldRid(resources.fields, dispatch.write0, dummy_)));
            bindings.append(storageUniform(3, fieldRid(resources.fields, dispatch.write1, dummy_)));
            bindings.append(storageUniform(5, resources.worldFields.is_valid() ? resources.worldFields : dummy_));
        bindings.append(bufferUniform(kLbUniformBinding, resources.uniforms));
        bindings.append(gpu_runtime_detail::samplerUniform(kLbSourceMapBinding, sampler_, resources.sourceMap.is_valid() ? resources.sourceMap : dummyMap_));
            bindings.append(imageUniform(4, dispatch.pass == Fluid2DPass::RenderFields ? resources.fieldOutput : dispatch.pass == Fluid2DPass::RenderColor ? resources.colorOutput : resources.output));
            const auto set = device_->uniform_set_create(bindings, shaders_[pass], 0);
            if (!set.is_valid()) {
                for (const auto& created : replacement) {
                    device_->free_rid(created);
                }
                *message = "Could not rebuild Fluid2D test pressure iteration bindings";
                return;
            }
            replacement.push_back(set);
        }
        for (const auto& prior : resources.uniformSets) {
            if (prior.is_valid()) {
                device_->free_rid(prior);
            }
        }
        resources.uniformSets = std::move(replacement);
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
    for (auto pass = std::size_t{}; pass < kLbPassCount; ++pass) {
        // #311: shared by every fluid and freed by the cache only.
        if (!sharedCompute(*device_, fluid2DComputeSource(static_cast<Fluid2DPass>(pass)), "LiberaFX Fluid2D pass",
                shaders_[pass], pipelines_[pass], detail)) {
            releasePipelineResources();
            return Result::NotReady;
        }
    }
    auto zero = PackedByteArray{};
    if (zero.resize(16) != OK) {
        detail = "Could not allocate Fluid2D dummy storage";
        releasePipelineResources();
        return Result::InsufficientWork;
    }
    zero.fill(0);
    dummy_ = device_->storage_buffer_create(16, zero);
    auto sampler = Ref<RDSamplerState>{};
    sampler.instantiate();
    sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    sampler->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    sampler->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    sampler_ = device_->sampler_create(sampler);
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    auto texels = TypedArray<PackedByteArray>{};
    texels.append(zero);
    dummyMap_ = device_->texture_create(format, view, texels);
    if (!dummy_.is_valid() || !sampler_.is_valid() || !dummyMap_.is_valid()) {
        detail = "Could not create Fluid2D dummy storage";
        releasePipelineResources();
        return Result::NotReady;
    }
    return Result::Ok;
}

auto FluidRenderBridge::allocateOnRenderThread(const Fluid2DSettings& settings, const Fluid2DPlan& plan,
    FluidResources& resources, String& detail) -> Result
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
    // #123: the grid set (fields and the three outputs) comes from the pool; a reused one is cleared.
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
    if (acquired == liberafx::gpu::FluidGridAcquire::Reused) {
        clearOnRenderThread(resources, settings);
    }

    auto initialUniforms = PackedByteArray{};
    if (initialUniforms.resize(kLbUniformBytes) != OK) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate Fluid2D uniform data", Result::InsufficientWork);
    }
    const auto modelUniforms = liberafx::gpu::makeFluid2DUniforms(settings, 0);
    std::memcpy(initialUniforms.ptrw(), &modelUniforms, kLbUniformBytes);
    resources.uniforms = device_->uniform_buffer_create(kLbUniformBytes, initialUniforms);
    if (!resources.uniforms.is_valid()) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate Fluid2D uniform buffer", Result::NotReady);
    }
    // Pushing Fields (#191): no World Field buffer yet; the first frame with words makes one of that size.
    if (!createPassSets(resources, plan, resources.uniformSets, resources.fieldGridSet)) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not bind a Fluid2D pass to its native fields", Result::NotReady);
    }
    const auto filled = fillOnRenderThread(resources, settings, detail);
    if (filled != Result::Ok) {
        releaseOnRenderThread(resources);
    }
    return filled;
}

void FluidRenderBridge::clearOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings)
{
    const auto bytes = settings.width * settings.height * 16u; // allocate checked that it fits
    for (const auto& field : resources.fields) {
        device_->buffer_clear(field, 0, bytes);
    }
    for (const auto& texture : {resources.output, resources.fieldOutput, resources.colorOutput}) {
        device_->texture_clear(texture, Color(0, 0, 0, 0), 0, 1, 0, 1);
    }
}

void FluidRenderBridge::restartOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings)
{
    if (!device_ || !resources.uniforms.is_valid()) {
        return;
    }
    clearOnRenderThread(resources, settings);
    *resources.simulationTime = 0;
    *resources.served = 0;
    if (resources.fluidField) gpu_detail::forgetFluidGrid(*device_, *resources.fluidField);
    auto uniforms = PackedByteArray{};
    if (uniforms.resize(kLbUniformBytes) != OK) {
        recordError("Could not stage Fluid2D uniforms");
        return;
    }
    const auto values = liberafx::gpu::makeFluid2DUniforms(settings, 0);
    std::memcpy(uniforms.ptrw(), &values, kLbUniformBytes);
    auto detail = String{};
    if (device_->buffer_update(resources.uniforms, 0, kLbUniformBytes, uniforms) != OK) {
        recordError("Could not upload Fluid2D uniforms");
    } else if (fillOnRenderThread(resources, settings, detail) != Result::Ok) {
        recordError(detail);
    }
}

auto FluidRenderBridge::fillOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings, String& detail) -> Result
{
    if (settings.model == 1 || settings.model == 2)
    {
        const auto initialize = passIndex(Fluid2DPass::InitializeWater);
        const auto render = passIndex(Fluid2DPass::RenderDye);
        const auto renderFields = passIndex(Fluid2DPass::RenderFields);
        const auto renderColor = passIndex(Fluid2DPass::RenderColor);
        auto initializationSets = std::array<RID, 4>{};
        for (auto index = 0u; index < 4; ++index)
        {
            auto bindings = TypedArray<RDUniform>{};
            bindings.append(storageUniform(0, index == 1 || index == 3 ? resources.fields[2] : index == 2 ? resources.fields[0] : dummy_));
            bindings.append(storageUniform(1, index == 2 ? resources.fields[2] : dummy_));
            bindings.append(storageUniform(2, index == 0 ? resources.fields[2] : dummy_));
            bindings.append(storageUniform(3, dummy_));
            bindings.append(storageUniform(5, resources.worldFields.is_valid() ? resources.worldFields : dummy_));
        bindings.append(bufferUniform(kLbUniformBinding, resources.uniforms));
        bindings.append(gpu_runtime_detail::samplerUniform(kLbSourceMapBinding, sampler_, resources.sourceMap.is_valid() ? resources.sourceMap : dummyMap_));
            bindings.append(imageUniform(4, index == 2 ? resources.fieldOutput : index == 3 ? resources.colorOutput : resources.output));
            initializationSets[index] = device_->uniform_set_create(bindings, shaders_[index == 0 ? initialize : index == 1 ? render : index == 2 ? renderFields : renderColor], 0);
            if (!initializationSets[index].is_valid())
            {
                for (const auto& set : initializationSets)
                {
                    if (set.is_valid()) device_->free_rid(set);
                }
                return error(detail, "Could not initialize native water storage", Result::NotReady);
            }
        }
        const auto list = device_->compute_list_begin();
        for (auto index = 0u; index < 4; ++index)
        {
            device_->compute_list_bind_compute_pipeline(list, pipelines_[index == 0 ? initialize : index == 1 ? render : index == 2 ? renderFields : renderColor]);
            device_->compute_list_bind_uniform_set(list, initializationSets[index], 0);
            device_->compute_list_dispatch(list, (settings.width + 7) / 8, (settings.height + 7) / 8, 1);
            device_->compute_list_add_barrier(list);
        }
        device_->compute_list_end();
        for (const auto& set : initializationSets)
        {
            device_->free_rid(set);
        }
    }
    return Result::Ok;
}

auto FluidRenderBridge::createPassSets(const FluidResources& resources, const Fluid2DPlan& plan, std::vector<RID>& sets,
    RID& fieldGridSet) -> bool
{
    const auto bind = [&](const Fluid2DDispatch& dispatch, const RID& image, std::size_t pass) {
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, fieldRid(resources.fields, dispatch.read0, dummy_)));
        bindings.append(storageUniform(1, fieldRid(resources.fields, dispatch.read1, dummy_)));
        bindings.append(storageUniform(2, fieldRid(resources.fields, dispatch.write0, dummy_)));
        bindings.append(storageUniform(3, fieldRid(resources.fields, dispatch.write1, dummy_)));
        bindings.append(storageUniform(5, resources.worldFields.is_valid() ? resources.worldFields : dummy_));
        bindings.append(bufferUniform(kLbUniformBinding, resources.uniforms));
        bindings.append(gpu_runtime_detail::samplerUniform(kLbSourceMapBinding, sampler_, resources.sourceMap.is_valid() ? resources.sourceMap : dummyMap_));
        bindings.append(imageUniform(4, image));
        return device_->uniform_set_create(bindings, shaders_[pass], 0);
    };
    const auto discard = [&]() {
        for (const auto& set : sets) {
            if (set.is_valid()) device_->free_rid(set);
        }
        sets.clear();
        if (fieldGridSet.is_valid()) device_->free_rid(fieldGridSet);
        fieldGridSet = RID{};
        return false;
    };
    sets.clear();
    sets.reserve(plan.count);
    for (auto index = 0u; index < plan.count; ++index) {
        const auto& dispatch = plan.passes[index];
        const auto set = bind(dispatch, dispatch.pass == Fluid2DPass::RenderFields ? resources.fieldOutput
            : dispatch.pass == Fluid2DPass::RenderColor ? resources.colorOutput : resources.output, passIndex(dispatch.pass));
        if (!set.is_valid()) return discard();
        sets.push_back(set);
    }
    // Fluid Field: velocity and dye in, the coarse grid out into the Divergence scratch.
    fieldGridSet = bind(liberafx::gpu::kLbFluid2DFieldGridDispatch, resources.output, passIndex(Fluid2DPass::FieldGrid));
    return fieldGridSet.is_valid() || discard();
}

auto FluidRenderBridge::reserveWorldFields(FluidResources& resources, const Fluid2DPlan& plan, std::uint32_t words,
    String& detail) -> Result
{
    if (words <= resources.worldFieldCapacity) {
        return Result::Ok;
    }
    if (!Thread::is_main_thread()) {
        return error(detail, "Fluid2D World Fields grow on the main thread", Result::InvalidArgument);
    }
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto grown = std::make_shared<FluidResources>(resources);
    enqueue([this, grown, plan, words, result, message]() {
        *result = growWorldFieldsOnRenderThread(*grown, plan, words, *message);
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    } else {
        return error(detail, "Godot RenderingServer is unavailable for the Fluid2D World Fields");
    }
    detail = *message;
    if (*result == Result::Ok) {
        resources = std::move(*grown);
    }
    return *result;
}

auto FluidRenderBridge::growWorldFieldsOnRenderThread(FluidResources& resources, const Fluid2DPlan& plan,
    std::uint32_t words, String& detail) -> Result
{
    if (!device_) {
        return error(detail, "Godot Fluid2D RenderingDevice is not initialized");
    }
    // Geometric growth from the first frame's exact size; a buffer is at most 4 GiB - 4 bytes.
    constexpr auto maximum = std::numeric_limits<std::uint32_t>::max() / 4u;
    if (words > maximum) {
        return error(detail, "The Fluid2D World Fields exceed Godot's 4 GiB buffer limit", Result::InsufficientWork);
    }
    const auto capacity = std::max(words, resources.worldFieldCapacity > maximum / 2u ? maximum : resources.worldFieldCapacity * 2u);
    const auto buffer = device_->storage_buffer_create(capacity * 4u);
    if (!buffer.is_valid()) {
        return error(detail, "Could not allocate the Fluid2D World Field buffer", Result::InsufficientWork);
    }
    // Every pass set binds the World Fields: build the replacements before letting go of the old ones.
    auto replaced = resources;
    replaced.worldFields = buffer;
    replaced.worldFieldCapacity = capacity;
    if (!createPassSets(replaced, plan, replaced.uniformSets, replaced.fieldGridSet)) {
        device_->free_rid(buffer);
        return error(detail, "Could not rebind the Fluid2D passes to the grown World Fields");
    }
    for (const auto& set : resources.uniformSets) {
        if (set.is_valid() && device_->uniform_set_is_valid(set)) device_->free_rid(set);
    }
    if (resources.fieldGridSet.is_valid() && device_->uniform_set_is_valid(resources.fieldGridSet)) {
        device_->free_rid(resources.fieldGridSet);
    }
    if (resources.worldFields.is_valid()) {
        device_->free_rid(resources.worldFields);
    }
    resources = std::move(replaced);
    return Result::Ok;
}

void FluidRenderBridge::dispatchOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings,
    const Fluid2DPlan& plan, const Fluid2DFrame& frame, const PackedByteArray& worldFields,
    const std::array<double, 16>& domainToEffect)
{
    if (!device_ || frame.substeps == 0) {
        return;
    }
    // A Flow Map stands still: it is made once for each of its readers.
    const auto readers = resources.fluidField ? resources.fluidField->readers.load() : 0u;
    liberafx::gpu::updateFluidServed(readers, resources.fluidField && resources.fluidField->lost.exchange(false), *resources.served);
    if (liberafx::gpu::fluid2DStandsStill(settings, readers, *resources.served)) return;
    const auto uploadWords = static_cast<std::uint32_t>(worldFields.size() / 4);
    const auto worldWords = static_cast<std::uint32_t>(liberafx::world_field_pack::blockWords(
        reinterpret_cast<const std::uint32_t*>(worldFields.ptr()), uploadWords));
    // reserveWorldFields made the buffer large enough on the main thread; never drop words quietly.
    if (worldWords != 0 && (!resources.worldFields.is_valid() || worldWords > resources.worldFieldCapacity)) {
        recordError("The Fluid2D World Fields are larger than their buffer");
        return;
    }
    auto words = worldFields;
    if (worldWords != 0 && !gpu_detail::uploadWorldFieldWords(*device_, resources.worldFields, words, uploadWords, uploadWords,
            resources.frame, settings.inLoop != 0)) {
        recordError("Could not upload the Fluid2D World Fields");
        return;
    }
    if (resources.fluidField) gpu_detail::beginFluidGrid(*device_, *resources.fluidField);
    double placement[16];
    std::copy(domainToEffect.begin(), domainToEffect.end(), placement);
    for (auto substep = 0u; substep < frame.substeps; ++substep) {
        auto uniforms = liberafx::gpu::makeFluid2DUniforms(settings, frame.stepDelta, *resources.simulationTime);
        uniforms.worldFieldWordCount = worldWords;
        liberafx::gpu::setFluid2DDomainToEffect(uniforms, placement);
        *resources.simulationTime += frame.stepDelta;
        auto bytes = PackedByteArray{};
        if (bytes.resize(kLbUniformBytes) != OK) {
            recordError("Could not stage Fluid2D step uniforms");
            return;
        }
        std::memcpy(bytes.ptrw(), &uniforms, kLbUniformBytes);
        if (device_->buffer_update(resources.uniforms, 0, kLbUniformBytes, bytes) != OK) {
            recordError("Could not upload Fluid2D step uniforms");
            return;
        }
        const auto list = device_->compute_list_begin();
        if (list < 0) {
            recordError("Godot could not begin a Fluid2D compute list");
            return;
        }
        for (auto index = 0u; index < plan.count; ++index) {
            const auto pass = passIndex(plan.passes[index].pass);
            device_->compute_list_bind_compute_pipeline(list, pipelines_[pass]);
            device_->compute_list_bind_uniform_set(list, resources.uniformSets[index], 0);
            device_->compute_list_dispatch(list, (settings.width + 7) / 8,
                (settings.height + 7) / 8, 1);
            device_->compute_list_add_barrier(list);
        }
        device_->compute_list_end();
    }
    // Fluid Field (field-kinds.md §7.1): once per frame while a Field collects the tags, the coarse grid
    // into the Divergence scratch (rewritten by the next step's Divergence pass), then its download for the CPU.
    if (!resources.fluidField || resources.fluidField->readers.load() == 0) return;
    const auto reduce = [&](Fluid2DPass pass, const liberafx::gpu::FluidFieldGrid& grid) {
        const auto list = resources.fieldGridSet.is_valid() ? device_->compute_list_begin() : -1;
        if (list < 0) return false;
        device_->compute_list_bind_compute_pipeline(list, pipelines_[passIndex(pass)]);
        device_->compute_list_bind_uniform_set(list, resources.fieldGridSet, 0);
        device_->compute_list_dispatch(list, (grid.dims[0] + 7) / 8, (grid.dims[1] + 7) / 8, 1);
        device_->compute_list_end();
        return true;
    };
    *resources.served |= gpu_detail::reduceFluidField(*device_, resources.fluidField, resources.fields[static_cast<std::size_t>(Fluid2DField::Divergence)],
        gpu_detail::rowMajor(domainToEffect), [&](const auto& grid) { return reduce(Fluid2DPass::FieldGrid, grid); },
        [&](const auto& grid) { return reduce(Fluid2DPass::FieldGridGpu, grid); });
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
    for (const auto& uniformSet : resources.uniformSets) {
        if (uniformSet.is_valid()) {
            device_->free_rid(uniformSet);
        }
    }
    resources.uniformSets.clear();
    if (resources.fieldGridSet.is_valid() && device_->uniform_set_is_valid(resources.fieldGridSet)) {
        device_->free_rid(resources.fieldGridSet);
    }
    resources.fieldGridSet = RID{};
    if (resources.colorOutput.is_valid())
    {
        device_->free_rid(resources.colorOutput); resources.colorOutput = RID{};
    }
    if (resources.fieldOutput.is_valid())
    {
        device_->free_rid(resources.fieldOutput);
        resources.fieldOutput = RID{};
    }
    if (resources.uniforms.is_valid()) {
        device_->free_rid(resources.uniforms);
        resources.uniforms = RID{};
    }
    resources.sourceMap = RID{}; // releaseMaps
    if (resources.worldFields.is_valid()) {
        device_->free_rid(resources.worldFields);
        resources.worldFields = RID{};
        resources.worldFieldCapacity = 0;
    }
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
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(cells * 16)) != OK) {
        return false;
    }
    zero.fill(0);
    for (auto index = std::size_t{}; index < kLbFieldCount; ++index) {
        const auto field = device_->storage_buffer_create(static_cast<std::uint32_t>(cells * 16), zero);
        if (!field.is_valid()) {
            return discard();
        }
        grid.buffers.push_back(field);
    }
    // Dye (RGBA16F), fields (RGBA32F) and straight colour (RGBA16F), created zeroed.
    const RenderingDevice::DataFormat formats[3] = {RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT,
        RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT};
    const std::uint64_t texelBytes[3] = {8, 16, 8};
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
        auto image = PackedByteArray{};
        if (image.resize(static_cast<std::int64_t>(cells * texelBytes[index])) != OK) {
            return discard();
        }
        image.fill(0);
        auto data = TypedArray<PackedByteArray>{};
        data.append(image);
        const auto texture = device_->texture_create(format, view, data);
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
    for (auto index = std::size_t{}; index < kLbPassCount; ++index) {
        pipelines_[index] = RID{};
        shaders_[index] = RID{};
    }
    if (dummy_.is_valid()) {
        device_->free_rid(dummy_);
        dummy_ = RID{};
    }
    if (dummyMap_.is_valid()) {
        device_->free_rid(dummyMap_);
        dummyMap_ = RID{};
    }
    if (sampler_.is_valid()) {
        device_->free_rid(sampler_);
        sampler_ = RID{};
    }
}

} // namespace detail
} // namespace liberafx::godot_adapter
