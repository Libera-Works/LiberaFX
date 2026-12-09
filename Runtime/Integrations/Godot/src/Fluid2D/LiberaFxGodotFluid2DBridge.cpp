#include "LiberaFxGodotFluid2DBridge.h"
#include "LiberaFluid2DShaderSource.h"

namespace {
// The Fluid2D shader SDK module emits one GLSL source per kernel, in Fluid2DPass order.
auto fluid2DComputeSource(liberafx::gpu::Fluid2DPass pass) noexcept -> const char*
{
    namespace shaders = liberafx::gpu::shaders;
    using liberafx::gpu::Fluid2DPass;
    switch (pass) {
    case Fluid2DPass::Clear: return shaders::fluid2DClear;
    case Fluid2DPass::AdvectVelocity: return shaders::fluid2DAdvectVelocity;
    case Fluid2DPass::ApplyForces: return shaders::fluid2DApplyForces;
    case Fluid2DPass::Divergence: return shaders::fluid2DDivergence;
    case Fluid2DPass::Jacobi: return shaders::fluid2DJacobi;
    case Fluid2DPass::ProjectVelocity: return shaders::fluid2DProjectVelocity;
    case Fluid2DPass::AdvectDye: return shaders::fluid2DAdvectDye;
    case Fluid2DPass::Publish: return shaders::fluid2DPublish;
    case Fluid2DPass::RenderDye: return shaders::fluid2DRenderDye;
    case Fluid2DPass::InitializeWater: return shaders::fluid2DInitializeWater;
    case Fluid2DPass::ShallowWater: return shaders::fluid2DShallowWater;
    case Fluid2DPass::RenderFields: return shaders::fluid2DRenderFields;
    case Fluid2DPass::RenderColor: return shaders::fluid2DRenderColor;
    case Fluid2DPass::FieldGrid: return shaders::fluid2DFieldGrid;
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

auto fieldRid(const std::array<RID, fieldCount>& fields, Fluid2DField field, const RID& dummy) -> RID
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
    FluidResources& output, String& error) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto resources = std::make_shared<FluidResources>();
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

#if defined(LIBERAFX_GODOT_TEST_HOOKS)
auto FluidRenderBridge::testReadFields(const FluidResources& resources, std::uint64_t fieldBytes,
    std::array<PackedByteArray, fieldCount>& output, String& detail) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto fields = std::make_shared<std::array<PackedByteArray, fieldCount>>();
    enqueue([this, resources, fieldBytes, result, message, fields]() {
        if (!device_) {
            *message = "Global Fluid2D RenderingDevice is unavailable for test readback";
            return;
        }
        for (auto index = std::size_t{}; index < fieldCount; ++index) {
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
        bindings.append(bufferUniform(6, resources.uniforms));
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
        for (auto index = std::size_t{}; index < passCount; ++index) {
            if (pipelines_[index].is_valid()) {
                device_->free_rid(pipelines_[index]);
                pipelines_[index] = RID{};
            }
            if (shaders_[index].is_valid()) {
                device_->free_rid(shaders_[index]);
                shaders_[index] = RID{};
            }
        }
        if (dummy_.is_valid()) {
            device_->free_rid(dummy_);
            dummy_ = RID{};
        }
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
    for (auto pass = std::size_t{}; pass < passCount; ++pass) {
        auto source = Ref<RDShaderSource>{};
        source.instantiate();
        source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,
            String::utf8(fluid2DComputeSource(static_cast<Fluid2DPass>(pass))));
        const auto spirv = device_->shader_compile_spirv_from_source(source);
        if (spirv.is_null()) {
            detail = "Godot could not compile the trusted Fluid2D compute shader";
            releasePipelineResources();
            return Result::NotReady;
        }
        const auto compileError = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
        if (!compileError.is_empty()) {
            detail = "Fluid2D compute shader: " + compileError;
            releasePipelineResources();
            return Result::NotReady;
        }
        shaders_[pass] = device_->shader_create_from_spirv(spirv, "LiberaFX Fluid2D pass");
        if (!shaders_[pass].is_valid()) {
            detail = "Godot could not create a Fluid2D compute shader";
            releasePipelineResources();
            return Result::NotReady;
        }
        pipelines_[pass] = device_->compute_pipeline_create(shaders_[pass]);
        if (!pipelines_[pass].is_valid()) {
            detail = "Godot could not create a Fluid2D compute pipeline";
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
    if (!dummy_.is_valid()) {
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
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(fieldBytes)) != OK) {
        return error(detail, "Could not allocate zeroed Fluid2D field data", Result::InsufficientWork);
    }
    zero.fill(0);
    for (auto& field : resources.fields) {
        field = device_->storage_buffer_create(static_cast<std::uint32_t>(fieldBytes), zero);
        if (!field.is_valid()) {
            releaseOnRenderThread(resources);
            return error(detail, "Could not allocate a Fluid2D field buffer",
                Result::InsufficientWork);
        }
    }

    // Copy-from: GPU particle consumers freeze their Field inputs (FlowMaps) by copying them.
    const auto textureUsage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
        RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT;
    if (!device_->texture_is_format_supported_for_usage(
            RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT, textureUsage)) {
        releaseOnRenderThread(resources);
        return error(detail, "Godot's RenderingDevice cannot sample and store RGBA16F Fluid2D output",
            Result::UnsupportedBinary);
    }
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
    format->set_width(settings.width);
    format->set_height(settings.height);
    format->set_depth(1);
    format->set_array_layers(1);
    format->set_mipmaps(1);
    format->set_samples(RenderingDevice::TEXTURE_SAMPLES_1);
    format->set_usage_bits(textureUsage);
    auto initialImage = PackedByteArray{};
    const auto imageBytes = cells * 8;
    if (initialImage.resize(static_cast<std::int64_t>(imageBytes)) != OK) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate Fluid2D output texture data",
            Result::InsufficientWork);
    }
    initialImage.fill(0);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    auto textureData = TypedArray<PackedByteArray>{};
    textureData.append(initialImage);
    resources.output = device_->texture_create(format, view, textureData);
    if (!resources.output.is_valid()) {
        releaseOnRenderThread(resources);
        return error(detail, "Godot could not create a sampleable RGBA16F Fluid2D output texture "
            "with storage usage", Result::UnsupportedBinary);
    }
    if (!device_->texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, textureUsage))
    {
        releaseOnRenderThread(resources);
        return error(detail, "Sampled RGBA32Float fluid fields are unsupported", Result::UnsupportedBinary);
    }
    format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    if (initialImage.resize(static_cast<std::int64_t>(cells * 16)) != OK)
    {
        releaseOnRenderThread(resources);
        return error(detail, "Could not stage fluid field output", Result::InsufficientWork);
    }
    initialImage.fill(0);
    textureData.clear(); textureData.append(initialImage);
    resources.fieldOutput = device_->texture_create(format, view, textureData);
    if (!resources.fieldOutput.is_valid())
    {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate fluid field output", Result::NotReady);
    }
    format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
    initialImage.resize(static_cast<std::int64_t>(cells * 8)); initialImage.fill(0);
    textureData.clear(); textureData.append(initialImage);
    resources.colorOutput = device_->texture_create(format, view, textureData);
    if (!resources.colorOutput.is_valid())
    {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate straight-alpha fluid color", Result::NotReady);
    }

    auto initialUniforms = PackedByteArray{};
    if (initialUniforms.resize(uniformBytes) != OK) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate Fluid2D uniform data", Result::InsufficientWork);
    }
    const auto modelUniforms = liberafx::gpu::makeFluid2DUniforms(settings, 0);
    std::memcpy(initialUniforms.ptrw(), &modelUniforms, uniformBytes);
    resources.uniforms = device_->uniform_buffer_create(uniformBytes, initialUniforms);
    if (!resources.uniforms.is_valid()) {
        releaseOnRenderThread(resources);
        return error(detail, "Could not allocate Fluid2D uniform buffer", Result::NotReady);
    }
    if (settings.worldForceCount != 0)
    {
        // Fixed capacity: uniform sets stay valid. A larger World Field frame pushes nothing (see dispatch).
        resources.worldFieldCapacity = 1u << 20;
        resources.worldFields = device_->storage_buffer_create(resources.worldFieldCapacity * 4u);
        if (!resources.worldFields.is_valid()) {
            releaseOnRenderThread(resources);
            return error(detail, "Could not allocate the Fluid2D World Field buffer", Result::NotReady);
        }
    }
    resources.uniformSets.reserve(plan.count);
    for (auto index = 0u; index < plan.count; ++index) {
        const auto& dispatch = plan.passes[index];
        const auto pass = passIndex(dispatch.pass);
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, fieldRid(resources.fields, dispatch.read0, dummy_)));
        bindings.append(storageUniform(1, fieldRid(resources.fields, dispatch.read1, dummy_)));
        bindings.append(storageUniform(2, fieldRid(resources.fields, dispatch.write0, dummy_)));
        bindings.append(storageUniform(3, fieldRid(resources.fields, dispatch.write1, dummy_)));
        bindings.append(storageUniform(5, resources.worldFields.is_valid() ? resources.worldFields : dummy_));
        bindings.append(bufferUniform(6, resources.uniforms));
        bindings.append(imageUniform(4, dispatch.pass == Fluid2DPass::RenderFields ? resources.fieldOutput : dispatch.pass == Fluid2DPass::RenderColor ? resources.colorOutput : resources.output));
        const auto set = device_->uniform_set_create(bindings, shaders_[pass], 0);
        if (!set.is_valid()) {
            releaseOnRenderThread(resources);
            return error(detail, "Could not bind a Fluid2D pass to its native fields",
                Result::NotReady);
        }
        resources.uniformSets.push_back(set);
    }
    {
        // Fluid Field: velocity and dye in, the coarse grid out into the Divergence scratch.
        const auto& dispatch = liberafx::gpu::fluid2DFieldGridDispatch;
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, fieldRid(resources.fields, dispatch.read0, dummy_)));
        bindings.append(storageUniform(1, fieldRid(resources.fields, dispatch.read1, dummy_)));
        bindings.append(storageUniform(2, fieldRid(resources.fields, dispatch.write0, dummy_)));
        bindings.append(storageUniform(3, fieldRid(resources.fields, dispatch.write1, dummy_)));
        bindings.append(storageUniform(5, resources.worldFields.is_valid() ? resources.worldFields : dummy_));
        bindings.append(bufferUniform(6, resources.uniforms));
        bindings.append(imageUniform(4, resources.output));
        resources.fieldGridSet = device_->uniform_set_create(bindings, shaders_[passIndex(Fluid2DPass::FieldGrid)], 0);
        if (!resources.fieldGridSet.is_valid()) {
            releaseOnRenderThread(resources);
            return error(detail, "Could not bind the Fluid2D Field grid pass", Result::NotReady);
        }
    }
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
        bindings.append(bufferUniform(6, resources.uniforms));
            bindings.append(imageUniform(4, index == 2 ? resources.fieldOutput : index == 3 ? resources.colorOutput : resources.output));
            initializationSets[index] = device_->uniform_set_create(bindings, shaders_[index == 0 ? initialize : index == 1 ? render : index == 2 ? renderFields : renderColor], 0);
            if (!initializationSets[index].is_valid())
            {
                for (const auto& set : initializationSets)
                {
                    if (set.is_valid()) device_->free_rid(set);
                }
                releaseOnRenderThread(resources);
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

void FluidRenderBridge::dispatchOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings,
    const Fluid2DPlan& plan, const Fluid2DFrame& frame, const PackedByteArray& worldFields,
    const std::array<double, 16>& domainToEffect)
{
    if (!device_ || frame.substeps == 0) {
        return;
    }
    auto worldWords = static_cast<std::uint32_t>(worldFields.size() / 4);
    if (!resources.worldFields.is_valid() || worldWords > resources.worldFieldCapacity) worldWords = 0;
    if (worldWords != 0 && device_->buffer_update(resources.worldFields, 0, worldWords * 4u, worldFields) != OK) {
        recordError("Could not upload the Fluid2D World Fields");
        return;
    }
    double placement[16];
    std::copy(domainToEffect.begin(), domainToEffect.end(), placement);
    for (auto substep = 0u; substep < frame.substeps; ++substep) {
        auto uniforms = liberafx::gpu::makeFluid2DUniforms(settings, frame.stepDelta, *resources.simulationTime);
        uniforms.worldFieldWordCount = worldWords;
        liberafx::gpu::setFluid2DDomainToEffect(uniforms, placement);
        *resources.simulationTime += frame.stepDelta;
        auto bytes = PackedByteArray{};
        if (bytes.resize(uniformBytes) != OK) {
            recordError("Could not stage Fluid2D step uniforms");
            return;
        }
        std::memcpy(bytes.ptrw(), &uniforms, uniformBytes);
        if (device_->buffer_update(resources.uniforms, 0, uniformBytes, bytes) != OK) {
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
    // into the Divergence scratch (rewritten by the next step's Divergence pass), then its download.
    if (!resources.fluidField) return;
    const auto slot = gpu_detail::beginFluidFieldReadback(*resources.fluidField, gpu_detail::rowMajor(domainToEffect));
    if (slot < 0) return;
    const auto& grid = resources.fluidField->config.grid;
    const auto list = resources.fieldGridSet.is_valid() ? device_->compute_list_begin() : -1;
    if (list < 0) {
        gpu_detail::abandonFluidFieldReadback(*resources.fluidField, slot);
        return;
    }
    device_->compute_list_bind_compute_pipeline(list, pipelines_[passIndex(Fluid2DPass::FieldGrid)]);
    device_->compute_list_bind_uniform_set(list, resources.fieldGridSet, 0);
    device_->compute_list_dispatch(list, (grid.dims[0] + 7) / 8, (grid.dims[1] + 7) / 8, 1);
    device_->compute_list_end();
    gpu_detail::queueFluidFieldReadback(*device_, resources.fluidField,
        resources.fields[static_cast<std::size_t>(Fluid2DField::Divergence)], slot);
}

void FluidRenderBridge::releaseOnRenderThread(FluidResources& resources)
{
    if (!device_) {
        resources = FluidResources{};
        return;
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

void FluidRenderBridge::releasePipelineResources()
{
    if (!device_) {
        return;
    }
    for (auto index = std::size_t{}; index < passCount; ++index) {
        if (pipelines_[index].is_valid()) {
            device_->free_rid(pipelines_[index]);
            pipelines_[index] = RID{};
        }
        if (shaders_[index].is_valid()) {
            device_->free_rid(shaders_[index]);
            shaders_[index] = RID{};
        }
    }
    if (dummy_.is_valid()) {
        device_->free_rid(dummy_);
        dummy_ = RID{};
    }
}

} // namespace detail
} // namespace liberafx::godot_adapter
