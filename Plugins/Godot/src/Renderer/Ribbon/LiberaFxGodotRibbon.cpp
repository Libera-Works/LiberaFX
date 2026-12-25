#include "LiberaFxGodotRibbon.h"
#include "LiberaColorInclude.h"
#include "LiberaFxGodotSurface.h"
#include "LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotCameraProjection.h"
#include "liberafx/engine/Renderer/LbRibbonParticleValues.h"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter {
namespace {
// #223 the built-in ribbon shader, one a texture-repeat choice. A ribbon vertex carries its exact
// colour (HDR: brighter than white) in CUSTOM0 as four floats; COLOR holds the same colour clamped to 8 bits.
// The code of the built-in ribbon shader. Each renderer owns its Shader: a static cache would outlive the
// RenderingServer and leak its RID at exit.
auto builtInRibbonShaderCode(bool repeat, bool slotAdds) -> godot::String
{
    const auto adds = surface::inView(surface::Blend::Alpha, 0, slotAdds);
    return godot::String("shader_type spatial;\n") +
            (slotAdds ? "render_mode unshaded, cull_disabled" + surface::renderModes(adds) + ";\n" + surface::defines(adds)
                : "render_mode unshaded, depth_draw_opaque, blend_mix, cull_disabled;\n" + godot::String::utf8(color_include::include)) +
            "uniform sampler2D albedo_texture : source_color, filter_linear_mipmap, " +
            (repeat ? "repeat_enable" : "repeat_disable") + ";\n" +
            "varying vec4 ribbon_color;\n" +
            "void vertex() { ribbon_color = CUSTOM0; }\n" +
            "void fragment() {\n" +
            "    vec4 albedo = texture(albedo_texture, UV);\n" +
            (slotAdds ? "    LIBERA_LIGHT(LiberaLinear(albedo.rgb) * ribbon_color.rgb, clamp(albedo.a * ribbon_color.a, 0.0, 1.0))\n"
                : "    ALBEDO = LiberaOutput(LiberaLinear(albedo.rgb) * ribbon_color.rgb);\n"
                  "    ALPHA = albedo.a * ribbon_color.a;\n") +
            "}\n";
}
}

RibbonRenderer::RibbonRenderer(const ribbon_adapter::Definition& definition)
    : definition_(definition), geometry_(definition)
{
}

auto RibbonRenderer::prepare(const ribbon_adapter::Definition& described,
    const godot::Ref<godot::Texture2D>& texture, ribbon_adapter::Definition& definition,
    godot::String& error) -> bool
{
    // Core read and validated the description (draw::describeRender); Godot needs its main thread and a texture.
    if (!godot::Thread::is_main_thread() || !texture.is_valid() || !ribbon_adapter::validate(described))
    {
        error = "Ribbon descriptor or texture binding is invalid.";
        return false;
    }
    definition = described;
    return true;
}

auto RibbonRenderer::create(godot::Node3D& scope,
    const ribbon_adapter::Definition& definition, const godot::Ref<godot::Texture2D>& texture,
    std::unique_ptr<RibbonRenderer>& output, godot::String& error,
    const godot::Ref<godot::Material>& hostMaterial, bool slotAdds) -> bool
{
    if (!godot::Thread::is_main_thread() || (!texture.is_valid() && hostMaterial.is_null()) ||
        !ribbon_adapter::validate(definition))
    {
        error = "Ribbon definition or texture is invalid.";
        return false;
    }
    auto instance = std::unique_ptr<RibbonRenderer>(new RibbonRenderer(definition));
    instance->mesh_.instantiate();
    if (hostMaterial.is_valid())
    {
        auto duplicated = hostMaterial->duplicate();
        instance->hostMaterial_ = godot::Ref<godot::Material>(duplicated);
        if (instance->hostMaterial_.is_null())
        {
            instance->hostMaterial_ = hostMaterial;
        }
    }
    else
    {
        instance->material_.instantiate();
    }
    if (instance->mesh_.is_null() || (instance->material_.is_null() && instance->hostMaterial_.is_null())) {
        error = "Godot could not allocate Ribbon rendering resources.";
        return false;
    }
    if (instance->material_.is_valid())
    {
        instance->shader_.instantiate();
        instance->shader_->set_code(builtInRibbonShaderCode(definition.options.uvMode == LIBERA_RIBBON_UV_TILE ||
            definition.options.uvMode == LIBERA_RIBBON_UV_TILE_WORLD, slotAdds));
        instance->material_->set_shader(instance->shader_);
        instance->material_->set_shader_parameter("albedo_texture", texture);
    }
    // Particle and Field topologies produce a varying strip count: start small, grow in update().
    auto maximumPoints = definition.particles ? 128u : definition.history ? definition.capacity
        : static_cast<std::uint32_t>(definition.points.size());
    // Two vertices a point, or four a segment when each has values of its own (#341).
    instance->reserve(maximumPoints * (instance->valued() ? 4 : 2), (maximumPoints - 1) * 6);
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) {
        error = "Godot RenderingServer is unavailable.";
        return false;
    }
    instance->instance_ = OwnedRenderingRid(server->instance_create());
    if (!instance->instance_.isValid()) {
        error = "Godot could not create a Ribbon rendering instance.";
        return false;
    }
    server->instance_set_base(instance->instance_.get(), instance->mesh_->get_rid());
    auto world = worldOf(scope);
    server->instance_set_scenario(instance->instance_.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(instance->instance_.get(), scope.get_global_transform());
    // As every other renderer. A ribbon changes in each frame: as a shadow caster it made Godot draw the shadow map of every
    // lamp near it again in each frame (#476).
    server->instance_geometry_set_cast_shadows_setting(instance->instance_.get(), godot::RenderingServer::SHADOW_CASTING_SETTING_OFF);
    server->instance_set_visible(instance->instance_.get(), false);
    output = std::move(instance);
    return true;
}

void RibbonRenderer::reserve(std::uint32_t vertices, std::uint32_t indices)
{
    maxVertices_ = vertices;
    maxIndices_ = indices;
    // The dynamic surface has a fixed size: a new one is made at the next upload.
    if (surfaceInitialized_) mesh_->clear_surfaces();
    surfaceInitialized_ = false;
    vertexBytes_.clear();
    attributeBytes_.clear();
    indexBytes_.clear();
    writtenVertices_ = writtenIndices_ = 0;
}

auto RibbonRenderer::initializeSurface(godot::String& error) -> bool
{
    auto arrays = godot::Array{};
    arrays.resize(godot::Mesh::ARRAY_MAX);
    // Only the format and the size count here: updateSurface writes what is drawn.
    const auto zeros = [](auto array, std::uint32_t count) {
        array.resize(count);
        std::memset(static_cast<void*>(array.ptrw()), 0, static_cast<std::size_t>(count) * sizeof(*array.ptr()));
        return array;
    };
    arrays[godot::Mesh::ARRAY_VERTEX] = zeros(godot::PackedVector3Array{}, maxVertices_);
    arrays[godot::Mesh::ARRAY_TEX_UV] = zeros(godot::PackedVector2Array{}, maxVertices_);
    if (valued()) arrays[godot::Mesh::ARRAY_TEX_UV2] = zeros(godot::PackedVector2Array{}, maxVertices_);
    arrays[godot::Mesh::ARRAY_COLOR] = zeros(godot::PackedColorArray{}, maxVertices_);
    arrays[godot::Mesh::ARRAY_CUSTOM0] = zeros(godot::PackedFloat32Array{}, maxVertices_ * 4); // #223 the exact colour
    if (withNormals_) arrays[godot::Mesh::ARRAY_CUSTOM1] = zeros(godot::PackedFloat32Array{}, maxVertices_ * 3);
    arrays[godot::Mesh::ARRAY_INDEX] = zeros(godot::PackedInt32Array{}, maxIndices_);
    mesh_->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {},
        godot::Dictionary{}, godot::Mesh::ARRAY_FLAG_USE_DYNAMIC_UPDATE |
            ribbon_material::customFormat(withNormals_));
    if (mesh_->get_surface_count() != 1) {
        error = "Godot could not create the Ribbon dynamic mesh surface.";
        return false;
    }
    mesh_->surface_set_material(0, hostMaterial_.is_valid()
        ? hostMaterial_
        : godot::Ref<godot::Material>(material_));
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) {
        error = "Godot RenderingServer is unavailable.";
        return false;
    }
    const auto meshFormat = mesh_->surface_get_format(0);
    const auto serverFormat = godot::BitField<godot::RenderingServer::ArrayFormat>(
        static_cast<std::int64_t>(meshFormat));
    vertexStride_ = server->mesh_surface_get_format_vertex_stride(serverFormat,
        static_cast<std::int32_t>(maxVertices_));
    attributeStride_ = server->mesh_surface_get_format_attribute_stride(serverFormat,
        static_cast<std::int32_t>(maxVertices_));
    indexStride_ = server->mesh_surface_get_format_index_stride(serverFormat,
        static_cast<std::int32_t>(maxVertices_));
    vertexOffset_ = server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_VERTEX);
    uvOffset_ = server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_TEX_UV);
    if (valued()) segmentOffset_ = server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_TEX_UV2);
    colorOffset_ = server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_COLOR);
    customOffset_ = server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_CUSTOM0);
    normalOffset_ = withNormals_ ? server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_CUSTOM1) : 0u;
    if (vertexStride_ == 0 || attributeStride_ == 0 ||
        (indexStride_ != 2 && indexStride_ != 4) ||
        vertexOffset_ + sizeof(godot::Vector3) > vertexStride_ ||
        uvOffset_ + sizeof(godot::Vector2) > attributeStride_ || segmentOffset_ + sizeof(godot::Vector2) > attributeStride_ ||
        colorOffset_ + 4 > attributeStride_ || customOffset_ + 4 * sizeof(float) > attributeStride_ ||
        normalOffset_ + 3 * sizeof(float) > attributeStride_) {
        error = "Godot returned an unsupported Ribbon mesh format.";
        return false;
    }
    vertexBytes_.resize(static_cast<std::int64_t>(vertexStride_) * maxVertices_);
    attributeBytes_.resize(static_cast<std::int64_t>(attributeStride_) * maxVertices_);
    indexBytes_.resize(static_cast<std::int64_t>(indexStride_) * maxIndices_);
    if (vertexBytes_.size() != static_cast<std::int64_t>(vertexStride_) * maxVertices_ ||
        attributeBytes_.size() != static_cast<std::int64_t>(attributeStride_) * maxVertices_ ||
        indexBytes_.size() != static_cast<std::int64_t>(indexStride_) * maxIndices_) {
        error = "Godot could not allocate Ribbon upload buffers.";
        return false;
    }
    vertexBytes_.fill(0);
    attributeBytes_.fill(0);
    indexBytes_.fill(0);
    surfaceInitialized_ = true;
    return true;
}

// The first strip of geometry_ into the surface: written once, straight into the bytes the engine takes, and only as far as this frame
// or the one before used it (#487). What is left of the frame before becomes 0: triangles whose three corners are vertex 0, which have
// no area. bounds: the box of the vertices.
auto RibbonRenderer::updateSurface(godot::AABB& bounds, godot::String& error) -> bool
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !surfaceInitialized_) {
        error = "Ribbon dynamic mesh surface is unavailable.";
        return false;
    }
    const auto counts = geometry_.counts();
    auto* vertexData = vertexBytes_.ptrw();
    auto* attributeData = attributeBytes_.ptrw();
    auto* indexData = indexBytes_.ptrw();
    const auto& material = geometry_.materialRows();
    const auto* segments = valued() && material.rows.size() >= std::size_t{counts.vertices} * 2 ? material.rows.data() : nullptr;
    const auto* normals = withNormals_ && geometry_.surfaceNormals().size() >= std::size_t{counts.vertices} * 3 ? geometry_.surfaceNormals().data() : nullptr;
    const auto packColor = [](float value) { return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f); };
    auto minimum = godot::Vector3{}, maximum = godot::Vector3{};
    for (auto index = 0u; index < counts.vertices; ++index) {
        const auto& v = geometry_.vertices()[index];
        const auto vertex = godot::Vector3(v.x, v.y, v.z) + sortShift_;
        minimum = index == 0 ? vertex : minimum.min(vertex);
        maximum = index == 0 ? vertex : maximum.max(vertex);
        std::memcpy(vertexData + static_cast<std::size_t>(index) * vertexStride_ + vertexOffset_, &vertex, sizeof(vertex));
        auto* attributes = attributeData + static_cast<std::size_t>(index) * attributeStride_;
        const float uv[2] = {v.u, v.v}, exact[4] = {v.r, v.g, v.b, v.a};
        std::memcpy(attributes + uvOffset_, uv, sizeof(uv));
        if (segments) std::memcpy(attributes + segmentOffset_, segments + std::size_t{index} * 2, sizeof(uv));
        else if (valued()) std::memset(attributes + segmentOffset_, 0, sizeof(uv));
        for (auto lane = 0u; lane < 4u; ++lane) attributes[colorOffset_ + lane] = packColor(exact[lane]);
        std::memcpy(attributes + customOffset_, exact, sizeof(exact));
        if (normals) std::memcpy(attributes + normalOffset_, normals + std::size_t{index} * 3, 3 * sizeof(float));
    }
    bounds = godot::AABB(minimum, maximum - minimum);
    for (auto index = 0u; index < counts.indices; ++index) {
        const auto meshIndex = geometry_.indices()[godotCorner(index)];
        const auto compactIndex = static_cast<std::uint16_t>(meshIndex);
        auto* target = indexData + static_cast<std::size_t>(index) * indexStride_;
        if (indexStride_ == 2) std::memcpy(target, &compactIndex, sizeof(compactIndex));
        else std::memcpy(target, &meshIndex, sizeof(meshIndex));
    }
    // Clears what the frame before used beyond this one; gives the bytes to send, whole words.
    const auto used = [](godot::PackedByteArray& bytes, std::uint32_t now, std::uint32_t before, std::uint32_t stride) {
        if (before > now) std::memset(bytes.ptrw() + std::size_t{now} * stride, 0, std::size_t{before - now} * stride);
        const auto size = std::min<std::int64_t>((static_cast<std::int64_t>(std::max(now, before)) * stride + 3) / 4 * 4, bytes.size());
        return size == bytes.size() ? bytes : bytes.slice(0, size);
    };
    server->mesh_surface_update_vertex_region(mesh_->get_rid(), 0, 0, used(vertexBytes_, counts.vertices, writtenVertices_, vertexStride_));
    server->mesh_surface_update_attribute_region(mesh_->get_rid(), 0, 0, used(attributeBytes_, counts.vertices, writtenVertices_, attributeStride_));
    server->mesh_surface_update_index_region(mesh_->get_rid(), 0, 0, used(indexBytes_, counts.indices, writtenIndices_, indexStride_));
    writtenVertices_ = counts.vertices;
    writtenIndices_ = counts.indices;
    return true;
}

RibbonRenderer::~RibbonRenderer()
{
    lod_views::forget(static_cast<std::uint64_t>(instance_.get().get_id()));
    viewVariants_.clear();
    instance_.reset();
}

void RibbonRenderer::setTexture(const godot::Ref<godot::Texture2D>& texture)
{
    if (!texture.is_valid())
    {
        return;
    }
    if (material_.is_valid())
    {
        material_->set_shader_parameter("albedo_texture", texture);
    }
}

auto RibbonRenderer::useProcedural(procedural_adapter::Blend blend, bool doubleSided, bool lodFade, bool normal)
    -> const godot::Ref<godot::ShaderMaterial>&
{
    if (material_.is_null()) return material_;
    if (withNormals_ != normal)
    {
        withNormals_ = normal;
        geometry_.setSurfaceNormals(normal);
        reserve(maxVertices_, maxIndices_); // another vertex format
    }
    if (const auto shader = ribbon_material::cpuShader(blend, doubleSided, lodFade, valued(), withNormals_); material_->get_shader() != shader)
    {
        material_->set_shader(shader);
        ribbon_material::bindRepeat(*material_.ptr(), definition_.options.uvMode);
    }
    return material_;
}

void RibbonRenderer::setShaderParameter(const godot::StringName& name, const godot::Variant& value)
{
    if (auto shaderMat = godot::Ref<godot::ShaderMaterial>(hostMaterial_); shaderMat.is_valid())
    {
        shaderMat->set_shader_parameter(name, value);
    }
}

void RibbonRenderer::setSort(const draw_order::Key& key, double unitsPerMetre)
{
    sortKey_ = key;
    sortUnitsPerMetre_ = unitsPerMetre;
    draw_order::applyInstance(instance_.get(), key, unitsPerMetre);
    draw_order::prioritize(material_, key);
    hostMaterial_ = draw_order::prioritized(hostMaterial_, key);
}

void RibbonRenderer::synchronize(godot::Node3D& scope, bool enabled, bool exiting)
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !instance_.isValid()) {
        return;
    }
    if (exiting || !scope.is_inside_tree()) {
        server->instance_set_visible(instance_.get(), false);
        server->instance_set_scenario(instance_.get(), godot::RID{});
        for (auto& variant : viewVariants_) {
            server->instance_set_visible(variant->instance.get(), false);
            server->instance_set_scenario(variant->instance.get(), godot::RID{});
        }
        return;
    }
    auto world = worldOf(scope);
    server->instance_set_scenario(instance_.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(instance_.get(), hasPlaced_ ? placed_ : scope.get_global_transform());
    server->instance_set_visible(instance_.get(), enabled && hasGeometry_ && scope.is_visible_in_tree());
    for (auto& variant : viewVariants_)
    {
        server->instance_set_scenario(variant->instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
        server->instance_set_transform(variant->instance.get(), hasPlaced_ ? placed_ : scope.get_global_transform());
        server->instance_set_visible(variant->instance.get(),
            enabled && hasGeometry_ && (variant->mesh.is_null() || variant->data.counts.indices != 0) && scope.is_visible_in_tree());
    }
}

void RibbonRenderer::configureTopology(const SpawnableHost& host)
{
    topologyConfigured_ = true;
    if (!definition_.particles || host.topologyBackend() != TopologyBackend::ComputeOnly) return;
    geometry_.setTopologyBackend(LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY);
    auto compute = std::make_unique<TopologyCompute>();
    if (!compute->available()) return; // Compatibility renderer: the CPU, reported as NoCompute
    auto* executor = compute.get();
    topologyCompute_ = std::move(compute);
    geometry_.setTopologyCompute([executor](const LiberaTopologyComputeFrame& frame, LiberaTopologyComputeReadback& readback) {
        return executor->run(frame, readback);
    });
}

void RibbonRenderer::appendVertexFloats(godot::PackedFloat32Array& output) const
{
    if (!hasGeometry_) return;
    const auto count = geometry_.counts().vertices;
    const auto* floats = reinterpret_cast<const float*>(geometry_.vertices().data());
    const auto total = static_cast<std::int64_t>(count) * static_cast<std::int64_t>(sizeof(geometry_.vertices()[0]) / sizeof(float));
    const auto start = output.size();
    output.resize(start + total);
    for (auto index = std::int64_t{}; index < total; ++index) output.set(start + index, floats[index]);
}

auto RibbonRenderer::update(godot::Node3D& scope, SpawnableHost& host, const std::uint8_t* container,
    std::uint64_t instance, double time, godot::Camera3D* camera,
    ribbon_adapter::HistoryScope& history, const Gate& gate, godot::String& error) -> bool
{
    if (!godot::Thread::is_main_thread()) {
        error = "Ribbon update must run on the Godot main thread.";
        return false;
    }
    if (!instance_.isValid()) {
        error = "Ribbon RenderingServer instance is unavailable.";
        return false;
    }
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) {
        error = "Godot RenderingServer is unavailable.";
        return false;
    }
    auto world = worldOf(scope);
    server->instance_set_scenario(instance_.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    const auto scopeTransform = scope.get_global_transform();
    // Draw order (sort-order.md): the instance sits at the sort anchor; the strip's vertices shift into it.
    const auto placement = hasScopeRelative_ ? draw_order::placeRelative(scopeRelative_, sortAnchor_)
                                             : draw_order::place(scopeTransform, sortAnchor_);
    server->instance_set_transform(instance_.get(), placement.instance);
    auto lodMask = draw_order::kLbUnmanagedMask;
    if (sortKey_.levels.table) // #146/#185 LOD view layers of a limited ribbon, every frame
    {
        materialFades_ = sortKey_.framebuffer && sortKey_.levels.entry >= 0 &&
            lod_fade_material::reads(hostMaterial_.is_valid() ? hostMaterial_ : godot::Ref<godot::Material>(material_));
        if (materialFades_) // marked before its cameras are grouped
        {
            lod_views::markFades(static_cast<std::uint64_t>(instance_.get().get_id()));
            if (!perCamera()) lod_views::splitsByFade(static_cast<std::uint64_t>(instance_.get().get_id()));
        }
        const auto quality = host.hostQuality();
        lodMask = draw_order::applyInstance(instance_.get(), sortKey_, sortUnitsPerMetre_, &placement.instance.origin,
            lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)));
    }
    const auto groups = beginViews(lodMask);
    placed_ = placement.instance;
    sortShift_ = placement.shift;
    hasPlaced_ = true;
    server->instance_set_visible(instance_.get(), scope.is_visible_in_tree());
    // #285: a ribbon split per camera builds its own strip for the first one; else the Render View's camera.
    if (perCamera() && buildsMesh_)
    {
        const lod_views::ScopedVariant scoped(0);
        if (const auto id = lod_views::variantCamera(static_cast<std::uint64_t>(instance_.get().get_id())))
            if (auto* own = godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(id))) camera = own;
    }
    // #422: a ribbon that faces the camera builds no strip while there is none. Its Trail history and topology go on.
    if (definition_.options.facing == 1 && !camera)
    {
        buildsMesh_ = false;
        geometry_.setBuildMesh(false);
    }
    const auto built = gate(cullBounds(), placed_, hasGeometry_, !buildsMesh_);
    if (buildsMesh_ && !built) geometry_.setBuildMesh(false);
    auto ribbonView = ribbon_adapter::Camera{};
    if (!ribbonCamera(host, scopeTransform, camera, ribbonView, error)) return false;
    const auto read = [&host, container, instance](const ribbon_adapter::Id& source,
        double* values, std::uint8_t& width) -> LiberaResult {
        const auto result = container ? host.childValue(container, instance, source.data(), values, width)
                                      : host.rootValue(source.data(), values, width);
        if (result == Result::ArithmeticOverflow)
        {
            return LIBERA_ARITHMETIC_OVERFLOW;
        }
        return static_cast<LiberaResult>(result);
    };
    auto readScope = SpawnableScope{};
    if (container) {
        readScope.kind = SpawnableScopeKind::Instance;
        std::memcpy(readScope.containerId, container, sizeof(readScope.containerId));
        readScope.instanceId = instance;
    }
    // W3-2 / W4: live particles of the draw's CPU particle system, or what its Field captured.
    const auto readParticles = definition_.particles
        ? ribbon_adapter::ReadParticles([this, &host, &readScope](std::uint32_t first, LiberaCpuParticleSnapshot* output,
              std::uint32_t capacity, std::uint32_t& written) -> LiberaResult {
              static_assert(sizeof(LiberaCpuParticleSnapshot) == sizeof(CpuParticleSnapshot));
              auto* snapshots = reinterpret_cast<CpuParticleSnapshot*>(output);
              auto count = std::size_t{};
              const auto result = definition_.field >= 0
                  ? host.cpuFieldRead(readScope, static_cast<std::size_t>(definition_.field), first, snapshots, nullptr,
                        capacity, count)
                  : host.cpuParticleRead(readScope, definition_.source.data(), first, snapshots, nullptr, capacity, count);
              written = static_cast<std::uint32_t>(count);
              return static_cast<LiberaResult>(result);
          })
        : ribbon_adapter::ReadParticles{};
    // #193: the links a Constraint broke in those particles or that Point Set; the ribbon tears there.
    const auto readBrokenLinks = [this, &host, &readScope](std::vector<std::uint64_t>& pairs) -> LiberaResult {
        return static_cast<LiberaResult>(host.cpuBrokenLinks(readScope, definition_.source.data(), definition_.field, definition_.tear, pairs));
    };
    // #479 Surface Edges: the edges of the Point Set that the topology's lines follow.
    const auto readSurface = [this, &host, &readScope](std::shared_ptr<const point_set::SurfaceEdges>& edges) -> LiberaResult {
        return static_cast<LiberaResult>(host.cpuSurfaceEdges(readScope, static_cast<std::size_t>(definition_.surface), edges));
    };
    const auto readValues = definition_.valueFloats() != 0 // the material's (#341) and the Render Graph's (#494)
        ? ribbon_adapter::ReadParticleValues([this, &host, &readScope](std::uint32_t first, float* output, std::uint32_t capacity,
              std::uint32_t& written) -> LiberaResult {
              return static_cast<LiberaResult>(ribbon_adapter::readRibbonParticleValues(host, readScope, definition_, first, output, capacity, written));
          })
        : ribbon_adapter::ReadParticleValues{};
    // #109: Scalability in the ribbon's Render Graph follows the player's quality_tier_override (High when not set).
    geometry_.setQuality(host.hostQuality());
    if (!topologyConfigured_) configureTopology(host);
    const auto result = geometry_.update(definition_, history, read, time, ribbonView, readParticles, readValues, readBrokenLinks,
        readSurface);
    // #88: say once when a ComputeOnly topology runs on the CPU, and why.
    if (const auto fallback = geometry_.topologyStatus().fallback; fallback != lastTopologyFallback_)
    {
        lastTopologyFallback_ = fallback;
        if (fallback != LIBERA_TOPOLOGY_FALLBACK_NONE)
            godot::UtilityFunctions::push_warning(godot::String("Libera Ribbon renderer: ComputeOnly topology runs on the CPU (") +
                libera_topology_fallback_name(fallback) + ").");
    }
    if (result != LIBERA_OK)
    {
        error = godot::String("Ribbon native evaluation failed: ") + godot::String::num_int64(result);
        return false;
    }
    if (buildsMesh_ && !built) return true; // unseen: the last strip stays, so that Godot and the gate find it again
    const auto counts = geometry_.counts();
    if (definition_.particles && (counts.vertices > maxVertices_ || counts.indices > maxIndices_))
        reserve(std::max(counts.vertices, maxVertices_ * 2), std::max(counts.indices, maxIndices_ * 2));
    if (counts.vertices > maxVertices_ || counts.indices > maxIndices_) {
        error = "Ribbon geometry exceeded its reserved mesh capacity.";
        return false;
    }
    if (counts.indices == 0) {
        hasGeometry_ = false;
        server->instance_set_visible(instance_.get(), false);
        hideViewVariants(0);
        return true;
    }
    if (valued()) {
        values_.begin();
        values_.add(geometry_.materialRows()); // from row 0
    }
    // A new surface holds only zeros: updateSurface writes the strip, in its first frame as well. Without it the ribbon was missing for
    // that frame, at the start and each time its buffers grew.
    if ((!surfaceInitialized_ && !initializeSurface(error)) || !updateSurface(measured_, error)) {
        return false;
    }
    // bounds.md: Fixed = the package box, Auto = the strip's box grown by the padding, in the instance's space.
    auto box = measured_;
    if (!bounds::resolve(box_, owner_, placed_, measured_, box)) {
        error = "Ribbon bounds cannot be expressed in its instance space.";
        return false;
    }
    mesh_->set_custom_aabb(box);
    hasGeometry_ = true;
    ++surfaceUpdates_;
    server->instance_set_visible(instance_.get(), scope.is_visible_in_tree());
    if (!updateViewVariants(scope, host, scopeTransform, groups, error)) return false;
    if (valued() && material_.is_valid() && !values_.upload(*material_.ptr())) {
        error = "Godot could not store the Ribbon's particle values.";
        return false;
    }
    return true;
}
}
