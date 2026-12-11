// Draw order (docs/design/sort-order.md §2, #130): shared sort point, sorting offsets and Global Order.
#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotRenderViews.h"
#include "liberafx/LbRenderViews.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <mutex>
#include <set>
#include <string>
#include <cmath>

namespace liberafx::godot_adapter::draw_order {

namespace {

// A whole number in range, else fallback (package numbers arrive as doubles).
auto integer(const godot::Variant& value, std::int32_t minimum, std::int32_t maximum, std::int32_t fallback) -> std::int32_t
{
    if (value.get_type() != godot::Variant::INT && value.get_type() != godot::Variant::FLOAT) return fallback;
    const auto number = static_cast<double>(value);
    if (!std::isfinite(number)) return fallback;
    return static_cast<std::int32_t>(std::clamp(std::round(number), static_cast<double>(minimum), static_cast<double>(maximum)));
}

constexpr auto priorityMin = std::int32_t{-128}; // RenderingServer::MATERIAL_RENDER_PRIORITY_MIN
constexpr auto priorityMax = std::int32_t{127};
constexpr auto maximumOrder = std::int32_t{1 << 20};

} // namespace

auto readGroups(const godot::Dictionary& renderConfig) -> std::vector<std::int32_t>
{
    auto out = std::vector<std::int32_t>{};
    const auto value = renderConfig.get("sortGroups", godot::Variant{});
    if (value.get_type() != godot::Variant::ARRAY) return out;
    const auto groups = godot::Array(value);
    for (auto index = 0; index < groups.size() && index < 256; ++index)
    {
        const auto group = groups[index].get_type() == godot::Variant::DICTIONARY ? godot::Dictionary(groups[index]) : godot::Dictionary{};
        out.push_back(integer(group.get("globalOrder", godot::Variant{}), priorityMin, priorityMax, 0));
    }
    return out;
}

auto readRenderView(const godot::Dictionary& renderConfig) -> godot::String
{
    const auto value = renderConfig.get("renderView", godot::Variant{});
    auto name = value.get_type() == godot::Variant::STRING ? godot::String(value) : godot::String{};
    if (name.is_empty()) return "Game";
    const auto key = std::string(name.utf8().get_data());
    if (liberafx::render_views::validName(key)) return name;
    static std::mutex lock;
    static std::set<std::string> reported;
    const auto guard = std::lock_guard(lock);
    if (reported.insert(key).second)
        godot::UtilityFunctions::push_warning("LiberaFX: Render View '", name, "' is not a valid name; the scope draws into Game.");
    return "Game";
}

auto readRenderView(const std::vector<std::uint8_t>& renderConfig) -> godot::String
{
    if (renderConfig.empty()) return "Game";
    const auto parsed = godot::JSON::parse_string(godot::String::utf8(reinterpret_cast<const char*>(renderConfig.data()),
        static_cast<std::int64_t>(renderConfig.size())));
    return parsed.get_type() == godot::Variant::DICTIONARY ? readRenderView(godot::Dictionary(parsed)) : godot::String("Game");
}

void inView(Key& key, const godot::String& view)
{
    key.view = view.is_empty() ? godot::String("Game") : view;
    key.viewLayer = key.framebuffer ? render_views::layerBit(key.view) : 0u;
}

auto readGroups(const std::vector<std::uint8_t>& renderConfig) -> std::vector<std::int32_t>
{
    if (renderConfig.empty()) return {};
    const auto parsed = godot::JSON::parse_string(godot::String::utf8(reinterpret_cast<const char*>(renderConfig.data()),
        static_cast<std::int64_t>(renderConfig.size())));
    return parsed.get_type() == godot::Variant::DICTIONARY ? readGroups(godot::Dictionary(parsed)) : std::vector<std::int32_t>{};
}

auto read(const godot::Dictionary& renderer, const std::vector<std::int32_t>& groups) -> Key
{
    auto key = Key{};
    const auto value = renderer.get("target", godot::Variant{});
    if (value.get_type() != godot::Variant::DICTIONARY) return key;
    const auto target = godot::Dictionary(value);
    const auto kind = target.get("kind", godot::Variant{});
    key.framebuffer = kind.get_type() != godot::Variant::STRING || godot::String(kind).is_empty() || godot::String(kind) == "framebuffer";
    key.order = integer(target.get("order", godot::Variant{}), 0, maximumOrder, 0);
    key.group = integer(target.get("group", godot::Variant{}), 0, 255, 0);
    resolve(key, groups);
    return key;
}

void resolve(Key& key, const std::vector<std::int32_t>& groups)
{
    key.priority = key.group >= 0 && static_cast<std::size_t>(key.group) < groups.size() ? groups[static_cast<std::size_t>(key.group)] : 0;
}

auto anchorOf(const godot::Node* start) -> godot::Vector3
{
    for (auto* node = start; node; node = node->get_parent())
    {
        if (godot::Object::cast_to<godot::Viewport>(node)) break;
        if (const auto* spatial = godot::Object::cast_to<godot::Node3D>(node))
            return spatial->is_inside_tree() ? spatial->get_global_transform().origin : godot::Vector3{};
    }
    return {};
}

auto place(const godot::Transform3D& draw, const godot::Vector3& anchor) -> Placement
{
    const auto determinant = draw.basis.determinant();
    if (!std::isfinite(determinant) || determinant == 0) return {draw, {}};
    return {godot::Transform3D(draw.basis, anchor), draw.basis.inverse().xform(draw.origin - anchor)};
}

void applyInstance(const godot::RID& instance, const Key& key)
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !instance.is_valid()) return;
    server->instance_set_pivot_data(instance, static_cast<double>(key.order) * kLbEpsilon, false);
    if (key.viewLayer != 0) server->instance_set_layer_mask(instance, key.viewLayer); // #128
}

void applyNode(godot::GeometryInstance3D& node, const Key& key)
{
    const auto offset = static_cast<float>(static_cast<double>(key.order) * kLbEpsilon);
    if (node.is_sorting_use_aabb_center()) node.set_sorting_use_aabb_center(false);
    if (node.get_sorting_offset() != offset) node.set_sorting_offset(offset);
    if (key.viewLayer != 0 && node.get_layer_mask() != key.viewLayer) node.set_layer_mask(key.viewLayer); // #128
}

void prioritize(const godot::Ref<godot::Material>& material, const Key& key)
{
    if (key.priority != 0 && material.is_valid() && material->get_render_priority() != key.priority)
        material->set_render_priority(key.priority);
}

auto prioritized(const godot::Ref<godot::Material>& material, const Key& key) -> godot::Ref<godot::Material>
{
    if (key.priority == 0 || material.is_null() || material->get_render_priority() == key.priority) return material;
    auto copy = godot::Ref<godot::Material>(material->duplicate());
    if (copy.is_null()) return material;
    copy->set_render_priority(key.priority);
    return copy;
}

auto prioritizedMesh(const godot::Ref<godot::Mesh>& mesh, const Key& key, bool meshOwned,
    const std::vector<godot::Ref<godot::Material>>& owned) -> godot::Ref<godot::Mesh>
{
    if (key.priority == 0 || mesh.is_null()) return mesh;
    auto out = mesh;
    for (auto surface = 0; surface < out->get_surface_count(); ++surface)
    {
        const auto material = out->surface_get_material(surface);
        if (material.is_null() || material->get_render_priority() == key.priority) continue;
        if (std::find(owned.begin(), owned.end(), material) != owned.end())
        {
            material->set_render_priority(key.priority);
            continue;
        }
        if (!meshOwned)
        {
            auto copy = godot::Ref<godot::Mesh>(out->duplicate());
            if (copy.is_null()) return mesh;
            out = copy;
            meshOwned = true;
        }
        out->surface_set_material(surface, prioritized(material, key));
    }
    return out;
}

} // namespace liberafx::godot_adapter::draw_order
