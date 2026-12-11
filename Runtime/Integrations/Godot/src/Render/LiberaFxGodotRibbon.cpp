#include "LiberaFxGodotRibbon.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotCameraProjection.h"
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter {
namespace ribbon_godot {

auto text(const godot::Dictionary& object, const char* key, godot::String& output) -> bool
{
    const auto value = object.get(key, godot::Variant{});
    if (value.get_type() != godot::Variant::STRING)
    {
        return false;
    }
    output = value;
    return true;
}

auto number(const godot::Variant& value, double& output) -> bool
{
    if (value.get_type() != godot::Variant::FLOAT && value.get_type() != godot::Variant::INT)
    {
        return false;
    }
    output = value;
    return ribbon_adapter::finiteFloat(output);
}

auto integer(const godot::Dictionary& object, const char* key, int& output) -> bool
{
    auto value = 0.0;
    if (!number(object.get(key, godot::Variant{}), value) || std::trunc(value) != value ||
        value < 0 || value > 4096)
    {
        return false;
    }
    output = static_cast<int>(value);
    return true;
}

auto array(const godot::Variant& value, int width, double* output) -> bool
{
    if (value.get_type() != godot::Variant::ARRAY)
    {
        return false;
    }
    auto values = godot::Array{};
    values = value;
    if (values.size() != width)
    {
        return false;
    }
    for (auto index = 0; index < width; ++index)
    {
        if (!number(values[index], output[index]))
        {
            return false;
        }
    }
    return true;
}

auto guid(const godot::String& text, ribbon_adapter::Id& id) -> bool
{
    if (text.length() != 36)
    {
        return false;
    }
    auto digit = 0u;
    for (auto index = 0; index < 36; ++index)
    {
        const auto ch = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23)
        {
            if (ch != '-')
            {
                return false;
            }
            continue;
        }
        const auto value = ch >= '0' && ch <= '9' ? ch - '0' :
            ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
            ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : 16;
        if (value >= 16)
        {
            return false;
        }
        id[digit / 2] |= static_cast<std::uint8_t>(value << (digit % 2 == 0 ? 4 : 0));
        ++digit;
    }
    return std::any_of(id.begin(), id.end(), [](auto value) { return value != 0; });
}

// W3-2: the particle (or Field) source's topology rule, as in Unreal's LiberaRibbonRenderer.
auto parseTopology(const godot::Dictionary& plane, LiberaRibbonTopologyDesc& output, std::vector<std::uint8_t>& program) -> bool
{
    const auto value = plane.get("topology", godot::Variant{});
    if (value.get_type() != godot::Variant::DICTIONARY) return false;
    auto topology = godot::Dictionary{};
    topology = value;
    auto rule = godot::String{};
    auto trailPoints = 0, subdivisions = 1;
    auto maxAge = 0.0, maxSegment = 0.0, maxParticles = 0.0, tailWidth = 1.0, tailAlpha = 1.0, minDistance = 0.0;
    if (!text(topology, "rule", rule) || (rule != "chain" && rule != "trail" && rule != "radial" && rule != "spatial" &&
            rule != "shortestPath" && rule != "propagation" && rule != "sequential" && rule != "custom") ||
        !integer(topology, "trailPoints", trailPoints) ||
        !number(topology.get("maxAge", godot::Variant{}), maxAge) ||
        !number(topology.get("maxSegment", godot::Variant{}), maxSegment) ||
        !number(topology.get("maxParticles", godot::Variant{}), maxParticles) ||
        maxParticles < 1 || maxParticles > LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES ||
        std::trunc(maxParticles) != maxParticles ||
        !number(topology.get("tailWidth", godot::Variant{}), tailWidth) ||
        !number(topology.get("tailAlpha", godot::Variant{}), tailAlpha) ||
        !number(topology.get("minDistance", godot::Variant{}), minDistance) ||
        !integer(topology, "subdivisions", subdivisions))
    {
        return false;
    }
    auto center = std::array<double, 3>{};
    if (topology.has("center") && !array(topology.get("center", godot::Variant{}), 3, center.data())) return false;
    const auto ruleId = rule == "trail" ? LIBERA_RIBBON_TOPOLOGY_TRAIL
        : rule == "radial" ? LIBERA_RIBBON_TOPOLOGY_RADIAL
        : rule == "spatial" ? LIBERA_RIBBON_TOPOLOGY_SPATIAL
        : rule == "shortestPath" ? LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH
        : rule == "propagation" ? LIBERA_RIBBON_TOPOLOGY_PROPAGATION
        : rule == "sequential" ? LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL
        : rule == "custom" ? LIBERA_RIBBON_TOPOLOGY_CUSTOM : LIBERA_RIBBON_TOPOLOGY_CHAIN;
    output = {static_cast<std::uint32_t>(ruleId), static_cast<std::uint32_t>(trailPoints), maxAge,
        static_cast<float>(maxSegment), static_cast<std::uint32_t>(maxParticles), static_cast<float>(tailWidth),
        static_cast<float>(tailAlpha), static_cast<float>(minDistance), static_cast<std::uint32_t>(subdivisions),
        static_cast<float>(center[0]), static_cast<float>(center[1]), static_cast<float>(center[2])};
    // Neighbour rules and Filter (topology-ops-restore); absent fields stay 0. The native create validates them.
    auto real = [&](const char* key, float& out) {
        auto value = 0.0;
        if (topology.has(key) && !number(topology.get(key, godot::Variant{}), value)) return false;
        out = static_cast<float>(value);
        return true;
    };
    auto whole = [&](const char* key, std::uint32_t& out) {
        auto value = 0;
        if (topology.has(key) && !integer(topology, key, value)) return false;
        out = static_cast<std::uint32_t>(value);
        return true;
    };
    // Custom Topology: the rule graph as base64 LFTP bytes.
    program.clear();
    auto encoded = godot::String{};
    if (topology.has("program") && (!text(topology, "program", encoded) ||
            (!encoded.is_empty() && !ribbon_adapter::decodeBase64(encoded.utf8().get_data(), program))))
        return false;
    return real("radius", output.radius) && whole("maxNeighbors", output.maxNeighbors) &&
        real("maxDistance", output.maxDistance) && whole("metric", output.metric) && whole("falloff", output.falloff) &&
        whole("aggregate", output.aggregate) && whole("passes", output.passes) && real("blendWeight", output.blendWeight) &&
        whole("includeSelf", output.includeSelf) && real("filterLength", output.filterLength);
}

auto parse(const godot::Dictionary& node, ribbon_adapter::Definition& output) -> bool
{
    auto kind = godot::String{}, path = godot::String{}, nodeId = godot::String{};
    auto drawId = ribbon_adapter::Id{};
    if (!text(node, "kind", kind) || kind != "ribbon" ||
        !text(node, "assetPath", path) || path.strip_edges().is_empty() ||
        !text(node, "nodeId", nodeId) || !guid(nodeId, drawId))
    {
        return false;
    }
    const auto materials = node.get("materials", godot::Variant{});
    const auto textures = node.get("textures", godot::Variant{});
    const auto billboard = node.get("billboard", godot::Variant{});
    if (materials.get_type() != godot::Variant::ARRAY || textures.get_type() != godot::Variant::ARRAY ||
        billboard.get_type() != godot::Variant::BOOL || static_cast<bool>(billboard))
    {
        return false;
    }
    auto materialArray = godot::Array{};
    auto textureArray = godot::Array{};
    materialArray = materials;
    textureArray = textures;
    if (materialArray.size() > 1)
    {
        return false;
    }
    const auto planeValue = node.get("ribbon", godot::Variant{});
    const auto inputValue = node.get("inputs", godot::Variant{});
    if (planeValue.get_type() != godot::Variant::DICTIONARY || inputValue.get_type() != godot::Variant::ARRAY)
    {
        return false;
    }
    auto plane = godot::Dictionary{};
    plane = planeValue;
    auto version = 0, capacity = 0;
    auto sourceKind = godot::String{}, source = godot::String{}, facing = godot::String{}, uv = godot::String{};
    auto age = 0.0, repeat = 0.0, headLength = 0.0, tailLength = 0.0, headRatio = 0.0, tailRatio = 0.0;
    auto headU = 0.0, tailU = 0.0;
    auto uvMode = 0u;
    auto up = std::array<double, 3>{};
    if (!integer(plane, "version", version) || version != 1 || !integer(plane, "capacity", capacity) ||
        !text(plane, "sourceKind", sourceKind) ||
        (sourceKind != "list" && sourceKind != "history" && sourceKind != "particles" && sourceKind != "field" &&
         sourceKind != "pointSet") ||
        !text(plane, "sourceNodeId", source) || !guid(source, output.source) ||
        !text(plane, "facing", facing) || (facing != "camera" && facing != "fixedUp") ||
        !text(plane, "uvMode", uv) || !liberafx::ribbon::uvModeFromName(uv.utf8().get_data(), uvMode) ||
        !number(plane.get("maxAge", godot::Variant{}), age) ||
        !number(plane.get("repeatLength", godot::Variant{}), repeat) ||
        !number(plane.get("headLength", godot::Variant{}), headLength) ||
        !number(plane.get("tailLength", godot::Variant{}), tailLength) ||
        !number(plane.get("headRatio", godot::Variant{}), headRatio) ||
        !number(plane.get("tailRatio", godot::Variant{}), tailRatio) ||
        !number(plane.get("headU", godot::Variant{}), headU) ||
        !number(plane.get("tailU", godot::Variant{}), tailU) ||
        !array(plane.get("up", godot::Variant{}), 3, up.data()))
    {
        return false;
    }
    output.history = sourceKind == "history";
    output.particles = sourceKind == "particles" || sourceKind == "field" || sourceKind == "pointSet";
    if (sourceKind == "field")
    {
        // W4: what a remembering Field captured (index in the effect's Field table).
        auto field = -1;
        if (!integer(plane, "field", field) || field > 255) return false;
        output.field = field;
    }
    if (sourceKind == "pointSet")
    {
        // #103: a Point Set's points (index in the effect's Point Set table), read like a Field.
        auto pointSet = -1;
        if (!integer(plane, "pointSet", pointSet) || pointSet < 0 || pointSet > 255) return false;
        output.field = static_cast<std::int32_t>(liberafx::kLbPointSetTopologySource) + pointSet;
    }
    if (output.particles && !parseTopology(plane, output.topology, output.program)) return false;
    auto ribbonMode = godot::String{};
    if (plane.has("ribbonMode"))
    {
        if (!text(plane, "ribbonMode", ribbonMode) || (ribbonMode != "single" && ribbonMode != "cross")) return false;
        output.crossRibbon = ribbonMode == "cross";
    }
    output.capacity = static_cast<std::uint32_t>(capacity);
    output.maxAge = age;
    output.options = {facing == "camera" ? 1u : 0u, uvMode,
        static_cast<float>(up[0]), static_cast<float>(up[1]), static_cast<float>(up[2]),
        0, 0, 0, static_cast<float>(repeat), static_cast<float>(headLength), static_cast<float>(tailLength),
        static_cast<float>(headRatio), static_cast<float>(tailRatio), static_cast<float>(headU), static_cast<float>(tailU)};
    const auto pointValue = plane.get("points", godot::Variant{});
    if (pointValue.get_type() != godot::Variant::ARRAY)
    {
        return false;
    }
    auto points = godot::Array{};
    points = pointValue;
    if (points.size() > 64)
    {
        return false;
    }
    for (auto index = 0; index < points.size(); ++index)
    {
        if (points[index].get_type() != godot::Variant::DICTIONARY)
        {
            return false;
        }
        auto point = godot::Dictionary{};
        point = points[index];
        auto position = std::array<double, 3>{};
        auto color = std::array<double, 4>{};
        auto width = 0.0;
        if (!array(point.get("position", godot::Variant{}), 3, position.data()) ||
            !array(point.get("color", godot::Variant{}), 4, color.data()) ||
            !number(point.get("width", godot::Variant{}), width) || width < 0)
        {
            return false;
        }
        output.points.push_back({static_cast<float>(position[0]), static_cast<float>(position[1]),
            static_cast<float>(position[2]), static_cast<float>(width), static_cast<float>(color[0]),
            static_cast<float>(color[1]), static_cast<float>(color[2]), static_cast<float>(color[3])});
    }
    auto inputs = godot::Array{};
    inputs = inputValue;
    if (inputs.size() > 256)
    {
        return false;
    }
    for (auto index = 0; index < inputs.size(); ++index)
    {
        if (inputs[index].get_type() != godot::Variant::DICTIONARY)
        {
            return false;
        }
        auto item = godot::Dictionary{};
        item = inputs[index];
        auto id = godot::String{};
        auto width = 0, component = 0;
        auto parsed = ribbon_adapter::Input{};
        if (!text(item, "id", id) || !integer(item, "width", width) || width < 1 || width > 4 ||
            !integer(item, "sourceComponent", component) || component + width > 4 ||
            !array(item.get("defaults", godot::Variant{}), width, parsed.defaults.data()) ||
            !item.has("sourceNodeId") || !item.has("materialParameter"))
        {
            return false;
        }
        const auto matParam = item.get("materialParameter", godot::Variant{});
        if (matParam.get_type() == godot::Variant::DICTIONARY)
        {
            continue;
        }
        if (matParam.get_type() != godot::Variant::NIL)
        {
            return false;
        }
        parsed.id = id.utf8().get_data();
        parsed.width = static_cast<std::uint32_t>(width);
        parsed.component = static_cast<std::uint32_t>(component);
        const auto sourceValue = item.get("sourceNodeId", godot::Variant{});
        if (sourceValue.get_type() != godot::Variant::NIL)
        {
            if (sourceValue.get_type() != godot::Variant::STRING)
            {
                return false;
            }
            auto sourceText = godot::String{};
            sourceText = sourceValue;
            if (!guid(sourceText, parsed.source))
            {
                return false;
            }
            parsed.connected = true;
        }
        output.inputs.push_back(std::move(parsed));
    }
    // Direct Draw Ribbon card: a Render Graph places each point, with the Draw Matrix rows as its context.
    const auto renderGraph = node.get("renderGraph", godot::Variant{});
    if (renderGraph.get_type() != godot::Variant::NIL && renderGraph.get_type() != godot::Variant::STRING) return false;
    if (!ribbon_adapter::loadRenderGraph(renderGraph.get_type() == godot::Variant::STRING
            ? std::string(godot::String(renderGraph).utf8().get_data()) : std::string{}, output))
        return false;
    const auto rowValue = node.get("drawMatrixRowNodeIds", godot::Variant{});
    if (rowValue.get_type() == godot::Variant::ARRAY)
    {
        const auto rows = godot::Array(rowValue);
        // A list / history ribbon's Render Graph context, or (#92) applied on top of a particle topology.
        if ((!output.renderGraph && !output.particles) || rows.size() != 4) return false;
        for (auto row = 0; row < 4; ++row)
            if (rows[row].get_type() != godot::Variant::STRING || !guid(godot::String(rows[row]), output.drawRows[row]))
                return false;
        output.hasDrawRows = true;
    }
    else if (rowValue.get_type() != godot::Variant::NIL) return false;
    // #92: the producer CPU system's Draw Matrix rows place a particle topology in effect world.
    const auto sourceValue = node.get("sourceDrawMatrixRowNodeIds", godot::Variant{});
    if (sourceValue.get_type() == godot::Variant::ARRAY)
    {
        const auto rows = godot::Array(sourceValue);
        if (!output.particles || rows.size() != 4) return false;
        for (auto row = 0; row < 4; ++row)
            if (rows[row].get_type() != godot::Variant::STRING || !guid(godot::String(rows[row]), output.sourceDrawRows[row]))
                return false;
        output.hasSourceDrawRows = true;
    }
    else if (sourceValue.get_type() != godot::Variant::NIL) return false;
    return ribbon_adapter::validate(output);
}
}

RibbonRenderer::RibbonRenderer(const ribbon_adapter::Definition& definition)
    : definition_(definition), geometry_(definition)
{
}

auto RibbonRenderer::prepare(const godot::Dictionary& node,
    const godot::Ref<godot::Texture2D>& texture, ribbon_adapter::Definition& definition,
    godot::String& error) -> bool
{
    auto candidate = ribbon_adapter::Definition{};
    if (!godot::Thread::is_main_thread() || !texture.is_valid() || !ribbon_godot::parse(node, candidate))
    {
        error = "Ribbon descriptor or texture binding is invalid.";
        return false;
    }
    definition = std::move(candidate);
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
        instance->material_->set_texture(godot::BaseMaterial3D::TEXTURE_ALBEDO, texture);
        instance->material_->set_shading_mode(godot::BaseMaterial3D::SHADING_MODE_UNSHADED);
        instance->material_->set_transparency(godot::BaseMaterial3D::TRANSPARENCY_ALPHA);
        instance->material_->set_flag(godot::BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
        instance->material_->set_flag(godot::BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT, definition.options.uvMode == LIBERA_RIBBON_UV_TILE);
        instance->material_->set_cull_mode(godot::BaseMaterial3D::CULL_DISABLED);
    }
    // Particle and Field topologies produce a varying strip count: start small, grow in update().
    auto maximumPoints = definition.particles ? 128u : definition.history ? definition.capacity
        : static_cast<std::uint32_t>(definition.points.size());
    if (!instance->reserve(maximumPoints * 2, (maximumPoints - 1) * 6)) {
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
    colors_.resize(maxVertices_);
    indices_.resize(maxIndices_);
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
    arrays[godot::Mesh::ARRAY_COLOR] = colors_;
    arrays[godot::Mesh::ARRAY_INDEX] = indices_;
    mesh_->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {},
        godot::Dictionary{}, godot::Mesh::ARRAY_FLAG_USE_DYNAMIC_UPDATE);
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
    colorOffset_ = server->mesh_surface_get_format_offset(serverFormat,
        static_cast<std::int32_t>(maxVertices_), godot::Mesh::ARRAY_COLOR);
    if (vertexStride_ == 0 || attributeStride_ == 0 ||
        (indexStride_ != 2 && indexStride_ != 4) ||
        vertexOffset_ + sizeof(godot::Vector3) > vertexStride_ ||
        uvOffset_ + sizeof(godot::Vector2) > attributeStride_ ||
        colorOffset_ + 4 > attributeStride_) {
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
    const auto* colors = colors_.ptr();
    const auto* indices = indices_.ptr();
    for (auto index = 0u; index < maxVertices_; ++index) {
        const auto& vertex = vertices[index];
        const auto vertexOffset = static_cast<std::size_t>(index) * vertexStride_ + vertexOffset_;
        std::memcpy(vertexData + vertexOffset, &vertex, sizeof(vertex));
        const auto& uv = uvs[index];
        const auto uvOffset = static_cast<std::size_t>(index) * attributeStride_ + uvOffset_;
        std::memcpy(attributeData + uvOffset, &uv, sizeof(uv));
        const auto& color = colors[index];
        const auto colorOffset = static_cast<std::size_t>(index) * attributeStride_ + colorOffset_;
        const auto packColor = [](float value) {
            return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f);
        };
        attributeData[colorOffset] = packColor(color.r);
        attributeData[colorOffset + 1] = packColor(color.g);
        attributeData[colorOffset + 2] = packColor(color.b);
        attributeData[colorOffset + 3] = packColor(color.a);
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
        material_->set_texture(godot::BaseMaterial3D::TEXTURE_ALBEDO, texture);
    }
}

void RibbonRenderer::applyProceduralSettings(int blend, bool doubleSided, float emission)
{
    if (material_.is_null())
    {
        return;
    }
    material_->set_blend_mode(blend == 1
        ? godot::BaseMaterial3D::BLEND_MODE_ADD
        : godot::BaseMaterial3D::BLEND_MODE_MIX);
    material_->set_cull_mode(doubleSided
        ? godot::BaseMaterial3D::CULL_DISABLED
        : godot::BaseMaterial3D::CULL_BACK);
    material_->set_feature(godot::BaseMaterial3D::FEATURE_EMISSION, emission > 0.0f);
    if (emission > 0.0f)
    {
        material_->set_emission(godot::Color(1.0f, 1.0f, 1.0f, 1.0f));
        material_->set_emission_energy_multiplier(emission);
    }
}

void RibbonRenderer::setShaderParameter(const godot::StringName& name, const godot::Variant& value)
{
    if (auto shaderMat = godot::Ref<godot::ShaderMaterial>(hostMaterial_); shaderMat.is_valid())
    {
        shaderMat->set_shader_parameter(name, value);
    }
}

void RibbonRenderer::setSort(const draw_order::Key& key)
{
    draw_order::applyInstance(instance_.get(), key);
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
        return;
    }
    auto world = worldOf(scope);
    server->instance_set_scenario(instance_.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(instance_.get(), hasPlaced_ ? placed_ : scope.get_global_transform());
    server->instance_set_visible(instance_.get(), enabled && hasGeometry_ && scope.is_visible_in_tree());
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
    const auto placement = draw_order::place(scopeTransform, sortAnchor_);
    server->instance_set_transform(instance_.get(), placement.instance);
    placed_ = placement.instance;
    sortShift_ = placement.shift;
    hasPlaced_ = true;
    server->instance_set_visible(instance_.get(), scope.is_visible_in_tree());
    // The camera in the scope's space; an orthographic camera faces strips along back (-Forward, #124).
    auto ribbonCamera = ribbon_adapter::Camera{};
    auto hostLens = defaultHostProjection();
    if (definition_.options.facing == 1)
    {
        if (!camera)
        {
            error = "Ribbon requires a camera.";
            return false;
        }
        const auto determinant = scopeTransform.basis.determinant();
        if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12)
        {
            error = "Ribbon camera transform is singular.";
            return false;
        }
        const auto inverse = scopeTransform.affine_inverse();
        const auto cameraTransform = camera->get_global_transform();
        const auto localCamera = inverse.xform(cameraTransform.origin);
        // Godot cameras look down -z: the camera's +z points toward the viewer.
        const auto back = inverse.basis.xform(cameraTransform.basis.get_column(2)).normalized();
        for (auto lane = 0; lane < 3; ++lane)
        {
            ribbonCamera.position[lane] = static_cast<float>(localCamera[lane]);
            if (back.length_squared() > 0.5f) ribbonCamera.back[lane] = static_cast<float>(back[lane]);
        }
    }
    if (camera) hostProjection(camera, hostLens);
    if (renderProjectionFromHost(host.coordinateBasis(), hostLens.data(), ribbonCamera.projection) != Result::Ok)
    {
        error = "Ribbon camera projection is invalid.";
        return false;
    }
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
    // #109: Scalability in the ribbon's Render Graph follows the player's quality_tier (High when not set).
    geometry_.setQuality(host.hostQuality());
    const auto result = geometry_.update(definition_, history, read, time, ribbonCamera, readParticles);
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
        return true;
    }
    auto minimum = godot::Vector3{};
    auto maximum = godot::Vector3{};
    for (auto index = 0u; index < maxVertices_; ++index) {
        vertices_.set(index, godot::Vector3{});
        uv_.set(index, godot::Vector2{});
        colors_.set(index, godot::Color(0, 0, 0, 0));
    }
    for (auto index = 0u; index < maxIndices_; ++index) {
        indices_.set(index, 0);
    }
    for (auto index = 0u; index < counts.vertices; ++index) {
        const auto& v = geometry_.vertices()[index];
        const auto vertex = godot::Vector3(v.x, v.y, v.z) + sortShift_;
        vertices_.set(index, vertex);
        uv_.set(index, godot::Vector2(v.u, v.v));
        colors_.set(index, godot::Color(v.r, v.g, v.b, v.a));
        minimum.x = index == 0 ? vertex.x : std::min(minimum.x, vertex.x);
        minimum.y = index == 0 ? vertex.y : std::min(minimum.y, vertex.y);
        minimum.z = index == 0 ? vertex.z : std::min(minimum.z, vertex.z);
        maximum.x = index == 0 ? vertex.x : std::max(maximum.x, vertex.x);
        maximum.y = index == 0 ? vertex.y : std::max(maximum.y, vertex.y);
        maximum.z = index == 0 ? vertex.z : std::max(maximum.z, vertex.z);
    }
    for (auto index = 0u; index < counts.indices; ++index) {
        indices_.set(index, static_cast<std::int32_t>(geometry_.indices()[index]));
    }
    if (surfaceInitialized_) {
        if (!updateSurface(error)) {
            return false;
        }
    } else if (!initializeSurface(error)) {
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
    return true;
}
}
