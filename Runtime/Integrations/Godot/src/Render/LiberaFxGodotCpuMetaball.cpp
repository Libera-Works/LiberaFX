// CPU Metaball Renderer (docs/design/metaball-renderer.md) in Godot: the Render Graph's position,
// radius, weight and color of every particle become one Marching Cubes ArrayMesh (Core
// liberafx::metaball::BuildMesh), drawn as one RenderingServer instance with its material.
//
// Space: like the sprite and model batches, the mesh stays in the draw space (effect world under the
// Draw Matrix, else the scope's own space) and the instance transform is the draw transform (the
// coordinate basis times the Draw Matrix, else the scope node). Visibility follows the owner through
// synchronizeCpuScope. Triangles are wound as Godot front faces (clockwise) seen from outside.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "liberafx/LbMetaballMesher.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::godot_adapter {

using render_detail::readNumber;
using render_detail::readString;

// A CPU metaball renderer: its Render Graph (position, radius, weight, color), Marching Cubes settings,
// Draw Matrix rows and material: "proceduralMaterial", or an Engine Material ("materials" slot 0 with
// its "textures" and "inputs", as a sprite's), else the built-in default surface.
auto PackageRenderRenderer::readCpuMetaball(const godot::Dictionary& item, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, const std::vector<GeneratedGpuDrawTexture>* generated,
    CpuParticleDraw& draw) -> Result
{
    auto idText = godot::String{};
    auto renderGraphText = godot::String{};
    if (!readString(item, "nodeId", idText) || !parseId(idText, draw.nodeId) ||
        !readString(item, "renderGraph", renderGraphText) || renderGraphText.is_empty()) {
        return Result::InvalidBinary;
    }
    draw.nodeName = idText.utf8().get_data();
    const auto graphBytes = godot::Marshalls::get_singleton()->base64_to_raw(renderGraphText);
    if (graphBytes.is_empty() ||
        RenderGraphProgram::load(graphBytes.ptr(), static_cast<std::size_t>(graphBytes.size()), draw.renderGraph) != Result::Ok) {
        return Result::InvalidBinary;
    }
    const char* ids[] = {"position", "radius", "weight", "color"};
    const std::uint8_t widths[] = {3, 1, 1, 4};
    for (auto slot = 0u; slot < 4; ++slot) {
        const auto found = draw.renderGraph->find(ids[slot]);
        if (found < 0 || draw.renderGraph->output(static_cast<std::size_t>(found))->width != widths[slot]) {
            return Result::InvalidBinary;
        }
        draw.renderSlots[slot] = draw.renderGraph->output(static_cast<std::size_t>(found))->offset;
    }
    // The compiler checks the ranges (isoLevel and voxelSize in (0, 100], maxGridResolution 8..96).
    auto iso = 0.5, voxel = 0.1, maxRes = 48.0;
    const auto setting = [&item](const char* key, double& value) {
        return !item.has(key) || readNumber(item.get(key, godot::Variant{}), value);
    };
    if (!setting("isoLevel", iso) || !setting("voxelSize", voxel) || !setting("maxGridResolution", maxRes) ||
        iso <= 0 || iso > 100 || voxel <= 0 || voxel > 100 || maxRes < 8 || maxRes > 96 || maxRes != std::floor(maxRes))
        return Result::InvalidBinary;
    draw.metaballIsoLevel = static_cast<float>(iso);
    draw.metaballVoxelSize = static_cast<float>(voxel);
    draw.metaballMaxGridResolution = static_cast<std::int32_t>(maxRes);
    const auto rowValues = item.get("drawMatrixRowNodeIds", godot::Variant{});
    if (rowValues.get_type() != godot::Variant::NIL) {
        if (rowValues.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
        const auto rows = godot::Array(rowValues);
        if (rows.size() != 4) return Result::InvalidBinary;
        for (auto row = 0; row < 4; ++row) {
            auto id = std::array<std::uint8_t, 16>{};
            if (rows[row].get_type() != godot::Variant::STRING || !parseId(godot::String(rows[row]), id)) return Result::InvalidBinary;
            draw.drawRows.push_back(id);
        }
    }
    // The material, read like a sprite's (one surface, slot 0).
    const auto procedural = item.get("proceduralMaterial", godot::Variant{}).get_type() != godot::Variant::NIL;
    const auto engine = item.has("materials");
    if (procedural && engine) return Result::InvalidBinary;
    if (!procedural && !engine)
    {
        draw.material = sprites::MaterialChoice{};
    }
    else
    {
        auto choice = item.duplicate(false);
        choice["material"] = procedural ? "builtin:procedural-material" : "builtin:engine-material";
        const auto result = prepareSpriteMaterial(choice, textureBindings, materialBindings, draw.material);
        if (result != Result::Ok) return result;
        if (draw.material.engine.is_null() && engine) draw.material.kind = sprites::MaterialKind::Default;
    }
    draw.proceduralMaterial = draw.material.procedural;
    // Fluid 2D outputs bound to this renderer's Engine Material (the GPU payload's generatedDrawBindings).
    if (generated)
    {
        for (const auto& binding : *generated)
            if (binding.nodeId == draw.nodeId) draw.generatedTextures.push_back(binding);
    }
    if (!draw.generatedTextures.empty() && draw.material.kind != sprites::MaterialKind::Engine) return Result::InvalidBinary;
    return Result::Ok;
}

// The surface's instance (its mesh starts empty) and material: a Procedural Material's shader (its
// blend and sidedness resolved on the first update in its scope), a copy of the Engine Material with
// its textures, parameters and generated textures, or the built-in default (lit vertex colour).
auto PackageRenderRenderer::makeCpuMetaballRenderable(godot::Node3D& parent, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container, std::uint64_t instance) -> Result
{
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok) {
        return Result::InvalidBinary;
    }
    out.renderEvaluator = std::move(evaluator);
    if (draw.material.kind == sprites::MaterialKind::Procedural)
    {
        out.spriteMaterial.instantiate();
        out.spriteMaterial->set_shader(metaball_shaders::proceduralCpuShader(false, true));
        out.drawMaterial = out.spriteMaterial;
    }
    else if (draw.material.kind == sprites::MaterialKind::Engine)
    {
        out.drawMaterial = sprites::makeMaterial(draw.material);
        if (out.drawMaterial.is_null()) return Result::InvalidArgument;
        auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(out.drawMaterial.ptr());
        for (const auto& binding : draw.generatedTextures)
        {
            const auto texture = gpu_ ? gpu_->outputTexture(binding.producerNodeId, container, instance, binding.outputId)
                : godot::Ref<godot::Texture2D>{};
            if (texture.is_null() || !shaderMaterial || binding.slot != 0) return Result::InvalidArgument;
            shaderMaterial->set_shader_parameter(godot::StringName(binding.name), texture);
        }
    }
    else
    {
        out.drawMaterial = metaball_shaders::defaultCpuMaterial();
    }
    draw_order::prioritize(out.drawMaterial, draw.sort); // this renderer's own material (Global Order)
    out.metaballMesh.instantiate();
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || out.drawMaterial.is_null()) return Result::InvalidArgument;
    out.instance = OwnedRenderingRid(server->instance_create());
    if (!out.instance.isValid()) return Result::InsufficientWork;
    server->instance_set_base(out.instance.get(), out.metaballMesh->get_rid());
    auto world = worldOf(parent);
    server->instance_set_scenario(out.instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(out.instance.get(), parent.is_inside_tree() ? parent.get_global_transform() : godot::Transform3D{});
    server->instance_set_visible(out.instance.get(), false);
    server->instance_geometry_set_material_override(out.instance.get(), out.drawMaterial->get_rid());
    return Result::Ok;
}

auto PackageRenderRenderer::updateCpuMetaball(SpawnableHost& host, const SpawnableScope& scope,
    const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result
{
    constexpr auto maximumParticles = std::uint32_t{1000000}; // Native system capacity limit.
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || renderable.metaballMesh.is_null() || !renderable.instance.isValid() || !renderable.renderEvaluator ||
        !draw.renderGraph)
        return Result::InvalidBinary;
    // The draw transform, as the sprite batches: the Draw Matrix under the coordinate basis, else the scope.
    auto drawTransform = node.get_global_transform();
    if (!draw.drawRows.empty())
    {
        auto rows = std::array<std::array<double, 4>, 4>{};
        for (auto row = 0u; row < 4; ++row)
        {
            auto width = std::uint8_t{};
            const auto result = scope.kind == SpawnableScopeKind::Effect
                ? host.rootValue(draw.drawRows[row].data(), rows[row].data(), width)
                : host.childValue(scope.containerId, scope.instanceId, draw.drawRows[row].data(), rows[row].data(), width);
            if (result != Result::Ok || width != 4) return Result::InvalidValueType;
            for (const auto value : rows[row]) if (!std::isfinite(value)) return Result::NonFinite;
        }
        const auto basis = godot::Basis(godot::Vector3(rows[0][0], rows[1][0], rows[2][0]),
            godot::Vector3(rows[0][1], rows[1][1], rows[2][1]), godot::Vector3(rows[0][2], rows[1][2], rows[2][2]));
        drawTransform = godot::Transform3D(basis, godot::Vector3(rows[0][3], rows[1][3], rows[2][3]));
        const auto converted = effectToHost(host.coordinateBasis(), drawTransform, drawTransform);
        if (converted != Result::Ok) return converted;
    }
    const auto determinant = drawTransform.basis.determinant();
    if (!std::isfinite(determinant) || determinant == 0) return Result::InvalidArgument;
    // Draw order (sort-order.md): the instance sits at the sort anchor; the surface's vertices shift into it.
    const auto placement = draw_order::place(drawTransform, sortAnchor_);
    server->instance_set_transform(renderable.instance.get(), placement.instance);
    draw_order::applyInstance(renderable.instance.get(), draw.sort);
    renderable.drawWorld = drawTransform;
    renderable.hasDrawWorld = !draw.drawRows.empty();
    renderable.placed = placement.instance;
    renderable.sortShift = placement.shift;
    renderable.hasPlaced = true;
    // A Procedural Material blends and culls as it says, once its scope exists; its program binds each frame.
    const std::uint8_t* containerPtr = scope.kind == SpawnableScopeKind::Instance ? scope.containerId : nullptr;
    if (!draw.proceduralMaterial.empty())
    {
        if (!procedural_ || renderable.spriteMaterial.is_null()) return Result::InvalidBinary;
        auto blend = 0;
        auto doubleSided = true;
        if (!renderable.proceduralBlendResolved &&
            procedural_->resolveMaterialFormat(containerPtr, scope.instanceId, draw.proceduralMaterial, blend, doubleSided))
        {
            renderable.spriteMaterial->set_shader(metaball_shaders::proceduralCpuShader(blend == 1, doubleSided));
            renderable.proceduralBlendResolved = true;
        }
        if (!procedural_->bindMaterial(containerPtr, scope.instanceId, draw.proceduralMaterial, renderable.spriteMaterial))
            return Result::InvalidBinary;
    }
    auto count = std::size_t{};
    auto result = host.cpuParticleCount(scope, draw.nodeId.data(), count);
    if (result != Result::Ok) return result;
    if (count > maximumParticles) return Result::InvalidArgument;
    auto spheres = std::vector<liberafx::metaball::Sphere>{};
    if (count > 0)
    {
        const auto& graph = *draw.renderGraph;
        const auto customStride = static_cast<std::size_t>(graph.customSlotCount());
        const auto stride = static_cast<std::size_t>(graph.stride());
        renderable.renderParticles.resize(count);
        renderable.renderCustom.assign(count * customStride, 0.0);
        renderable.renderOutputs.resize(count * stride);
        for (auto first = std::size_t{}; first < count; first += 256)
        {
            const auto chunk = std::min(std::size_t{256}, count - first);
            auto written = std::size_t{};
            result = host.cpuParticleReadRender(scope, draw.nodeId.data(), first, renderable.renderParticles.data() + first, chunk,
                written, customStride ? renderable.renderCustom.data() + first * customStride : nullptr, customStride);
            if (result != Result::Ok || written != chunk) return result == Result::Ok ? Result::InvalidBinary : result;
        }
        // The Render View: the current camera in the draw space, columns Right, Up, Forward and Position.
        auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto projection = defaultHostProjection();
        auto* viewport = node.get_viewport();
        if (auto* camera = render_views::cameraFor(draw.sort.view, &node, viewport ? viewport->get_camera_3d() : nullptr)) // #128
        {
            const auto local = drawTransform.affine_inverse() * camera->get_global_transform();
            // #124: its projection with lengths in the draw space (units per Godot unit along the view's up).
            hostProjection(camera, projection);
            projection = scaledProjection(projection, local.basis.get_column(1).length());
            const godot::Vector3 columns[] = {local.basis.get_column(0).normalized(), local.basis.get_column(1).normalized(),
                -local.basis.get_column(2).normalized(), local.origin};
            for (auto column = 0; column < 4; ++column)
                for (auto row = 0; row < 3; ++row) view[row * 4 + column] = columns[column][row];
        }
        static constexpr double identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        result = renderable.renderEvaluator->setView(view.data(), projection.data());
        if (result == Result::Ok) result = renderable.renderEvaluator->setContext(identity, draw.drawScale);
        // #109: Scalability in the Render Graph follows the player's quality_tier (High when not set).
        if (result == Result::Ok) result = renderable.renderEvaluator->setQuality(host.hostQuality());
        if (result == Result::Ok) result = renderable.renderEvaluator->evaluate(renderable.renderParticles.data(), count,
            customStride ? renderable.renderCustom.data() : nullptr, customStride, renderable.renderOutputs.data());
        if (result != Result::Ok) return result;
        spheres.reserve(count);
        const auto& slots = draw.renderSlots;
        for (auto index = std::size_t{}; index < count; ++index)
        {
            const auto* row = renderable.renderOutputs.data() + index * stride;
            auto sphere = liberafx::metaball::Sphere{};
            for (auto lane = 0u; lane < 3; ++lane) sphere.position[lane] = static_cast<float>(row[slots[0] + lane]);
            sphere.radius = static_cast<float>(row[slots[1]]);
            sphere.weight = static_cast<float>(row[slots[2]]);
            for (auto lane = 0u; lane < 4; ++lane) sphere.color[lane] = static_cast<float>(row[slots[3] + lane]);
            if (!std::isfinite(sphere.position[0]) || !std::isfinite(sphere.position[1]) || !std::isfinite(sphere.position[2]) ||
                !std::isfinite(sphere.radius) || !std::isfinite(sphere.weight))
                return Result::NonFinite;
            spheres.push_back(sphere);
        }
    }
    const auto settings = liberafx::metaball::Settings{draw.metaballIsoLevel, draw.metaballVoxelSize, draw.metaballMaxGridResolution};
    const auto mesh = liberafx::metaball::BuildMesh(spheres.data(), spheres.size(), settings);
    renderable.metaballMesh->clear_surfaces();
    if (mesh.indices.empty() || mesh.indices.size() % 3 != 0) return Result::Ok;
    if (mesh.vertices.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) return Result::InsufficientWork;
    const auto vertexCount = static_cast<std::int64_t>(mesh.vertices.size());
    auto positions = godot::PackedVector3Array{};
    auto normals = godot::PackedVector3Array{};
    auto uvs = godot::PackedVector2Array{};
    auto colors = godot::PackedColorArray{};
    auto indices = godot::PackedInt32Array{};
    positions.resize(vertexCount);
    normals.resize(vertexCount);
    uvs.resize(vertexCount);
    colors.resize(vertexCount);
    indices.resize(static_cast<std::int64_t>(mesh.indices.size()));
    for (auto index = std::int64_t{}; index < vertexCount; ++index)
    {
        const auto& vertex = mesh.vertices[static_cast<std::size_t>(index)];
        positions.set(index, godot::Vector3(vertex.position[0], vertex.position[1], vertex.position[2]) + placement.shift);
        normals.set(index, godot::Vector3(vertex.normal[0], vertex.normal[1], vertex.normal[2]));
        uvs.set(index, godot::Vector2(vertex.uv[0], vertex.uv[1]));
        colors.set(index, godot::Color(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]));
    }
    // Godot's front faces are clockwise: a triangle whose (b - a) x (c - a) agrees with its outward
    // vertex normals is reversed. Godot itself reverses culling for a mirrored instance transform.
    for (auto first = std::size_t{}; first < mesh.indices.size(); first += 3)
    {
        auto a = mesh.indices[first], b = mesh.indices[first + 1], c = mesh.indices[first + 2];
        if (a >= mesh.vertices.size() || b >= mesh.vertices.size() || c >= mesh.vertices.size()) return Result::InvalidBinary;
        const auto pa = positions[a], pb = positions[b], pc = positions[c];
        if ((pb - pa).cross(pc - pa).dot(normals[a] + normals[b] + normals[c]) > 0) std::swap(b, c);
        indices.set(static_cast<std::int64_t>(first), static_cast<std::int32_t>(a));
        indices.set(static_cast<std::int64_t>(first + 1), static_cast<std::int32_t>(b));
        indices.set(static_cast<std::int64_t>(first + 2), static_cast<std::int32_t>(c));
    }
    auto arrays = godot::Array{};
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
    arrays[godot::Mesh::ARRAY_COLOR] = colors;
    arrays[godot::Mesh::ARRAY_INDEX] = indices;
    renderable.metaballMesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
    // bounds.md: the package box (Fixed) or the surface's own box grown by the padding (Auto), in the instance space.
    auto box = renderable.metaballMesh->get_aabb();
    if (renderable.bounds.present)
    {
        if (!bounds::resolve(renderable.bounds, owner_, placement.instance, box, box)) return Result::NonFinite;
        renderable.metaballMesh->set_custom_aabb(box);
        renderable.cullBox = box;
    }
    return Result::Ok;
}

auto PackageRenderRenderer::metaballStats() const -> godot::Array
{
    auto out = godot::Array{};
    const auto add = [&out](const CpuParticleRenderInstance& renderable, const godot::Node3D* node,
        const std::array<std::uint8_t, 16>* nodeId) {
        if (renderable.metaballMesh.is_null()) return;
        auto entry = godot::Dictionary{};
        if (nodeId) entry["node_id"] = uuidString(nodeId->data());
        auto vertices = std::int64_t{}, triangles = std::int64_t{}, outward = std::int64_t{};
        if (renderable.metaballMesh->get_surface_count() > 0)
        {
            const auto arrays = renderable.metaballMesh->surface_get_arrays(0);
            const auto positions = godot::PackedVector3Array(arrays[godot::Mesh::ARRAY_VERTEX]);
            const auto normals = godot::PackedVector3Array(arrays[godot::Mesh::ARRAY_NORMAL]);
            const auto indices = godot::PackedInt32Array(arrays[godot::Mesh::ARRAY_INDEX]);
            vertices = positions.size();
            triangles = indices.size() / 3;
            for (auto first = std::int64_t{}; first + 2 < indices.size(); first += 3)
            {
                const auto a = indices[first], b = indices[first + 1], c = indices[first + 2];
                const auto cross = (positions[b] - positions[a]).cross(positions[c] - positions[a]);
                if (cross.dot(normals[a] + normals[b] + normals[c]) < 0) ++outward;
            }
        }
        entry["vertices"] = vertices;
        entry["triangles"] = triangles;
        // Triangles wound as Godot front faces seen from outside (clockwise against their normals).
        entry["outward_triangles"] = outward;
        // In the draw space, as built (the mesh itself is shifted to the sort anchor, sort-order.md).
        const auto aabb = renderable.metaballMesh->get_aabb();
        entry["aabb"] = godot::AABB(aabb.position - renderable.sortShift, aabb.size);
        entry["transform"] = renderable.hasDrawWorld ? renderable.drawWorld
            : node && node->is_inside_tree() ? node->get_global_transform() : godot::Transform3D{};
        entry["material"] = renderable.drawMaterial.is_valid() ? renderable.drawMaterial->get_class() : godot::String{};
        out.push_back(entry);
    };
    for (auto index = std::size_t{}; index < rootCpuRenderables_.size(); ++index)
        add(rootCpuRenderables_[index], root_, index < rootCpuParticles_.size() ? &rootCpuParticles_[index].nodeId : nullptr);
    for (const auto& child : children_)
        for (const auto& renderable : child.cpuRenderables) add(renderable, child.node, nullptr);
    return out;
}

} // namespace liberafx::godot_adapter
