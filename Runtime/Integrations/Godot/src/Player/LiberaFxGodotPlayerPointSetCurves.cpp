// #105 Engine Spline Point Sets and External Points (docs/design/spline-point-sets.md). Before every advance each
// Engine Spline slot the package names gets its Path3D curves: the slot's set_point_set_splines paths, else the
// Path3D children of the player's parent (and the parent itself when it is one), in order. Knots go in the owner's
// space (the nearest Node3D ancestor, like the Owner Matrix), 16 floats each: position, in and out handles (Curve3D
// keeps them as Bezier offsets already), up 0 (free), tilt as roll, scale 1. A spline is resent only when it
// changes; Core converts the Godot axes.
#include "LiberaFxGodotPlayer.h"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/path3d.hpp>

namespace liberafx::godot_adapter {
namespace {
constexpr int kFloatsPerKnot = 16;
constexpr int kFloatsPerVertex = 18;

godot::Transform3D ownerTransform(const godot::Node& player)
{
    auto* ancestor = player.get_parent();
    while (ancestor && !godot::Object::cast_to<godot::Node3D>(ancestor) && !godot::Object::cast_to<godot::Viewport>(ancestor))
        ancestor = ancestor->get_parent();
    if (const auto* spatial = godot::Object::cast_to<godot::Node3D>(ancestor); spatial && spatial->is_inside_tree())
        return spatial->get_global_transform();
    return {};
}

void put(std::vector<float>& out, const godot::Vector3& value)
{
    out.push_back(static_cast<float>(value.x));
    out.push_back(static_cast<float>(value.y));
    out.push_back(static_cast<float>(value.z));
}

// Knots of a Path3D in owner space, with the closed flag appended (it is part of what was sent).
std::vector<float> pathKnots(const godot::Path3D& path, const godot::Transform3D& toOwner, bool& closed)
{
    auto knots = std::vector<float>{};
    closed = false;
    const auto curve = path.get_curve();
    if (!curve.is_valid() || curve->get_point_count() < 2 || !path.is_inside_tree()) return knots;
    const auto transform = toOwner * path.get_global_transform();
    closed = curve->is_closed();
    for (auto point = 0; point < curve->get_point_count(); ++point) {
        put(knots, transform.xform(curve->get_point_position(point)));
        put(knots, transform.basis.xform(curve->get_point_in(point)));
        put(knots, transform.basis.xform(curve->get_point_out(point)));
        put(knots, godot::Vector3{});
        knots.push_back(static_cast<float>(curve->get_point_tilt(point)));
        put(knots, godot::Vector3{1, 1, 1});
    }
    return knots;
}
}

void LiberaEffectPlayer::set_point_set_splines(const String& slot, const godot::Array& paths)
{
    auto& bound = splineBindings_[std::string(slot.utf8().get_data())];
    bound.clear();
    for (auto index = 0; index < paths.size(); ++index)
        if (auto* path = godot::Object::cast_to<godot::Path3D>(paths[index].operator godot::Object*())) bound.push_back(godot::ObjectID(path->get_instance_id()));
}

void LiberaEffectPlayer::set_point_set_points(const String& slot, const godot::PackedVector3Array& positions, const godot::PackedColorArray& colors)
{
    // World positions to owner space; normal +Y, tangent +X, color per point (white without).
    const auto toOwner = ownerTransform(*this).affine_inverse();
    auto& entry = pointSetPoints_[std::string(slot.utf8().get_data())];
    entry.vertices.assign(static_cast<std::size_t>(positions.size()) * kFloatsPerVertex, 0.0f);
    for (auto index = 0; index < positions.size(); ++index) {
        auto* vertex = entry.vertices.data() + static_cast<std::size_t>(index) * kFloatsPerVertex;
        const auto position = toOwner.xform(positions[index]);
        vertex[0] = static_cast<float>(position.x);
        vertex[1] = static_cast<float>(position.y);
        vertex[2] = static_cast<float>(position.z);
        vertex[4] = 1;
        vertex[6] = 1;
        vertex[9] = 1;
        const auto color = index < colors.size() ? colors[index] : godot::Color(1, 1, 1, 1);
        vertex[14] = color.r;
        vertex[15] = color.g;
        vertex[16] = color.b;
        vertex[17] = color.a;
    }
    entry.dirty = true;
}

Result LiberaEffectPlayer::publishPointSetCurves(SpawnableHost& host) const
{
    const auto slots = host.pointSetCurveSlots();
    if (!slots.empty()) {
        const auto toOwner = ownerTransform(*this).affine_inverse();
        auto defaults = std::vector<const godot::Path3D*>{};
        if (auto* parent = get_parent()) {
            if (const auto* own = godot::Object::cast_to<godot::Path3D>(parent)) defaults.push_back(own);
            for (auto child = 0; child < parent->get_child_count(); ++child)
                if (const auto* path = godot::Object::cast_to<godot::Path3D>(parent->get_child(child))) defaults.push_back(path);
        }
        for (const auto& slot : slots) {
            auto paths = std::vector<const godot::Path3D*>{};
            if (const auto bound = splineBindings_.find(slot.name); bound != splineBindings_.end()) {
                for (const auto id : bound->second) paths.push_back(godot::Object::cast_to<godot::Path3D>(godot::ObjectDB::get_instance(id)));
            } else paths = defaults;
            for (auto index = 0u; index < slot.count; ++index) {
                auto closed = false;
                auto knots = index < paths.size() && paths[index] ? pathKnots(*paths[index], toOwner, closed) : std::vector<float>{};
                const auto count = static_cast<std::uint32_t>(knots.size() / kFloatsPerKnot);
                knots.push_back(closed ? 1.0f : 0.0f);
                const auto key = slot.name + "#" + std::to_string(index);
                if (const auto sent = sentSplineKnots_.find(key); sent != sentSplineKnots_.end() && sent->second == knots) continue;
                const auto result = host.setPointSetCurve(slot.name.c_str(), index, 0, closed, count ? knots.data() : nullptr, count);
                if (result != Result::Ok) return result;
                sentSplineKnots_[key] = std::move(knots);
            }
        }
    }
    for (auto& [slot, points] : pointSetPoints_) {
        if (!points.dirty) continue;
        const auto count = static_cast<std::uint32_t>(points.vertices.size() / kFloatsPerVertex);
        const auto result = host.setPointSetPoints(slot.c_str(),
            count ? reinterpret_cast<const LiberaProceduralModelVertex*>(points.vertices.data()) : nullptr, count);
        if (result != Result::Ok) return result;
        points.dirty = false;
    }
    return Result::Ok;
}
}
