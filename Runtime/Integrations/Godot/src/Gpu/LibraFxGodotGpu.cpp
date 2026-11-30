#include "LibraFxGodotGpuInternal.h"
#include "LibraFxGodotGpu.h"
#include "LibraFxParticleSprite.h"
#include "LibraFxGodotProcedural.h"
#include "LibraProceduralMaterialShader.h"
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include "LibraFxGodotCoordinates.h"
#include "LibraFxGodotFluid2D.h"
#include "LibraFxGodotRenderTaskQueue.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rd_pipeline_specialization_constant.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace liberafx::godot_adapter {
namespace gpu_runtime_detail {

using namespace godot;
using namespace gpu_detail;
using liberafx::gpu::Fluid2DSettings;

static_assert(sizeof(float) == sizeof(std::uint32_t) && std::numeric_limits<float>::is_iec559);
constexpr auto computeSource =
#include "Shaders/LgpkCompute.glsl.inc"
;
constexpr auto billboardSource =
#include "Shaders/LgpkBillboard.gdshader.inc"
;
constexpr auto particleSpriteSource =
#include "Shaders/ParticleSprite.gdshader.inc"
    ;
constexpr auto publishSource =
#include "Shaders/LgpkPublish.glsl.inc"
;
constexpr auto particleCustomSource =
#include "Shaders/LgpkParticleCustom.gdshader.inc"
;


auto storageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto uploadFlowMaps(RenderingDevice& device, Emitter& emitter, const RID& empty,
    std::vector<RID>& owned, std::uint32_t& bytesUsed, String& error) -> Result
{
    emitter.flowStorage = empty;
    if (std::none_of(emitter.flowTextures.begin(), emitter.flowTextures.end(),
        [](const auto& texture) { return texture.is_valid(); }) && emitter.generatedFieldCount == 0) {
        return Result::Ok;
    }
    if (bytesUsed > maxFlowBytes - flowHeaderBytes) {
        return fail(error, "Godot GPU FlowMap storage budget exceeded", Result::InsufficientWork);
    }
    auto packed = PackedByteArray{};
    if (packed.resize(flowHeaderBytes) != OK) {
        return fail(error, "Could not allocate Godot GPU FlowMap headers", Result::InsufficientWork);
    }
    packed.fill(0);
    for (auto slot = 0u; slot < maxFlowResources; ++slot) {
        if (emitter.generatedFieldIndices[slot] != 0)
        {
            putWord(packed.ptrw() + slot * 16 + 12, emitter.generatedFieldIndices[slot]);
            continue;
        }
        auto& texture = emitter.flowTextures[slot];
        if (texture.is_null()) {
            continue;
        }
        auto width = texture->get_width();
        auto height = texture->get_height();
        if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
            return fail(error, "Invalid Godot GPU FlowMap dimensions");
        }
        auto bytes = static_cast<std::int64_t>(width) * height * 8;
        auto offset = packed.size();
        if (bytes + offset + bytesUsed > maxFlowBytes) {
            return fail(error, "Godot GPU FlowMap storage budget exceeded", Result::InsufficientWork);
        }
        auto image = texture->get_image();
        if (image.is_null() || image->is_empty() || image->get_width() != width || image->get_height() != height) {
            return fail(error, "Godot GPU FlowMap requires a readable Texture2D image", Result::InvalidArgument);
        }
        auto copy = image->duplicate();
        auto* linear = Object::cast_to<Image>(copy.ptr());
        if (!linear || (linear->is_compressed() && linear->decompress() != OK)) {
            return fail(error, "Could not decompress Godot GPU FlowMap", Result::UnsupportedBinary);
        }
        linear->clear_mipmaps();
        linear->convert(Image::FORMAT_RGBAF);
        auto samples = linear->get_data();
        if (samples.size() != bytes * 2 || packed.resize(offset + bytes) != OK) {
            return fail(error, "Could not stage Godot GPU FlowMap texels", Result::InsufficientWork);
        }
        auto* output = packed.ptrw();
        auto* header = output + slot * 16;
        putWord(header, static_cast<std::uint32_t>(offset / 4));
        putWord(header + 4, static_cast<std::uint32_t>(width));
        putWord(header + 8, static_cast<std::uint32_t>(height));
        auto* source = samples.ptr();
        for (auto pixel = std::int64_t{}; pixel < bytes / 8; ++pixel) {
            auto* input = source + pixel * 16 + (emitter.flowEncodings[slot] == 2 ? 8 : 0);
            if (!std::isfinite(floatWord(input)) || !std::isfinite(floatWord(input + 4))) {
                return fail(error, "Godot GPU FlowMap contains nonfinite RG data", Result::NonFinite);
            }
            std::memcpy(output + offset + pixel * 8, input, 8);
        }
        texture.unref();
    }
    auto buffer = device.storage_buffer_create(static_cast<std::uint32_t>(packed.size()), packed);
    if (!buffer.is_valid()) {
        return fail(error, "Could not upload Godot GPU FlowMap data", Result::NotReady);
    }
    bytesUsed += static_cast<std::uint32_t>(packed.size());
    owned.push_back(buffer);
    emitter.flowStorage = buffer;
    return Result::Ok;
}

auto publishParticleTexture(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool
{
    const auto list = device.compute_list_begin();
    if (list < 0)
    {
        return false;
    }
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, emitter.publishUniforms, 0);
    auto parameters = PackedByteArray{};
    parameters.resize(16);
    putWord(parameters.ptrw(), emitter.capacity);
    putWord(parameters.ptrw() + 4, emitter.customFloatStride);
    putWord(parameters.ptrw() + 8, emitter.presentationColumns);
    putWord(parameters.ptrw() + 12, emitter.presentationStride);
    device.compute_list_set_push_constant(list, parameters, 16);
    device.compute_list_dispatch(list, (emitter.capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    return true;
}

auto setupEmitter(RenderingDevice& device, const RID& shader, const RID& publishShader,
    const RID& publishPipeline, const RID& fieldSampler, const RID& emptyField, Emitter& emitter, String& error) -> Result
{
    auto initial = PackedByteArray{};
    const auto bytes = emitter.capacity * particleStride;
    if (initial.resize(bytes) != OK) {
        return fail(error, "Could not allocate Godot GPU particle staging storage", Result::InsufficientWork);
    }
    initial.fill(0);
    emitter.particles = device.storage_buffer_create(bytes, initial);
    if (!emitter.particles.is_valid()) {
        return fail(error, "Could not allocate Godot particle storage buffer", Result::NotReady);
    }
    const auto customBytes = std::max(std::uint64_t{4}, std::uint64_t{emitter.capacity} * emitter.customFloatStride * sizeof(float));
    initial.resize(customBytes); initial.fill(0);
    emitter.customStorage = device.storage_buffer_create(static_cast<std::uint32_t>(customBytes), initial);
    if (!emitter.customStorage.is_valid()) return fail(error, "Could not allocate Godot custom particle storage", Result::InsufficientWork);
    if (emitter.fieldMappingData.resize(4096) != OK) return fail(error, "Could not stage field mappings", Result::InsufficientWork);
    emitter.fieldMappingData.fill(0);
    emitter.fieldMappingStorage = device.storage_buffer_create(4096, emitter.fieldMappingData);
    if (!emitter.fieldMappingStorage.is_valid()) return fail(error, "Could not allocate field mappings", Result::NotReady);
    for (auto& kernel : emitter.kernels) {
        kernel.storage = device.storage_buffer_create(static_cast<std::uint32_t>(kernel.packet.size()), kernel.packet);
        if (!kernel.storage.is_valid()) {
            return fail(error, "Could not upload LGPK packet " + kernel.id, Result::NotReady);
        }
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, emitter.particles));
        bindings.append(storageUniform(1, kernel.storage));
        bindings.append(storageUniform(2, emitter.flowStorage));
        auto fields = Ref<RDUniform>{};
        fields.instantiate(); fields->set_binding(3);
        fields->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
        for (auto index = 0u; index < 16; ++index)
        {
            fields->add_id(fieldSampler);
            fields->add_id(emitter.generatedFieldTextures[index].is_valid()
                ? emitter.generatedFieldTextures[index]->get_texture_rd_rid() : emptyField);
        }
        bindings.append(fields);
        bindings.append(storageUniform(4, emitter.fieldMappingStorage));
        bindings.append(storageUniform(5, emitter.customStorage));
        kernel.uniforms = device.uniform_set_create(bindings, shader, 0);
        if (!kernel.uniforms.is_valid()) {
            return fail(error, "Could not bind LGPK packet " + kernel.id, Result::NotReady);
        }
        kernel.packet.clear();
    }
    const auto usage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT;
    if (!device.texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, usage))
    {
        return fail(error, "GPU particle presentation requires RGBA32Float storage and sampling", Result::UnsupportedBinary);
    }
    auto format = Ref<RDTextureFormat>{};
    emitter.presentationColumns = liberafx::gpu::gpuPresentationColumns(emitter.capacity, emitter.customFloatStride,
        device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D));
    emitter.presentationStride = liberafx::gpu::gpuPresentationStride(emitter.customFloatStride);
    if (!emitter.presentationColumns) return fail(error, "GPU particle data exceeds this device's texture limits", Result::InsufficientWork);
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    format->set_width(emitter.presentationStride * emitter.presentationColumns);
    format->set_height((emitter.capacity + emitter.presentationColumns - 1u) / emitter.presentationColumns);
    format->set_depth(1);
    format->set_array_layers(1);
    format->set_mipmaps(1);
    format->set_usage_bits(usage);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    emitter.output = device.texture_create(format, view);
    if (!emitter.output.is_valid())
    {
        return fail(error, "Could not allocate GPU particle presentation texture", Result::InsufficientWork);
    }
    auto image = Ref<RDUniform>{};
    image.instantiate();
    image->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
    image->set_binding(1);
    image->add_id(emitter.output);
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, emitter.particles));
    bindings.append(image);
    bindings.append(storageUniform(2, emitter.customStorage));
    emitter.publishUniforms = device.uniform_set_create(bindings, publishShader, 0);
    if (!emitter.publishUniforms.is_valid())
    {
        return fail(error, "Could not bind GPU particle presentation texture", Result::NotReady);
    }
    if (!publishParticleTexture(device, publishPipeline, emitter))
    {
        return fail(error, "Could not initialize GPU particle presentation", Result::NotReady);
    }
    return Result::Ok;
}

auto resolveGeneratedEmitterTextures(Emitter& emitter, PackageFluid2DRenderer* fluids, String& error) -> Result
{
    if (emitter.generatedTexture)
    {
        emitter.texture = fluids ? fluids->outputTexture(emitter.textureProducer, emitter.containerId,
            emitter.instanceId, emitter.textureOutput != "DyeOutput" && emitter.textureOutput != "ColorOutput",
            emitter.textureOutput == "ColorOutput") : Ref<Texture2D>{};
        if (emitter.texture.is_null()) return fail(error, "Generated billboard producer is unavailable in this scope", Result::NotReady);
    }
    for (auto index = 0u; index < emitter.generatedFieldCount; ++index)
    {
        auto texture = fluids ? fluids->outputTexture(emitter.generatedFieldProducers[index], emitter.containerId,
            emitter.instanceId, true) : Ref<Texture2D>{};
        auto* native = Object::cast_to<Texture2DRD>(texture.ptr());
        if (!native) return fail(error, "Generated sampling field is unavailable in this scope", Result::NotReady);
        emitter.generatedFieldTextures[index] = Ref<Texture2DRD>(native);
    }
    return Result::Ok;
}

auto publishParticles(Emitter& emitter, SpawnableHost& host, String& error, Transform3D* drawTransform = nullptr) -> Result
{
    auto matrix = std::array<float, 12>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    if (emitter.hasMatrix) {
        for (auto row = 0u; row < 4; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            auto id = emitter.matrixRows[row].data();
            auto result = emitter.instanceId == 0 ? host.rootValue(id, values.data(), width)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, id, values.data(), width);
            if (result != Result::Ok || width != 4) {
                return fail(error, "Could not read GPU draw Matrix from its execution scope", Result::InvalidValueType);
            }
            for (auto column = 0u; column < 4; ++column) {
                auto value = values[column];
                if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
                    return fail(error, "GPU draw Matrix exceeds the render coordinate range", Result::NonFinite);
                }
                if (row < 3) {
                    matrix[row * 4 + column] = static_cast<float>(value);
                } else if (std::abs(value - (column == 3 ? 1.0 : 0.0)) > 1e-5) {
                    return fail(error, "GPU draw Matrix must be affine", Result::InvalidArgument);
                }
            }
        }
    }
    const auto basis = Basis(Vector3(matrix[0], matrix[4], matrix[8]),
        Vector3(matrix[1], matrix[5], matrix[9]), Vector3(matrix[2], matrix[6], matrix[10]));
    auto applied = Transform3D{};
    const auto converted = effectToHost(host.coordinateBasis(), Transform3D(basis, Vector3(matrix[3], matrix[7], matrix[11])), applied);
    if (converted != Result::Ok) return fail(error, "GPU coordinate conversion failed", converted);
    if (drawTransform) *drawTransform = applied;
    emitter.material->set_shader_parameter("draw_matrix", applied);
    emitter.material->set_shader_parameter("draw_is_world", emitter.hasMatrix);
    emitter.multiMesh->set_visible_instance_count(
        emitter.hasSpriteAnimation && emitter.spriteAnimation.partCount() == 0 ? 0 : emitter.capacity);
    return Result::Ok;
}

} // namespace gpu_runtime_detail

using namespace godot;
using namespace gpu_detail;
using namespace gpu_runtime_detail;

struct PackageGpuRenderer::Impl {
    Ref<detail::GpuRenderTaskQueue> queue;
    godot::RenderingDevice* device = nullptr;
    godot::RID shader;
    godot::RID pipeline;
    godot::RID publishShader;
    godot::RID publishPipeline;
    godot::RID fieldSampler;
    godot::RID emptyField;
    godot::PackedByteArray parameters;
    std::vector<Emitter> emitters;
    std::vector<EmitterTemplate> templates;
    std::vector<GeneratedGpuDrawTexture> drawBindings;
    std::unique_ptr<PackageFluid2DRenderer> fluids;
    std::vector<RID> flowBuffers;
    std::uint32_t activeCapacity = 0;
    std::uint64_t rootId = 0;

    Impl()
    {
        queue.instantiate();
    }

    auto runOnRenderThread(std::function<Result()> task, String& error) -> Result
    {
        auto result = Result::NotReady;
        if (!queue->enqueue([&result, &task]() { result = task(); }))
        {
            return fail(error, "Godot RenderingServer is unavailable", Result::NotReady);
        }
        if (auto* server = RenderingServer::get_singleton())
        {
            server->force_sync();
        }
        return result;
    }

    void release(Emitter& emitter)
    {
        if (auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(emitter.visualId))) {
            node->hide();
            node->queue_free();
        }
        if (emitter.outputTexture.is_valid())
        {
            emitter.outputTexture->set_texture_rd_rid(RID{});
        }
        auto error = String{};
        runOnRenderThread([&]() {
            for (auto& kernel : emitter.kernels) {
                if (kernel.uniforms.is_valid()) {
                    device->free_rid(kernel.uniforms);
                }
                if (kernel.storage.is_valid()) {
                    device->free_rid(kernel.storage);
                }
            }
            if (emitter.publishUniforms.is_valid())
            {
                device->free_rid(emitter.publishUniforms);
            }
            if (emitter.particles.is_valid())
            {
                device->free_rid(emitter.particles);
            }
            if (emitter.fieldMappingStorage.is_valid()) device->free_rid(emitter.fieldMappingStorage);
            if (emitter.customStorage.is_valid()) device->free_rid(emitter.customStorage);
            if (emitter.output.is_valid())
            {
                device->free_rid(emitter.output);
            }
            return Result::Ok;
        }, error);
    }

    static void attachEmitter(godot::Node3D& root, Emitter& emitter);

    ~Impl()
    {
        fluids.reset();
        if (rootId != 0) {
            if (auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(rootId))) {
                // Playback can end during its owner's tree-exit notification.
                // Hide immediately without changing the tree in that callback.
                root->hide();
                root->queue_free();
            }
        }
        if (!device) {
            return;
        }
        const auto release = [this](const godot::RID& resource) {
            if (resource.is_valid()) {
                device->free_rid(resource);
            }
        };
        for (auto& emitter : emitters) {
            this->release(emitter);
        }
        auto error = String{};
        runOnRenderThread([&]() {
            for (const auto& buffer : flowBuffers)
            {
                release(buffer);
            }
            release(publishPipeline);
            release(publishShader);
            release(fieldSampler);
            release(emptyField);
            release(pipeline);
            release(shader);
            return Result::Ok;
        }, error);
        // The RenderingServer owns the global device; never delete it.
    }
};

PackageGpuRenderer::PackageGpuRenderer(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

PackageGpuRenderer::~PackageGpuRenderer() = default;


auto PackageGpuRenderer::drawBindings(const std::array<std::uint8_t, 16>& container) const
    -> const std::vector<GeneratedGpuDrawTexture>&
{
    if (container == NodeId{})
    {
        return impl_->drawBindings;
    }
    for (const auto& definition : impl_->templates)
    {
        if (definition.containerId == container)
        {
            return definition.drawBindings;
        }
    }
    static const auto empty = std::vector<GeneratedGpuDrawTexture>{};
    return empty;
}

auto PackageGpuRenderer::outputTexture(const std::array<std::uint8_t, 16>& producer,
    const std::array<std::uint8_t, 16>& container, const std::uint64_t instance,
    const godot::String& output) const -> godot::Ref<godot::Texture2D>
{
    if (!impl_->fluids || (output != "DyeOutput" && output != "FieldOutput" && output != "ColorOutput"))
    {
        return {};
    }
    return impl_->fluids->outputTexture(producer, container, instance,
        output == "FieldOutput", output == "ColorOutput");
}

auto PackageGpuRenderer::create(const SpawnablePackage& package, const Textures& textureBindings,
    std::unique_ptr<PackageGpuRenderer>& out, godot::String& error) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() || out) {
        return fail(error, "GPU playback must be created on Godot's main thread with an empty result",
            Result::Busy);
    }
    auto impl = std::make_unique<Impl>();
    auto rootFluids = std::vector<Fluid2DProgram>{};
    auto result = readEmitters(package.rootGpuContainersJson, package.rootGpuProgramsJson,
        package.rootRenderConfiguration, textureBindings, impl->emitters, rootFluids, error);
    if (result == Result::Ok)
    {
        result = readGeneratedDrawBindings(package.rootGpuProgramsJson, package.rootRenderConfiguration, rootFluids, impl->drawBindings, error);
    }
    if (result != Result::Ok) {
        return result;
    }
    if (package.autoDestroyWhenIdle && (!impl->emitters.empty() || !rootFluids.empty())) {
        return fail(error, "Root GPU playback requires package AutoDestroyWhenIdle to be disabled",
            Result::UnsupportedBinary);
    }
    for (const auto& entry : package.templates) {
        auto definition = EmitterTemplate{};
        definition.containerId = entry.containerId;
        result = readEmitters(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration,
            textureBindings, definition.emitters, definition.fluids, error);
        if (result == Result::Ok)
        {
            result = readGeneratedDrawBindings(entry.gpuProgramsJson, entry.renderConfiguration, definition.fluids, definition.drawBindings, error);
        }
        if (result != Result::Ok) {
            return result;
        }
        if (!definition.emitters.empty() || !definition.fluids.empty()) {
            impl->templates.push_back(std::move(definition));
        }
    }
    auto fluidTemplates = std::vector<Fluid2DTemplate>{};
    for (const auto& definition : impl->templates) {
        if (!definition.fluids.empty()) {
            fluidTemplates.push_back({definition.containerId, definition.fluids});
        }
    }
    if (!rootFluids.empty() || !fluidTemplates.empty()) {
        result = PackageFluid2DRenderer::create(std::move(rootFluids), std::move(fluidTemplates),
            impl->fluids, error);
        if (result != Result::Ok) {
            return result;
        }
    }
    if (impl->emitters.empty() && impl->templates.empty() && !impl->fluids) {
        return Result::Ok;
    }

    auto* server = godot::RenderingServer::get_singleton();
    const auto hasParticles = !impl->emitters.empty() ||
        std::any_of(impl->templates.begin(), impl->templates.end(),
            [](const auto& definition) { return !definition.emitters.empty(); });
    for (auto& emitter : impl->emitters)
    {
        result = resolveGeneratedEmitterTextures(emitter, impl->fluids.get(), error);
        if (result != Result::Ok) return result;
    }
    if (hasParticles) {
        result = impl->runOnRenderThread([&]() -> Result {
            impl->device = server ? server->get_rendering_device() : nullptr;
            if (!impl->device) {
                return fail(error, "Godot GPU particles require the global RenderingDevice; "
                    "Compatibility and headless/null devices are not supported", Result::NotReady);
            }
            auto sampler = Ref<RDSamplerState>{};
            sampler.instantiate(); sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
            sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
            sampler->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
            sampler->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
            impl->fieldSampler = impl->device->sampler_create(sampler);
            auto format = Ref<RDTextureFormat>{}; format.instantiate();
            format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
            format->set_width(1); format->set_height(1); format->set_depth(1); format->set_array_layers(1);
            format->set_mipmaps(1); format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
            format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
            auto view = Ref<RDTextureView>{}; view.instantiate();
            auto blank = PackedByteArray{}; blank.resize(16); blank.fill(0);
            auto images = TypedArray<PackedByteArray>{}; images.append(blank);
            impl->emptyField = impl->device->texture_create(format, view, images);
            if (!impl->fieldSampler.is_valid() || !impl->emptyField.is_valid())
                return fail(error, "Could not create native generated-field sampling bindings", Result::NotReady);
            auto source = godot::Ref<godot::RDShaderSource>{};
            source.instantiate();
            source->set_stage_source(godot::RenderingDevice::SHADER_STAGE_COMPUTE, computeSource);
            const auto spirv = impl->device->shader_compile_spirv_from_source(source);
            if (spirv.is_null()) {
                return fail(error, "Godot could not compile the embedded LGPK compute shader", Result::NotReady);
            }
            const auto compileError = spirv->get_stage_compile_error(godot::RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!compileError.is_empty()) {
                return fail(error, "LGPK compute shader: " + compileError, Result::NotReady);
            }
            impl->shader = impl->device->shader_create_from_spirv(spirv, "LibraFX LGPK v1");
            if (!impl->shader.is_valid()) {
                return fail(error, "Godot could not create the LGPK compute shader", Result::NotReady);
            }
            impl->pipeline = impl->device->compute_pipeline_create(impl->shader);
            if (!impl->pipeline.is_valid()) {
                return fail(error, "Godot could not create the LGPK compute pipeline", Result::NotReady);
            }
            auto publishSourceObject = Ref<RDShaderSource>{};
            publishSourceObject.instantiate();
            publishSourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, publishSource);
            const auto publishSpirv = impl->device->shader_compile_spirv_from_source(publishSourceObject);
            if (publishSpirv.is_null() || !publishSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            {
                return fail(error, "Godot could not compile GPU particle presentation", Result::NotReady);
            }
            impl->publishShader = impl->device->shader_create_from_spirv(publishSpirv, "LibraFX GPU particle presentation");
            if (!impl->publishShader.is_valid())
            {
                return fail(error, "Godot could not create GPU particle presentation shader", Result::NotReady);
            }
            impl->publishPipeline = impl->device->compute_pipeline_create(impl->publishShader);
            if (!impl->publishPipeline.is_valid())
            {
                return fail(error, "Godot could not create GPU particle presentation pipeline", Result::NotReady);
            }
            if (impl->parameters.resize(112) != godot::OK) {
                return fail(error, "Could not allocate LGPK dispatch uniforms", Result::InsufficientWork);
            }
            auto emptyFlow = PackedByteArray{};
            if (emptyFlow.resize(flowHeaderBytes) != godot::OK) {
                return fail(error, "Could not allocate empty FlowMap headers", Result::InsufficientWork);
            }
            emptyFlow.fill(0);
            auto empty = impl->device->storage_buffer_create(flowHeaderBytes, emptyFlow);
            if (!empty.is_valid()) {
                return fail(error, "Could not create empty FlowMap buffer", Result::NotReady);
            }
            impl->flowBuffers.push_back(empty);
            auto flowBytes = flowHeaderBytes;
            for (auto& definition : impl->templates) {
                for (auto& emitter : definition.emitters) {
                    result = uploadFlowMaps(*impl->device, emitter, empty, impl->flowBuffers, flowBytes, error);
                    if (result != Result::Ok) {
                        return result;
                    }
                }
            }
            for (auto& emitter : impl->emitters) {
                impl->activeCapacity += emitter.capacity;
                result = uploadFlowMaps(*impl->device, emitter, empty, impl->flowBuffers, flowBytes, error);
                if (result == Result::Ok) {
                    result = setupEmitter(*impl->device, impl->shader, impl->publishShader, impl->publishPipeline,
                        impl->fieldSampler, impl->emptyField, emitter, error);
                }
                if (result != Result::Ok) {
                    return result;
                }
            }
            return Result::Ok;
        }, error);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    out = std::unique_ptr<PackageGpuRenderer>(new PackageGpuRenderer(std::move(impl)));
    return Result::Ok;
}

void PackageGpuRenderer::Impl::attachEmitter(godot::Node3D& root, Emitter& emitter)
{
        auto shader = godot::Ref<godot::Shader>{};
        shader.instantiate();
        shader->set_code(godot::String("shader_type spatial;\n"
                                       "render_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, "
                                       "skip_vertex_transform, ") +
                         (emitter.additive ? "blend_add;\n" : "blend_mix;\n") + particleCustomSource + procedural_shader::material + particleSpriteSource + billboardSource);
        auto material = godot::Ref<godot::ShaderMaterial>{};
        material.instantiate();
        material->set_shader(shader);
        emitter.material = material;
        emitter.outputTexture.instantiate();
        emitter.outputTexture->set_texture_rd_rid(emitter.output);
        material->set_shader_parameter("particle_state", emitter.outputTexture);
        material->set_shader_parameter("particle_state_columns", static_cast<int>(emitter.presentationColumns));
        material->set_shader_parameter("particle_state_stride", static_cast<int>(emitter.presentationStride));
        material->set_shader_parameter("particle_custom_stride", static_cast<int>(emitter.customFloatStride));
        material->set_shader_parameter("particle_size_scale", emitter.sizeScale);
        material->set_shader_parameter("sprite_enabled", emitter.hasSpriteAnimation);
        if (emitter.hasSpriteAnimation && !emitter.spriteAnimation.values().empty())
        {
            const auto &source = emitter.spriteAnimation.values();
            const auto height = static_cast<int>((source.size() / 4 + 255) / 256);
            auto bytes = PackedByteArray{};
            bytes.resize(static_cast<int64_t>(256) * height * 16);
            auto *pixels = reinterpret_cast<float *>(bytes.ptrw());
            std::fill_n(pixels, 256 * height * 4, 0.0f);
            for (auto i = std::size_t{}; i < source.size(); ++i)
            {
                pixels[i] = static_cast<float>(source[i]);
            }
            auto image = Image::create_from_data(256, height, false, Image::FORMAT_RGBAF, bytes);
            material->set_shader_parameter("sprite_timeline", ImageTexture::create_from_image(image));
        }
        material->set_shader_parameter("use_draw_matrix", emitter.hasMatrix);
        material->set_shader_parameter("texture_premultiplied", emitter.generatedTexture && emitter.textureOutput == "DyeOutput");
        material->set_shader_parameter("texture_flip_y", emitter.generatedTexture && emitter.textureOutput != "ColorOutput");
        if (emitter.texture.is_valid()) {
            material->set_shader_parameter("particle_texture", emitter.texture);
            material->set_shader_parameter("use_particle_texture", true);
        }
        auto quad = godot::Ref<godot::QuadMesh>{};
        quad.instantiate();
        quad->set_size(godot::Vector2(2, 2));
        emitter.multiMesh.instantiate();
        if (emitter.hasSpriteAnimation)
        {
            const auto parts = std::max(std::size_t{1}, emitter.spriteAnimation.partCount());
            auto vertices = godot::PackedVector3Array{};
            auto uv = godot::PackedVector2Array{}, ids = godot::PackedVector2Array{};
            auto indices = godot::PackedInt32Array{};
            const godot::Vector3 corners[] = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
            const godot::Vector2 tex[] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
            const int triangles[] = {0, 1, 2, 0, 2, 3};
            for (auto part = std::size_t{}; part < parts; ++part)
            {
                for (auto i = 0; i < 4; ++i)
                {
                    vertices.push_back(corners[i]);
                    uv.push_back(tex[i]);
                    ids.push_back(godot::Vector2(part, 0));
                }
                for (auto i : triangles)
                {
                    indices.push_back(static_cast<int32_t>(part * 4 + i));
                }
            }
            auto arrays = Array{};
            arrays.resize(godot::Mesh::ARRAY_MAX);
            arrays[godot::Mesh::ARRAY_VERTEX] = vertices;
            arrays[godot::Mesh::ARRAY_TEX_UV] = uv;
            arrays[godot::Mesh::ARRAY_TEX_UV2] = ids;
            arrays[godot::Mesh::ARRAY_INDEX] = indices;
            auto mesh = Ref<godot::ArrayMesh>{};
            mesh.instantiate();
            mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
            emitter.multiMesh->set_mesh(mesh);
        }
        else
        {
            emitter.multiMesh->set_mesh(quad);
        }
        emitter.multiMesh->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
        emitter.multiMesh->set_use_colors(false);
        emitter.multiMesh->set_use_custom_data(false);
        emitter.multiMesh->set_instance_count(emitter.capacity);
        for (auto index = 0u; index < emitter.capacity; ++index)
        {
            emitter.multiMesh->set_instance_transform(index, Transform3D{});
        }
        emitter.multiMesh->set_visible_instance_count(emitter.capacity);
        auto* node = memnew(godot::MultiMeshInstance3D);
        node->set_as_top_level(emitter.hasMatrix);
        node->set_multimesh(emitter.multiMesh);
        node->set_material_override(material);
        // The GPU owns particle positions; no CPU readback is used to recompute bounds.
        // Keep the single emitter draw eligible for rendering; dead slots are discarded in the shader.
        if (auto* server = godot::RenderingServer::get_singleton())
        {
            server->instance_set_ignore_culling(node->get_instance(), true);
        }
        emitter.visualId = node->get_instance_id();
        root.add_child(node);
}

auto PackageGpuRenderer::attach(godot::Node& owner, godot::String& error) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() || !owner.is_inside_tree() ||
        impl_->rootId != 0) {
        return fail(error, "GPU playback requires an active scene owner on Godot's main thread",
            Result::NotReady);
    }
    if (impl_->device != nullptr) {
        auto* root = memnew(godot::Node3D);
        root->set_name("LibraFxGpuRoot");
        for (auto& emitter : impl_->emitters) {
            Impl::attachEmitter(*root, emitter);
        }
        const auto rootId = root->get_instance_id();
        owner.add_child(root, true);
        auto* attached = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(rootId));
        if (!attached || attached->get_parent() != &owner) {
            if (attached) {
                attached->hide();
                attached->queue_free();
            }
            return fail(error, "Godot could not attach the GPU billboard nodes", Result::NotReady);
        }
        impl_->rootId = rootId;
    }
    if (impl_->fluids && !impl_->fluids->isEmpty()) {
        const auto result = impl_->fluids->attach(owner, error);
        if (result != Result::Ok) {
            return result;
        }
    }
    return Result::Ok;
}

auto PackageGpuRenderer::handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result
{
    error = godot::String{};
    auto containerId = NodeId{};
    std::copy_n(event.containerId, containerId.size(), containerId.data());
    auto matches = [&](const Emitter& emitter) {
        return emitter.instanceId == event.instanceId && emitter.containerId == containerId;
    };
    if (event.kind == SpawnableHostEventKind::Spawn) {
        if (impl_->fluids)
        {
            const auto result = impl_->fluids->handleEvent(event, error);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        auto definition = std::find_if(impl_->templates.begin(), impl_->templates.end(),
            [&](const auto& item) { return item.containerId == containerId; });
        if (definition != impl_->templates.end() && !definition->emitters.empty()) {
            auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(impl_->rootId));
            if (!root || event.instanceId == 0 || !std::isfinite(event.time) ||
                std::any_of(impl_->emitters.begin(), impl_->emitters.end(), matches)) {
                return fail(error, "Invalid GPU child scope");
            }
            auto capacity = impl_->activeCapacity;
            for (const auto& source : definition->emitters) {
                if (source.capacity > maxParticles - capacity) {
                    return fail(error, "Active Godot GPU particle capacity exceeds 1000000",
                        Result::InsufficientWork);
                }
                capacity += source.capacity;
            }
            for (const auto& source : definition->emitters) {
                auto& emitter = impl_->emitters.emplace_back(source);
                emitter.containerId = containerId;
                emitter.instanceId = event.instanceId;
                emitter.startTime = event.time;
                auto resolved = resolveGeneratedEmitterTextures(emitter, impl_->fluids.get(), error);
                if (resolved != Result::Ok) return resolved;
                emitter.seed ^= static_cast<std::uint32_t>(event.seed ^ (event.seed >> 32));
                auto result = impl_->runOnRenderThread([&]() {
                    return setupEmitter(*impl_->device, impl_->shader, impl_->publishShader,
                        impl_->publishPipeline, impl_->fieldSampler, impl_->emptyField, emitter, error);
                }, error);
                if (result != Result::Ok) {
                    return result;
                }
                Impl::attachEmitter(*root, emitter);
            }
            impl_->activeCapacity = capacity;
        }
    } else if (event.kind == SpawnableHostEventKind::Stop ||
        event.kind == SpawnableHostEventKind::Destroy ||
        event.kind == SpawnableHostEventKind::ForceTerminated) {
        auto all = event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0;
        auto retired = std::remove_if(impl_->emitters.begin(), impl_->emitters.end(), [&](auto& emitter) {
            if (!all && !matches(emitter)) {
                return false;
            }
            impl_->activeCapacity -= emitter.capacity;
            impl_->release(emitter);
            return true;
        });
        impl_->emitters.erase(retired, impl_->emitters.end());
    }
    return event.kind != SpawnableHostEventKind::Spawn && impl_->fluids
        ? impl_->fluids->handleEvent(event, error) : Result::Ok;
}

auto PackageGpuRenderer::bindProceduralMaterials(ProceduralPackageRenderer& procedural) -> Result
{
    for (auto& emitter : impl_->emitters)
    {
        if (emitter.proceduralMaterial.empty() || emitter.material.is_null())
        {
            continue;
        }
        if (!procedural.bindMaterial(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralMaterial, emitter.material))
        {
            godot::UtilityFunctions::push_error(godot::String("GPU Procedural Material is unavailable in this scope: ") + emitter.proceduralMaterial.c_str());
            return Result::InvalidBinary;
        }
    }
    return Result::Ok;
}

auto PackageGpuRenderer::advance(SpawnableHost& host, double elapsed, double delta,
    godot::String& error, double spawnPerSecond) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() ||
        (!impl_->emitters.empty() &&
            (impl_->rootId == 0 || !godot::ObjectDB::get_instance(impl_->rootId)))) {
        return fail(error, "GPU renderer is not attached on Godot's main thread", Result::NotReady);
    }
    if (!std::isfinite(elapsed) || elapsed < 0 || elapsed > std::numeric_limits<float>::max() ||
        !std::isfinite(delta) || delta < 0 || delta > std::numeric_limits<float>::max() ||
        !std::isfinite(spawnPerSecond) || spawnPerSecond < 0) {
        return fail(error, "Invalid GPU playback time, delta or spawn rate", Result::InvalidArgument);
    }
    if (host.rootFinished()) {
        return Result::Ok;
    }
    if (impl_->fluids)
    {
        const auto result = impl_->fluids->advance(host, elapsed, delta, error);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    if (impl_->emitters.empty()) {
        return Result::Ok;
    }
    auto* root = Object::cast_to<Node3D>(ObjectDB::get_instance(impl_->rootId));
    for (auto& emitter : impl_->emitters)
    {
        auto consumer = Transform3D{};
        const auto presented = publishParticles(emitter, host, error, &consumer);
        if (presented != Result::Ok) return presented;
        if (!emitter.hasMatrix) consumer = (root ? root->get_global_transform() : Transform3D{}) * consumer;
        for (auto resource = 0u; resource < maxFlowResources; ++resource)
        {
            if (!emitter.generatedPlaneCoordinates[resource]) continue;
            auto mapping = std::array<Vector4, 4>{};
            const auto mapped = impl_->fluids ? impl_->fluids->fieldMapping(emitter.flowProducers[resource],
                emitter.containerId, emitter.instanceId, consumer, mapping, error) : Result::NotReady;
            if (mapped != Result::Ok) return mapped;
            for (auto row = 0u; row < 4; ++row)
                for (auto lane = 0u; lane < 4; ++lane)
                {
                    putFloat(emitter.fieldMappingData.ptrw() + (resource * 16 + row * 4 + lane) * 4, static_cast<float>(mapping[row][lane]));
                }
        }
    }
    if (delta == 0)
    {
        return Result::Ok;
    }
    for (auto& emitter : impl_->emitters) {
        if (emitter.hasBurstTrigger) {
            auto countVals = std::array<double, 4>{};
            auto valVals = std::array<double, 4>{};
            auto countW = std::uint8_t{}, valW = std::uint8_t{};
            const auto r1 = emitter.instanceId == 0 ? host.rootValue(emitter.burstCountNode.data(), countVals.data(), countW)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.burstCountNode.data(), countVals.data(), countW);
            const auto r2 = emitter.instanceId == 0 ? host.rootValue(emitter.burstValueNode.data(), valVals.data(), valW)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.burstValueNode.data(), valVals.data(), valW);
            if (r1 == Result::Ok && r2 == Result::Ok && countW >= 1 && valW >= 1) {
                const auto total = std::floor(countVals[0]);
                const auto triggers = std::max(0.0, total - emitter.lastBurstCounter);
                emitter.lastBurstCounter = total;
                const auto perTrigger = std::isfinite(valVals[0]) && valVals[0] > 0.0 ? std::floor(valVals[0]) : 0.0;
                const auto add = static_cast<std::uint32_t>(std::min(double(emitter.capacity), triggers * perTrigger));
                if (add > 0) {
                    const auto room = emitter.capacity > emitter.pendingBurst ? emitter.capacity - emitter.pendingBurst : 0u;
                    emitter.pendingBurst += std::min(room, add);
                }
            }
        }
        if (!emitter.hasEmitterMatrix) continue;
        for (auto row = 0u; row < 4; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = emitter.instanceId == 0 ? host.rootValue(emitter.emitterRows[row].data(), values.data(), width)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.emitterRows[row].data(), values.data(), width);
            if (result != Result::Ok || width != 4) return fail(error, "Could not read Emitter Matrix", Result::InvalidValueType);
            for (auto column = 0u; column < 4; ++column) {
                if (!std::isfinite(values[column]) || std::abs(values[column]) > std::numeric_limits<float>::max())
                    return fail(error, "Emitter Matrix is not finite", Result::NonFinite);
                if (row == 3 && std::abs(values[column] - (column == 3 ? 1.0 : 0.0)) > 1e-5)
                    return fail(error, "Emitter Matrix must be affine", Result::InvalidArgument);
                emitter.emitterTransform[row * 4 + column] = static_cast<float>(values[column]);
            }
        }
    }
    const auto dispatchResult = impl_->runOnRenderThread([&]() -> Result {
        auto& device = *impl_->device;
        for (const auto& emitter : impl_->emitters)
        {
            if (device.buffer_update(emitter.fieldMappingStorage, 0, 4096, emitter.fieldMappingData) != OK)
                return fail(error, "Could not upload generated field coordinates", Result::NotReady);
        }
        const auto list = device.compute_list_begin();
        if (list < 0) {
            return fail(error, "Godot could not begin LGPK compute", Result::NotReady);
        }
        device.compute_list_bind_compute_pipeline(list, impl_->pipeline);
        for (auto& emitter : impl_->emitters) {
            auto localTime = std::max(0.0, elapsed - emitter.startTime);
            auto localDelta = std::min(delta, localTime);
            if (localDelta == 0 && emitter.pendingBurst == 0) {
                continue;
            }
            emitter.remainder = std::min(emitter.remainder + (emitter.spawnRate >= 0 ? emitter.spawnRate : spawnPerSecond) * localDelta, double(emitter.capacity));
            auto count = static_cast<std::uint32_t>(emitter.remainder);
            emitter.remainder -= count;
            if (emitter.pendingBurst > 0) {
                const auto room = emitter.capacity > count ? emitter.capacity - count : 0u;
                count += std::min(room, emitter.pendingBurst);
                emitter.pendingBurst = 0;
            }
            auto* parameters = impl_->parameters.ptrw();
            putWord(parameters, emitter.capacity);
            putWord(parameters + 4, emitter.capacity);
            putWord(parameters + 8, emitter.cursor);
            putWord(parameters + 12, count);
            putFloat(parameters + 16, static_cast<float>(localDelta));
            putFloat(parameters + 20, static_cast<float>(localTime));
            putWord(parameters + 24, emitter.seed);
            putWord(parameters + 28, emitter.frame++);
            // Simulation is emitter-local; authored Matrix applies only to presentation.
            std::fill_n(parameters + 32, 16, std::uint8_t{0});
            emitter.cursor = (emitter.cursor + count) % emitter.capacity;
            for (auto i = 0u; i < 16; ++i) putFloat(parameters + 48 + i * 4, emitter.emitterTransform[i]);
            device.compute_list_set_push_constant(list, impl_->parameters, 112);
            const auto groups = (emitter.capacity + 63) / 64;
            if (count != 0) {
                device.compute_list_bind_uniform_set(list, emitter.kernels[0].uniforms, 0);
                device.compute_list_dispatch(list, groups, 1, 1);
                device.compute_list_add_barrier(list);
            }
            device.compute_list_bind_uniform_set(list, emitter.kernels[1].uniforms, 0);
            device.compute_list_dispatch(list, groups, 1, 1);
            device.compute_list_add_barrier(list);
        }
        device.compute_list_end();
        for (const auto& emitter : impl_->emitters)
        {
            if (!publishParticleTexture(device, impl_->publishPipeline, emitter))
            {
                return fail(error, "Could not publish GPU particle presentation", Result::NotReady);
            }
        }
        return Result::Ok;
    }, error);
    if (dispatchResult != Result::Ok)
    {
        return dispatchResult;
    }
    return Result::Ok;
}

void PackageGpuRenderer::setPreviewOffset(const godot::Vector3& offset)
{
    if (auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(impl_->rootId)))
        root->set_position(offset);
    if (impl_->fluids) impl_->fluids->setPreviewOffset(offset);
}

auto PackageGpuRenderer::emitterCount() const noexcept -> std::size_t
{
    return impl_->emitters.size();
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto PackageGpuRenderer::testReadParticleState(std::size_t emitterIndex,
    godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
    {
        return fail(error, "Particle diagnostic readback requires an active emitter", Result::InvalidArgument);
    }
    const auto& emitter = impl_->emitters[emitterIndex];
    auto bytes = PackedByteArray{};
    const auto result = impl_->runOnRenderThread([&]() {
        bytes = impl_->device->buffer_get_data(emitter.particles);
        return bytes.size() == emitter.capacity * particleStride ? Result::Ok : Result::NotReady;
    }, error);
    if (result != Result::Ok)
    {
        return result;
    }
    auto values = PackedFloat32Array{};
    if (values.resize(emitter.capacity * 20) != OK)
    {
        return fail(error, "Could not allocate particle diagnostic data", Result::InsufficientWork);
    }
    std::memcpy(values.ptrw(), bytes.ptr(), bytes.size());
    fields["capacity"] = static_cast<std::int64_t>(emitter.capacity);
    fields["state"] = values;
    return Result::Ok;
}

auto PackageGpuRenderer::testReadFluidFields(godot::Dictionary& fields,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testReadFields(fields, error);
}

auto PackageGpuRenderer::testDisableFluidSourceAndZeroForces(godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testDisableSourceAndZeroForces(error);
}

auto PackageGpuRenderer::testSetFluidPressureIterations(std::uint32_t iterations,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testSetPressureIterations(iterations, error);
}

auto PackageGpuRenderer::testSetFluidDrawMatrix(const godot::PackedFloat64Array& values,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testSetDrawMatrix(values, error);
}
#endif

}
