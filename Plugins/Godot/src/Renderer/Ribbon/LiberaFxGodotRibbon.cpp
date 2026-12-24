#include "LiberaFxGodotRibbon.h"
#include "LiberaColorInclude.h"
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
auto builtInRibbonShaderCode(bool repeat) -> godot::String
{
    return godot::String("shader_type spatial;\n") +
            "render_mode unshaded, depth_draw_opaque, blend_mix, cull_disabled;\n" +
            godot::String::utf8(color_include::include) +
            "uniform sampler2D albedo_texture : source_color, filter_linear_mipmap, " +
            (repeat ? "repeat_enable" : "repeat_disable") + ";\n" +
            "varying vec4 ribbon_color;\n" +
            "void vertex() { ribbon_color = CUSTOM0; }\n" +
            "void fragment() {\n" +
            "    vec4 albedo = texture(albedo_texture, UV);\n" +
            "    ALBEDO = LiberaOutput(LiberaLinear(albedo.rgb) * ribbon_color.rgb);\n" +
            "    ALPHA = albedo.a * ribbon_color.a;\n" +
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
    const godot::Ref<godot::Material>& hostMaterial) -> bool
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
            definition.options.uvMode == LIBERA_RIBBON_UV_TILE_WORLD));
        instance->material_->set_shader(instance->shader_);
        instance->material_->set_shader_parameter("albedo_texture", texture);
    }
    // Particle and Field topologies produce a varying strip count: start small, grow in update().
    auto maximumPoints = definition.particles ? 128u : definition.history ? definition.capacity
        : static_cast<std::uint32_t>(definition.points.size());
    // Two vertices a point, or four a segment when each has values of its own (#341).
    if (!instance->reserve(maximumPoints * (instance->valued() ? 4 : 2), (maximumPoints - 1) * 6)) {
        error = "Godot could not allocate Ribbon geometry buffers.";
        return false;
    }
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

auto RibbonRenderer::reserve(std::uint32_t vertices, std::uint32_t indices) -> bool
{
    maxVertices_ = vertices;
    maxIndices_ = indices;
    vertices_.resize(maxVertices_);
    uv_.resize(maxVertices_);
    if (valued()) segments_.resize(maxVertices_);
    colors_.resize(maxVertices_);
    indices_.resize(maxIndices_);
    writtenVertices_ = maxVertices_; // what resize adds has no defined value
    writtenIndices_ = maxIndices_;
    if (surfaceInitialized_) {
        // The dynamic surface has a fixed size: rebuild it at the next upload.
        mesh_->clear_surfaces();
        surfaceInitialized_ = false;
    }
    return vertices_.size() == maxVertices_ && uv_.size() == maxVertices_ &&
        colors_.size() == maxVertices_ && indices_.size() == maxIndices_;
}

auto RibbonRenderer::initializeSurface(godot::String& error) -> bool
{
    auto arrays = godot::Array{};
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = vertices_;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uv_;
    if (valued()) arrays[godot::Mesh::ARRAY_TEX_UV2] = segments_;
    arrays[godot::Mesh::ARRAY_COLOR] = colors_;
    // #223 the exact colour, four floats a vertex (written by updateSurface).
    auto custom = godot::PackedFloat32Array{};
    custom.resize(static_cast<std::int64_t>(maxVertices_) * 4);
    arrays[godot::Mesh::ARRAY_CUSTOM0] = custom;
    arrays[godot::Mesh::ARRAY_INDEX] = indices_;
    mesh_->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {},
        godot::Dictionary{}, godot::Mesh::ARRAY_FLAG_USE_DYNAMIC_UPDATE |
            (static_cast<std::int64_t>(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT) << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT));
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
    if (vertexStride_ == 0 || attributeStride_ == 0 ||
        (indexStride_ != 2 && indexStride_ != 4) ||
        vertexOffset_ + sizeof(godot::Vector3) > vertexStride_ ||
        uvOffset_ + sizeof(godot::Vector2) > attributeStride_ || segmentOffset_ + sizeof(godot::Vector2) > attributeStride_ ||
        colorOffset_ + 4 > attributeStride_ || customOffset_ + 4 * sizeof(float) > attributeStride_) {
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
    surfaceInitialized_ = true;
    return true;
}

auto RibbonRenderer::updateSurface(godot::String& error) -> bool
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !surfaceInitialized_) {
        error = "Ribbon dynamic mesh surface is unavailable.";
        return false;
    }
    auto* vertexData = vertexBytes_.ptrw();
    auto* attributeData = attributeBytes_.ptrw();
    auto* indexData = indexBytes_.ptrw();
    std::memset(vertexData, 0, static_cast<std::size_t>(vertexBytes_.size()));
    std::memset(attributeData, 0, static_cast<std::size_t>(attributeBytes_.size()));
    std::memset(indexData, 0, static_cast<std::size_t>(indexBytes_.size()));
    const auto* vertices = vertices_.ptr();
    const auto* uvs = uv_.ptr();
    const auto* segments = valued() ? segments_.ptr() : nullptr;
    const auto* colors = colors_.ptr();
    const auto* indices = indices_.ptr();
    for (auto index = 0u; index < maxVertices_; ++index) {
        const auto& vertex = vertices[index];
        const auto vertexOffset = static_cast<std::size_t>(index) * vertexStride_ + vertexOffset_;
        std::memcpy(vertexData + vertexOffset, &vertex, sizeof(vertex));
        const auto& uv = uvs[index];
        const auto uvOffset = static_cast<std::size_t>(index) * attributeStride_ + uvOffset_;
        std::memcpy(attributeData + uvOffset, &uv, sizeof(uv));
        if (segments) std::memcpy(attributeData + static_cast<std::size_t>(index) * attributeStride_ + segmentOffset_, &segments[index], sizeof(uv));
        const auto& color = colors[index];
        const auto colorOffset = static_cast<std::size_t>(index) * attributeStride_ + colorOffset_;
        const auto packColor = [](float value) {
            return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f);
        };
        attributeData[colorOffset] = packColor(color.r);
        attributeData[colorOffset + 1] = packColor(color.g);
        attributeData[colorOffset + 2] = packColor(color.b);
        attributeData[colorOffset + 3] = packColor(color.a);
        const float exact[4] = {color.r, color.g, color.b, color.a};
        std::memcpy(attributeData + static_cast<std::size_t>(index) * attributeStride_ + customOffset_, exact, sizeof(exact));
    }
    for (auto index = 0u; index < maxIndices_; ++index) {
        const auto meshIndex = static_cast<std::uint32_t>(indices[index]);
        const auto offset = static_cast<std::size_t>(index) * indexStride_;
        if (indexStride_ == 2) {
            const auto compactIndex = static_cast<std::uint16_t>(meshIndex);
            std::memcpy(indexData + offset, &compactIndex, sizeof(compactIndex));
        } else {
            std::memcpy(indexData + offset, &meshIndex, sizeof(meshIndex));
        }
    }
    server->mesh_surface_update_vertex_region(mesh_->get_rid(), 0, 0, vertexBytes_);
    server->mesh_surface_update_attribute_region(mesh_->get_rid(), 0, 0, attributeBytes_);
    server->mesh_surface_update_index_region(mesh_->get_rid(), 0, 0, indexBytes_);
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

auto RibbonRenderer::useProcedural(procedural_adapter::Blend blend, bool doubleSided, bool lodFade)
    -> const godot::Ref<godot::ShaderMaterial>&
{
    if (material_.is_null()) return material_;
    if (const auto shader = ribbon_material::cpuShader(blend, doubleSided, lodFade, valued()); material_->get_shader() != shader)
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
    ribbon_adapter::HistoryScope& history, godot::String& error) -> bool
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
        return static_cast<LiberaResult>(host.cpuBrokenLinks(readScope, definition_.source.data(), definition_.field, pairs));
    };
    const auto readValues = valued()
        ? ribbon_adapter::ReadParticleValues([this, &host, &readScope](std::uint32_t first, float* output, std::uint32_t capacity,
              std::uint32_t& written) -> LiberaResult {
              return static_cast<LiberaResult>(ribbon_adapter::readRibbonParticleValues(host, readScope, definition_, first, output, capacity, written));
          })
        : ribbon_adapter::ReadParticleValues{};
    // #109: Scalability in the ribbon's Render Graph follows the player's quality_tier_override (High when not set).
    geometry_.setQuality(host.hostQuality());
    if (!topologyConfigured_) configureTopology(host);
    const auto result = geometry_.update(definition_, history, read, time, ribbonView, readParticles, readValues, readBrokenLinks);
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
    const auto counts = geometry_.counts();
    if (definition_.particles && (counts.vertices > maxVertices_ || counts.indices > maxIndices_) &&
        !reserve(std::max(counts.vertices, maxVertices_ * 2), std::max(counts.indices, maxIndices_ * 2))) {
        error = "Godot could not grow the Ribbon geometry buffers.";
        return false;
    }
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
    auto minimum = godot::Vector3{};
    auto maximum = godot::Vector3{};
    // #486: one engine call an array and update. PackedArray::set is one for each element.
    auto* vertices = vertices_.ptrw();
    auto* uvs = uv_.ptrw();
    auto* colors = colors_.ptrw();
    auto* indices = indices_.ptrw();
    // The rest of the surface is drawn too: triangles whose three corners are vertex 0, which have no area.
    if (writtenVertices_ > counts.vertices) {
        std::fill(vertices + counts.vertices, vertices + writtenVertices_, godot::Vector3{});
        std::fill(uvs + counts.vertices, uvs + writtenVertices_, godot::Vector2{});
        std::fill(colors + counts.vertices, colors + writtenVertices_, godot::Color(0, 0, 0, 0));
    }
    if (writtenIndices_ > counts.indices) std::fill(indices + counts.indices, indices + writtenIndices_, 0);
    writtenVertices_ = counts.vertices;
    writtenIndices_ = counts.indices;
    for (auto index = 0u; index < counts.vertices; ++index) {
        const auto& v = geometry_.vertices()[index];
        const auto vertex = godot::Vector3(v.x, v.y, v.z) + sortShift_;
        vertices[index] = vertex;
        uvs[index] = godot::Vector2(v.u, v.v);
        colors[index] = godot::Color(v.r, v.g, v.b, v.a);
        minimum.x = index == 0 ? vertex.x : std::min(minimum.x, vertex.x);
        minimum.y = index == 0 ? vertex.y : std::min(minimum.y, vertex.y);
        minimum.z = index == 0 ? vertex.z : std::min(minimum.z, vertex.z);
        maximum.x = index == 0 ? vertex.x : std::max(maximum.x, vertex.x);
        maximum.y = index == 0 ? vertex.y : std::max(maximum.y, vertex.y);
        maximum.z = index == 0 ? vertex.z : std::max(maximum.z, vertex.z);
    }
    if (valued()) {
        values_.begin();
        const auto& material = geometry_.materialRows();
        values_.add(material); // from row 0
        segments_.fill(godot::Vector2{});
        auto* segments = segments_.ptrw();
        if (material.rows.size() >= std::size_t{counts.vertices} * 2)
            std::memcpy(segments, material.rows.data(), std::size_t{counts.vertices} * sizeof(godot::Vector2));
    }
    for (auto index = 0u; index < counts.indices; ++index) {
        indices[index] = static_cast<std::int32_t>(geometry_.indices()[godotCorner(index)]);
    }
    // A new surface has no exact colours yet (CUSTOM0 is zero): updateSurface writes them, so it runs in its first
    // frame as well. Without it the ribbon was missing for that frame, at the start and each time its buffers grew.
    if ((!surfaceInitialized_ && !initializeSurface(error)) || !updateSurface(error)) {
        return false;
    }
    measured_ = godot::AABB(minimum, maximum - minimum);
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
