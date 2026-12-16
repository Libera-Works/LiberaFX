// #181: a GPU Ribbon Renderer with an Engine Material in Godot. Each presented frame the generated GpuTopologySurface
// kernel (Expand) turns the built strips into triangles facing the camera, in the GPU metaball vertex layout and in the
// host scene relative to the sort anchor; the surface publish glue copies them into an RGBA32F image that the Engine
// Material reads through shaders/libera_metaball.gdshaderinc (LIBERA_METABALL_VERTEX), as a GPU metaball surface's.
// A material without that include cannot fetch the vertices: the strip shader draws the ribbon instead and Godot warns.
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "Shaders/LiberaGpuTopologySurface.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

// The gpu-topology-surface push constant block (std430): SimToHost (mat4, column-major), Camera, Up, Facing, Planes,
// Subdivisions, SegmentCapacity, WidthToHost, MaxVertices: 120 bytes (Godot wants the block's exact size, no padding).
constexpr auto surfacePushBytes = 120u;

auto compile(RenderingDevice& device, const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
{
    auto object = Ref<RDShaderSource>{};
    object.instantiate();
    object->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, source);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(device, object);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
        return fail(error, String("Godot could not compile ") + name + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    shader = device.shader_create_from_spirv(spirv, name);
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    return pipeline.is_valid() ? Result::Ok : fail(error, String("Godot could not create ") + name, Result::NotReady);
}

} // namespace

auto createSurfacePipelines(RenderingDevice& device, GpuTopologyPipelines& pipelines, String& error) -> Result
{
    const auto expand = compile(device, liberafx::gpu::shaders::kLbGpuTopologySurface, "LiberaFX GPU ribbon surface Expand",
        pipelines.surfaceShaders[0], pipelines.surfacePipelines[0], error);
    return expand != Result::Ok ? expand : compile(device, kLbGpuSurfacePublishSource, "LiberaFX GPU ribbon surface publish",
        pipelines.surfaceShaders[1], pipelines.surfacePipelines[1], error);
}

auto setupTopologySurface(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, String& error) -> Result
{
    if (!pipelines.surfacePipelines[1].is_valid()) return fail(error, "GPU ribbon surface pipelines are not ready", Result::NotReady);
    // Whole quads: six vertices each (the surface draws them as triangles).
    const auto vertices = draw.surfaceVertices - draw.surfaceVertices % 6u;
    const auto buffers = setupSurfaceBuffers(device, vertices, topology.surface, error);
    if (buffers != Result::Ok) return buffers;
    auto bindings = TypedArray<RDUniform>{};
    for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, topology.points},
             {1, topology.segments}, {2, topology.counters}, {3, topology.surface.drawArgs}, {4, topology.surface.vertices}})
        bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
    topology.surfaceUniforms = device.uniform_set_create(bindings, pipelines.surfaceShaders[0], 0);
    topology.surfacePublish = bindSurfacePublish(device, pipelines.surfaceShaders[1], topology.surface);
    if (!topology.surfaceUniforms.is_valid() || !topology.surfacePublish.is_valid())
        return fail(error, "Could not bind GPU ribbon surface buffers", Result::NotReady);
    return Result::Ok;
}

auto recordTopologySurfaces(RenderingDevice& device, const GpuTopologyPipelines& pipelines,
    const std::vector<GpuTopologyDraw>& draws, const std::vector<GpuTopologyResources>& resources) -> bool
{
    auto push = PackedByteArray{};
    for (auto index = std::size_t{}; index < draws.size() && index < resources.size(); ++index)
    {
        const auto& draw = draws[index];
        const auto& topology = resources[index];
        if (!draw.surface() || draw.publishOnly || !topology.surfaceUniforms.is_valid()) continue;
        if (push.is_empty() && push.resize(surfacePushBytes) != OK) return false;
        push.fill(0);
        auto* bytes = push.ptrw();
        // GLSL mat4 is column-major: column c, row r at (c * 4 + r); rows 0-2 are surfaceRows, row 3 is (0, 0, 0, 1).
        for (auto row = 0u; row < 3u; ++row)
            for (auto column = 0u; column < 4u; ++column)
                putFloat(bytes + (column * 4u + row) * 4u, topology.surfaceRows[row * 4u + column]);
        putFloat(bytes + (3u * 4u + 3u) * 4u, 1.0f);
        for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 64u + lane * 4u, topology.surfaceCamera[lane]);
        putFloat(bytes + 80u, draw.up[0]);
        putFloat(bytes + 84u, draw.up[1]);
        putFloat(bytes + 88u, draw.up[2]);
        const auto maxVertices = topology.surface.maxVertices - topology.surface.maxVertices % 6u;
        putWord(bytes + 96u, draw.cameraFacing && !draw.crossRibbon ? 1u : 0u);
        putWord(bytes + 100u, draw.planes());
        putWord(bytes + 104u, std::clamp(draw.subdivisions, 1u, 16u));
        putWord(bytes + 108u, topology.pointCapacity);
        // As the strip shader: Size.x x Width is as wide as a sprite of the same particle, times the basis' scale.
        const auto scale = std::sqrt(topology.surfaceRows[0] * topology.surfaceRows[0] + topology.surfaceRows[4] * topology.surfaceRows[4] +
            topology.surfaceRows[8] * topology.surfaceRows[8]);
        putFloat(bytes + 112u, topology.widthScale * scale);
        putWord(bytes + 116u, maxVertices);
        const auto list = device.compute_list_begin();
        if (list < 0) return false;
        device.compute_list_bind_compute_pipeline(list, pipelines.surfacePipelines[0]);
        device.compute_list_bind_uniform_set(list, topology.surfaceUniforms, 0);
        device.compute_list_set_push_constant(list, push, surfacePushBytes);
        device.compute_list_dispatch(list, (maxVertices / 6u + 63u) / 64u, 1, 1);
        device.compute_list_add_barrier(list);
        recordSurfacePublish(device, list, pipelines.surfacePipelines[1], topology.surfacePublish, topology.surface);
        device.compute_list_end();
    }
    return true;
}

auto attachTopologySurface(Node3D& root, const GpuTopologyDraw& draw, GpuTopologyResources& topology) -> std::uint64_t
{
    const auto engine = sprites::makeMaterial(draw.materialChoice);
    auto material = Ref<ShaderMaterial>(Object::cast_to<ShaderMaterial>(engine.ptr()));
    if (material.is_null() || !metaball_shaders::fetchesGpuSurface(engine))
    {
        static auto warned = false; // main thread only (attachment)
        if (!warned)
            UtilityFunctions::push_warning("LiberaFX: a GPU Ribbon Renderer's Engine Material must be a ShaderMaterial whose "
                "spatial shader includes res://addons/liberafx/shaders/libera_metaball.gdshaderinc and calls "
                "LIBERA_METABALL_VERTEX; the ribbon draws with the built-in surface material.");
        warned = true;
        material.instantiate();
        material->set_shader(metaball_shaders::defaultGpuShader());
    }
    topology.material = material;
    topology.widthScale = 2.0f * draw.sizeScale;
    const auto id = attachMetaball(root, material, topology.surface);
    if (auto* node = Object::cast_to<Node3D>(ObjectDB::get_instance(id)))
    {
        node->set_name("LiberaFxGpuRibbonSurface");
        // Under a Render Texture target the surface draws only into the slot's layer view (#132).
        if (draw.target.renderTexture)
            if (auto* visual = Object::cast_to<VisualInstance3D>(node)) visual->set_layer_mask(render_targets::layerMask(draw.target.slot));
    }
    return id;
}

void setTopologySurfaceView(std::vector<GpuTopologyResources>& resources, const std::array<float, 12>& hostRows,
    const float* viewRows, bool orthographic)
{
    // The view rows are the camera in effect world (columns Right, Up, Forward, Position): its position (or, orthographic,
    // the direction toward the viewer, -Forward) in the host rows' space.
    const float point[] = {viewRows[3], viewRows[7], viewRows[11]};
    const float toward[] = {-viewRows[2], -viewRows[6], -viewRows[10]};
    const auto* source = orthographic ? toward : point;
    auto camera = std::array<float, 4>{0, 0, 0, orthographic ? 0.0f : 1.0f};
    for (auto row = 0u; row < 3u; ++row)
    {
        auto value = orthographic ? 0.0f : hostRows[row * 4u + 3u];
        for (auto k = 0u; k < 3u; ++k) value += hostRows[row * 4u + k] * source[k];
        camera[row] = value;
    }
    for (auto& topology : resources)
    {
        topology.surfaceRows = hostRows;
        topology.surfaceCamera = camera;
    }
}

void releaseTopologySurface(RenderingDevice& device, GpuTopologyResources& topology)
{
    for (auto* uniforms : {&topology.surfaceUniforms, &topology.surfacePublish})
    {
        if (uniforms->is_valid() && device.uniform_set_is_valid(*uniforms)) device.free_rid(*uniforms);
        *uniforms = RID{};
    }
    for (auto* resource : {&topology.surface.drawArgs, &topology.surface.vertices, &topology.surface.output})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
