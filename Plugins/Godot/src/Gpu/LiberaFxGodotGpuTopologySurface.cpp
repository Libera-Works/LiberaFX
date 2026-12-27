// #181: a GPU Ribbon Renderer with an Engine Material in Godot. Each presented frame a list of Core (#574,
// addTopologySurface) turns the built strips into triangles facing the camera, in the GPU metaball vertex layout and in the
// host scene relative to the sort anchor; the surface publish glue copies them into an RGBA32F image that the Engine
// Material reads through shaders/libera_metaball.gdshaderinc (LIBERA_METABALL_VERTEX), as a GPU metaball surface's.
// A material without that include cannot fetch the vertices: the strip shader draws the ribbon instead and Godot warns.
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "LiberaFxGodotRenderTargetLayers.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {
constexpr auto kLbDrawArgsSlot = 3u, kLbVerticesSlot = 4u; // of GpuTopologySurface.shader.json
}

auto setupTopologySurface(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, String& error) -> Result
{
    if (!pipelines.surfacePublishPipeline.is_valid()) return fail(error, "GPU ribbon surface pipelines are not ready", Result::NotReady);
    // Whole quads: six vertices each (the surface draws them as triangles).
    const auto vertices = draw.surfaceVertices - draw.surfaceVertices % 6u;
    const auto buffers = setupSurfaceBuffers(device, vertices, topology.surface, error);
    if (buffers != Result::Ok) return buffers;
    topology.surfacePublish = bindSurfacePublish(device, pipelines.surfacePublishShader, topology.surface);
    if (!topology.surfacePublish.is_valid())
        return fail(error, "Could not bind GPU ribbon surface buffers", Result::NotReady);
    return Result::Ok;
}

auto recordTopologySurfaces(RenderingDevice& device, const GpuTopologyPipelines& pipelines,
    const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& resources) -> bool
{
    static thread_local auto builder = gpu_work::Builder{};
    for (auto index = std::size_t{}; index < draws.size() && index < resources.size(); ++index)
    {
        const auto& draw = draws[index];
        auto& topology = resources[index];
        auto& surface = topology.surface;
        if (!draw.surface() || draw.publishOnly || !topology.surfacePublish.is_valid()) continue;
        auto input = gpu_work::TopologySurfaceInput{};
        std::copy(topology.surfaceRows.begin(), topology.surfaceRows.end(), &input.simToHost[0][0]);
        for (auto column = 0u; column < 4u; ++column) input.simToHost[3][column] = column == 3u ? 1.0f : 0.0f;
        std::copy(topology.surfaceCamera.begin(), topology.surfaceCamera.end(), input.camera);
        std::copy(draw.up.begin(), draw.up.end(), input.up);
        input.facing = draw.cameraFacing && !draw.crossRibbon ? 1u : 0u;
        input.crossRibbon = draw.crossRibbon;
        input.curvePieces = topology.curvePieces;
        input.segmentCapacity = topology.pointCapacity;
        // As the strip shader: Size.x x Width is as wide as a sprite of the same particle, times the basis' scale.
        input.widthToHost = topology.widthScale * std::sqrt(topology.surfaceRows[0] * topology.surfaceRows[0] +
            topology.surfaceRows[4] * topology.surfaceRows[4] + topology.surfaceRows[8] * topology.surfaceRows[8]);
        input.maxVertices = surface.maxVertices - surface.maxVertices % 6u;
        const auto module = static_cast<std::uint32_t>(gpu_work::Module::TopologySurface);
        surface.work.lend(module, kLbDrawArgsSlot, 4u * 4u, surface.drawArgs);
        surface.work.lend(module, kLbVerticesSlot, std::uint64_t{surface.maxVertices} * 64u, surface.vertices);
        builder.reset();
        if (gpu_work::addTopologySurface(builder, input, 0, 1, 2).vertices == gpu_work::kLbUnbound) continue;
        const RID given[]{topology.points, topology.segments, topology.counters};
        auto unused = RID{};
        auto list = std::int64_t{-1};
        if (!recordGpuWork(device, pipelines.programs, builder.view(), given, 3, surface.work, gpu_work::kLbUnbound, unused, &list)) return false;
        device.compute_list_add_barrier(list);
        recordSurfacePublish(device, list, pipelines.surfacePublishPipeline, topology.surfacePublish, topology.surface);
        device.compute_list_end();
    }
    return true;
}

auto attachTopologySurface(Node3D& root, const GpuTopologyDraw& draw, GpuTopologyResources& topology) -> std::uint64_t
{
    const auto engine = sprites::makeMaterial(draw.materialChoice, draw.sort.viewLayer);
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
    topology.widthScale = draw.sizeScale;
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
    if (topology.surfacePublish.is_valid() && device.uniform_set_is_valid(topology.surfacePublish)) device.free_rid(topology.surfacePublish);
    topology.surfacePublish = RID{};
    topology.surface.work.release(device);
    for (auto* resource : {&topology.surface.drawArgs, &topology.surface.vertices, &topology.surface.output})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
