// CPU Metaball Renderer (docs/design/metaball-renderer.md) in Godot: the Render Graph's position,
// radius, weight and color of every particle become one Marching Cubes ArrayMesh (Core
// liberafx::metaball::BuildMesh), drawn as one RenderingServer instance with its material.
//
// Space: like the sprite and model batches, the mesh stays in the draw space (effect world under the
// Draw Matrix, else the scope's own space) and the instance transform is the draw transform (the
// coordinate basis times the Draw Matrix, else the scope node). Where that transform mirrors, as Godot's axes mirror the
// effect's, the vertices have the mirror in them and the instance has none. Visibility follows the owner through
// synchronizeCpuScope. Triangles are wound as Godot front faces (clockwise) seen from outside.
#include "../LiberaFxGodotSurface.h"
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "../../Host/LiberaFxGodotThreads.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"
#include <godot_cpp/classes/camera3d.hpp>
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

// A CPU metaball renderer as Core describes it (Render Graph, Marching Cubes settings, Draw Matrix rows) and its
// material: a Procedural Material or an Engine Material (slot 0 with its textures and inputs, as a sprite's). A package
// always names one (#647).
auto PackageRenderRenderer::readCpuMetaball(const draw::Draw& described, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, const std::vector<GeneratedGpuDrawTexture>* generated,
    CpuParticleDraw& draw) -> Result
{
    draw.metaball = true;
    if (const auto read = readCpuCommon(described, draw); read != Result::Ok) return read;
    draw.metaballIsoLevel = static_cast<float>(described.metaball.isoLevel);
    draw.metaballVoxelSize = static_cast<float>(described.metaball.voxelSize);
    draw.metaballMaxGridResolution = static_cast<std::int32_t>(described.metaball.maxGridResolution);
    // The material, read like a sprite's (one surface, slot 0).
    const auto procedural = described.proceduralMaterial.has_value();
    const auto engine = !described.materials.empty();
    if (procedural == engine) return Result::InvalidBinary;
    auto source = sprites::materialSource(described);
    source.material = procedural ? "builtin:procedural-material" : "builtin:engine-material";
    if (const auto result = prepareSpriteMaterial(source, textureBindings, materialBindings, draw.material); result != Result::Ok)
        return result;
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
// its textures, parameters and generated textures.
auto PackageRenderRenderer::makeCpuMetaballRenderable(godot::Node3D& parent, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
    const CpuParticleRenderInstance* first) -> Result
{
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok) {
        return Result::InvalidBinary;
    }
    out.renderEvaluator = std::move(evaluator);
    if (first)
    {
        // #300: a view's copy of first: the material holds nothing of a view, so every copy draws with one.
        out.drawMaterial = first->drawMaterial;
        out.spriteMaterial = first->spriteMaterial;
        out.proceduralBlendResolved = first->proceduralBlendResolved;
    }
    else if (draw.material.kind == sprites::MaterialKind::Procedural)
    {
        out.spriteMaterial.instantiate();
        out.spriteMaterial->set_shader(metaball_shaders::proceduralCpuShader(procedural_adapter::Blend::Alpha, true));
        out.drawMaterial = out.spriteMaterial;
    }
    else if (draw.material.kind == sprites::MaterialKind::Engine)
    {
        out.drawMaterial = sprites::makeMaterial(draw.material);
        if (out.drawMaterial.is_null()) return Result::InvalidArgument;
        auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(out.drawMaterial.ptr());
        if (metaball_shaders::declares(out.drawMaterial, "libera_metaball_cpu")) shaderMaterial->set_shader_parameter("libera_metaball_cpu", true);
        for (const auto& binding : draw.generatedTextures)
        {
            const auto texture = gpu_ ? gpu_->outputTexture(binding.producerNodeId, container, instance, binding.output)
                : godot::Ref<godot::Texture2D>{};
            if (texture.is_null() || !shaderMaterial || binding.slot != 0) return Result::InvalidArgument;
            shaderMaterial->set_shader_parameter(godot::StringName(binding.name), texture);
        }
    }
    else return Result::InvalidArgument;
    // Global Order: on this renderer's own material, or (#300) a copy shared per priority of one it does not own (a view's
    // copy has the first one's already).
    if (godot::Object::cast_to<godot::ShaderMaterial>(out.drawMaterial.ptr()))
        draw_order::prioritize(out.drawMaterial, draw.sort);
    else if (!first) out.drawMaterial = draw_order::prioritized(out.drawMaterial, draw.sort);
    out.metaballMesh.instantiate();
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || out.drawMaterial.is_null()) return Result::InvalidArgument;
    out.instance = OwnedRenderingRid(server->instance_create());
    if (!out.instance.isValid()) return Result::InsufficientWork;
    server->instance_set_base(out.instance.get(), out.metaballMesh->get_rid());
    out.setShadows(out.instance);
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
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || renderable.metaballMesh.is_null() || !renderable.instance.isValid() || !renderable.renderEvaluator ||
        !draw.renderGraph)
        return Result::InvalidBinary;
    // The draw transform, as the sprite batches: the Draw Matrix under the coordinate basis, else the scope.
    // #144 stage 5: the draw in effect space (relative to O; the scope's identity without a Draw Matrix).
    auto effectDraw = godot::Transform3D{};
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
        effectDraw = godot::Transform3D(basis, godot::Vector3(rows[0][3], rows[1][3], rows[2][3]));
    }
    // #162: the Render Graph runs in effect world (the Draw Matrix in its context), as in Unreal and Unity, and the surface
    // is built there, so radii, the voxel size and camera distances are metres whatever the owner's scale. The instance
    // carries only the basis and the Draw Matrix's position (the sort anchor); the surface is relative to that position.
    const auto drawOffset = effectDraw.origin;
    auto surfaceTransform = godot::Transform3D{};
    auto surfacePlacement = draw_order::Placement{};
    if (const auto placed = placeEffectDraw(host.coordinateBasis(), godot::Transform3D(godot::Basis(), drawOffset), surfaceTransform,
            surfacePlacement); placed != Result::Ok)
        return placed;
    // Under a mirrored instance Godot takes the front of a two-sided material for its back and turns the normals inwards:
    // its light would be black. So the vertices have the mirror in them, as the members of a model's mirrored batch.
    const auto mirrored = surfacePlacement.instance.basis.determinant() < 0;
    const auto toMesh = mirrored ? kMirror : godot::Transform3D{};
    const auto instanceTransform = surfacePlacement.instance * toMesh;
    // Draw order (sort-order.md): the instance sits at the sort anchor; the surface's vertices shift into it.
    draw_order::moveInstance(renderable.instance.get(), renderable.placed, instanceTransform);
    const auto quality = host.hostQuality(); // #146/#185 LOD view layers of a limited draw, every frame
    if (renderable.fadeKey == 0) // #249 a group's copy gets its group's cameras from updateCpuParticles
        draw_order::applyInstance(renderable.instance.get(), draw.sort, host.coordinateBasis().unitsPerMetre,
            &surfacePlacement.instance.origin,
            lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
    else draw_order::applyStackPlace(renderable.instance.get(), draw.sort, host.coordinateBasis().unitsPerMetre);
    renderable.drawWorld = surfaceTransform;
    renderable.hasDrawWorld = !draw.drawRows.empty();
    renderable.placed = instanceTransform;
    renderable.metaballMirrored = mirrored;
    renderable.sortShift = surfacePlacement.shift;
    renderable.hasPlaced = true;
    // A Procedural Material blends and culls as it says, once its scope exists; its program binds each frame.
    const std::uint8_t* containerPtr = scope.kind == SpawnableScopeKind::Instance ? scope.containerId : nullptr;
    if (!draw.proceduralMaterial.empty())
    {
        if (!procedural_ || renderable.spriteMaterial.is_null()) return Result::InvalidBinary;
        auto blend = procedural_adapter::Blend::Alpha;
        auto doubleSided = true;
        auto lodFade = false;
        if (!renderable.proceduralBlendResolved &&
            procedural_->resolveMaterialFormat(containerPtr, scope.instanceId, draw.proceduralMaterial, blend, doubleSided, &lodFade))
        {
            renderable.spriteMaterial->set_shader(metaball_shaders::proceduralCpuShader(surface::inView(blend, draw.sort.viewLayer, draw.target.adds), doubleSided, lodFade));
            renderable.proceduralBlendResolved = true;
        }
        if (!procedural_->bindMaterial(containerPtr, scope.instanceId, draw.proceduralMaterial, renderable.spriteMaterial))
            return Result::InvalidBinary;
    }
    auto count = std::size_t{};
    auto result = host.cpuParticleCount(scope, draw.systemNodeId.data(), count);
    if (result != Result::Ok) return result;
    auto spheres = std::vector<liberafx::metaball::Sphere>{};
    auto shapes = std::vector<liberafx::metaball::Shape>{}; // empty: all are balls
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
            result = host.cpuParticleReadRender(scope, draw.systemNodeId.data(), first, renderable.renderParticles.data() + first, chunk,
                written, customStride ? renderable.renderCustom.data() + first * customStride : nullptr, customStride);
            if (result != Result::Ok || written != chunk) return result == Result::Ok ? Result::InvalidBinary : result;
        }
        // The Render View: the current camera in the draw space, columns Right, Up, Forward and Position.
        auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto projection = defaultHostProjection();
        auto* viewport = node.get_viewport();
        auto* chosen = render_views::cameraFor(draw.sort.view, &node, !draw.target.slot.empty() ? render_views::effectCamera(&node) // #647
            : viewport ? viewport->get_camera_3d() : nullptr); // #128
        if (const auto id = lod_views::variantCamera(lodKey(renderable))) // #285 a surface split per camera
            if (auto* own = godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(id))) chosen = own;
        if (auto* camera = chosen)
        {
            // #144 stage 5: through the placement (instance at the sort anchor), not world coordinates far out.
            const auto local = godot::Transform3D(godot::Basis(), drawOffset - surfacePlacement.shift) *
                (surfacePlacement.instance.affine_inverse() * camera->get_global_transform());
            // #124: its projection with lengths in the draw space (units per Godot unit along the view's up).
            hostProjection(camera, projection);
            projection = scaledProjection(projection, local.basis.get_column(1).length());
            const godot::Vector3 columns[] = {local.basis.get_column(0).normalized(), local.basis.get_column(1).normalized(),
                -local.basis.get_column(2).normalized(), local.origin};
            for (auto column = 0; column < 4; ++column)
                for (auto row = 0; row < 3; ++row) view[row * 4 + column] = columns[column][row];
        }
        double context[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        for (auto row = 0; row < 3; ++row)
        {
            for (auto column = 0; column < 3; ++column) context[row * 4 + column] = effectDraw.basis.get_column(column)[row];
            context[row * 4 + 3] = effectDraw.origin[row];
        }
        result = renderable.renderEvaluator->setView(view.data(), projection.data());
        if (result == Result::Ok) result = renderable.renderEvaluator->setContext(context, draw.drawScale);
        // #109: Scalability in the Render Graph follows the player's quality_tier_override (High when not set).
        if (result == Result::Ok) result = renderable.renderEvaluator->setQuality(host.hostQuality());
        if (result == Result::Ok) result = setRenderGraphClock(*renderable.renderEvaluator, host, scope);
        if (result == Result::Ok) result = renderable.renderEvaluator->evaluate(renderable.renderParticles.data(), count,
            customStride ? renderable.renderCustom.data() : nullptr, customStride, renderable.renderOutputs.data());
        if (result != Result::Ok) return result;
        spheres.reserve(count);
        const auto& slots = draw.renderSlots;
        for (auto index = std::size_t{}; index < count; ++index)
        {
            const auto* row = renderable.renderOutputs.data() + index * stride;
            auto sphere = liberafx::metaball::Sphere{};
            // Effect world, relative to the Draw Matrix's position (the instance's frame).
            for (auto lane = 0u; lane < 3; ++lane) sphere.position[lane] = static_cast<float>(row[slots[0] + lane] - drawOffset[lane]);
            sphere.radius = static_cast<float>(row[slots[1]]);
            sphere.weight = static_cast<float>(row[slots[2]]);
            for (auto lane = 0u; lane < 4; ++lane) sphere.color[lane] = static_cast<float>(row[slots[3] + lane]);
            if (!std::isfinite(sphere.position[0]) || !std::isfinite(sphere.position[1]) || !std::isfinite(sphere.position[2]) ||
                !std::isfinite(sphere.radius) || !std::isfinite(sphere.weight))
                return Result::NonFinite;
            spheres.push_back(sphere);
            if (slots[4] != 0) shapes.push_back(liberafx::metaball::ShapeAt(row + slots[4]));
        }
    }
    const auto settings = liberafx::metaball::Settings{draw.metaballIsoLevel, draw.metaballVoxelSize, draw.metaballMaxGridResolution};
    // bounds.md: the package box (Fixed) or the surface's own box grown by the padding (Auto), in the instance space.
    const auto boundSurface = [&] {
        renderable.cullBox = {}; // an empty surface is always built: it may appear anywhere
        if (!renderable.bounds.present || renderable.metaballMesh->get_surface_count() == 0) return Result::Ok;
        auto box = renderable.metaballMesh->get_aabb();
        if (!bounds::resolve(renderable.bounds, owner_, instanceTransform, box, box)) return Result::NonFinite;
        if (renderable.metaballMesh->get_custom_aabb() != box) renderable.metaballMesh->set_custom_aabb(box);
        renderable.cullBox = box;
        return Result::Ok;
    };
    const auto* shaped = shapes.empty() ? nullptr : shapes.data();
    // #492: balls at rest keep their surface. The vertices also have the shift of the sort anchor and the mirror in them.
    const double place[] = {surfacePlacement.shift.x, surfacePlacement.shift.y, surfacePlacement.shift.z, mirrored ? 1.0 : 0.0};
    if (!renderable.metaballMemory.mustBuild(spheres.data(), spheres.size(), settings, place, std::size(place), shaped))
        return boundSurface();
    // #499: another renderer of the scope with the same surface (colour and Distortion of one system) lends its mesh. A mesh
    // that another one draws is never written again: its owner takes a new one. The culling box is on the mesh.
    const auto show = [&](const godot::Ref<godot::ArrayMesh>& surface) {
        renderable.metaballMesh = surface;
        server->instance_set_base(renderable.instance.get(), surface->get_rid());
    };
    if (scopeCpuRenderables_)
        for (const auto& other : *scopeCpuRenderables_)
            if (&other != &renderable && other.metaballMesh.is_valid() && renderable.metaballMemory.sameAs(other.metaballMemory) &&
                other.bounds == renderable.bounds && other.placed == renderable.placed)
            {
                show(other.metaballMesh);
                renderable.metaballMemory.built();
                return boundSurface();
            }
    if (renderable.metaballMesh->get_reference_count() > 1)
    {
        auto own = godot::Ref<godot::ArrayMesh>{};
        own.instantiate();
        show(own);
    }
    const auto mesh = liberafx::metaball::BuildMesh(spheres.data(), spheres.size(), settings, godotThreads(), shaped);
    ++renderable.metaballBuilds;
    renderable.metaballMesh->clear_surfaces();
    if (mesh.indices.empty() || mesh.indices.size() % 3 != 0)
    {
        renderable.metaballMemory.built();
        return boundSurface();
    }
    if (mesh.vertices.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) return Result::InsufficientWork;
    const auto vertexCount = static_cast<std::int64_t>(mesh.vertices.size());
    auto positions = godot::PackedVector3Array{};
    auto normals = godot::PackedVector3Array{};
    auto uvs = godot::PackedVector2Array{};
    auto colors = godot::PackedColorArray{}; // Godot makes 8 bits from 0 to 1 of it, for materials without a shader
    auto exact = godot::PackedByteArray{};   // #567: the colour as half floats, which shaders read as CUSTOM0
    auto indices = godot::PackedInt32Array{};
    positions.resize(vertexCount);
    normals.resize(vertexCount);
    uvs.resize(vertexCount);
    colors.resize(vertexCount);
    exact.resize(vertexCount * 8);
    indices.resize(static_cast<std::int64_t>(mesh.indices.size()));
    // #486: one engine call an array and update. PackedArray::set and operator[] are one for each element.
    auto* positionData = positions.ptrw();
    auto* normalData = normals.ptrw();
    auto* uvData = uvs.ptrw();
    auto* colorData = colors.ptrw();
    auto* exactData = reinterpret_cast<std::uint16_t*>(exact.ptrw());
    auto* indexData = indices.ptrw();
    for (auto index = std::int64_t{}; index < vertexCount; ++index)
    {
        const auto& vertex = mesh.vertices[static_cast<std::size_t>(index)];
        positionData[index] = toMesh.basis.xform(godot::Vector3(vertex.position[0], vertex.position[1], vertex.position[2]) + surfacePlacement.shift);
        normalData[index] = toMesh.basis.xform(godot::Vector3(vertex.normal[0], vertex.normal[1], vertex.normal[2]));
        uvData[index] = godot::Vector2(vertex.uv[0], vertex.uv[1]);
        colorData[index] = godot::Color(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]);
        for (auto lane = 0; lane < 4; ++lane) exactData[index * 4 + lane] = godot::Math::make_half_float(std::clamp(vertex.color[lane], -65504.0f, 65504.0f));
    }
    // Godot's front faces are clockwise: a triangle whose (b - a) x (c - a) agrees with its outward
    // vertex normals is reversed.
    for (auto first = std::size_t{}; first < mesh.indices.size(); first += 3)
    {
        auto a = mesh.indices[first], b = mesh.indices[first + 1], c = mesh.indices[first + 2];
        if (a >= mesh.vertices.size() || b >= mesh.vertices.size() || c >= mesh.vertices.size()) return Result::InvalidBinary;
        const auto pa = positionData[a], pb = positionData[b], pc = positionData[c];
        if ((pb - pa).cross(pc - pa).dot(normalData[a] + normalData[b] + normalData[c]) > 0) std::swap(b, c);
        indexData[first] = static_cast<std::int32_t>(a);
        indexData[first + 1] = static_cast<std::int32_t>(b);
        indexData[first + 2] = static_cast<std::int32_t>(c);
    }
    auto arrays = godot::Array{};
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
    arrays[godot::Mesh::ARRAY_COLOR] = colors;
    arrays[godot::Mesh::ARRAY_CUSTOM0] = exact;
    arrays[godot::Mesh::ARRAY_INDEX] = indices;
    renderable.metaballMesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {}, godot::Dictionary{},
        static_cast<std::int64_t>(godot::Mesh::ARRAY_CUSTOM_RGBA_HALF) << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT);
    renderable.metaballMemory.built();
    return boundSurface();
}

auto PackageRenderRenderer::metaballStats() const -> godot::Array
{
    auto out = godot::Array{};
    const auto add = [&out](const CpuParticleRenderInstance& renderable, const godot::Node3D* node,
        const CpuParticleDraw* draw) {
        if (renderable.metaballMesh.is_null()) return;
        auto entry = godot::Dictionary{};
        if (draw)
        {
            entry["node_id"] = uuidString(draw->nodeId.data());
            entry["system_node_id"] = uuidString(draw->systemNodeId.data());
        }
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
        entry["builds"] = renderable.metaballBuilds;
        entry["triangles"] = triangles;
        // Triangles wound as Godot front faces seen from outside (clockwise against their normals).
        entry["outward_triangles"] = outward;
        // In the draw space, as built (the mesh itself is shifted to the sort anchor, sort-order.md, and mirrored).
        const auto built = renderable.metaballMesh->get_aabb();
        const auto aabb = renderable.metaballMirrored ? kMirror.xform(built) : built;
        entry["aabb"] = godot::AABB(aabb.position - renderable.sortShift, aabb.size);
        entry["transform"] = renderable.hasDrawWorld ? renderable.drawWorld
            : node && node->is_inside_tree() ? node->get_global_transform() : godot::Transform3D{};
        entry["material"] = renderable.drawMaterial.is_valid() ? renderable.drawMaterial->get_class() : godot::String{};
        out.push_back(entry);
    };
    for (auto index = std::size_t{}; index < rootCpuRenderables_.size(); ++index)
        add(rootCpuRenderables_[index], root_, index < draws_->rootCpuParticles.size() ? &draws_->rootCpuParticles[index] : nullptr);
    for (const auto& child : children_)
        for (const auto& renderable : child.cpuRenderables) add(renderable, child.node, nullptr);
    return out;
}

} // namespace liberafx::godot_adapter
