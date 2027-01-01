// World Field glue for Godot (world-layers.md §8): LiberaFieldSource registers a tagged shape that
// effects collect (Collect External Shapes, W7a); LiberaFieldReceiver reads the published Fields
// (W7b) and pushes its parent RigidBody3D; the shared world applies Field physics events (part 3).
#include "LiberaFxGodotPlayer.h"
#include "../Renderer/LiberaFxGodotWorld.h"
#include <godot_cpp/classes/physics_direct_body_state3d.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_server3d.hpp>
#include <godot_cpp/classes/physics_shape_query_parameters3d.hpp>
#include <godot_cpp/classes/rigid_body3d.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_set>

namespace liberafx::godot_adapter {

using godot::PackedStringArray;
using godot::Vector3;
using godot::Variant;

namespace {
// Tags as shared names (at most 64), when a node gets them (#593).
std::vector<NameId> tagNames(const PackedStringArray& tags)
{
    auto names = std::vector<NameId>{};
    for (auto i = int64_t{}; i < tags.size() && names.size() < 64; ++i)
        if (!tags[i].is_empty()) names.push_back(sharedName(tags[i].utf8().get_data()));
    return names;
}
Vector3 vector(const double value[3]) { return Vector3(float(value[0]), float(value[1]), float(value[2])); }
// Where a force of ours reaches a body: its centre of mass in the world.
Vector3 middleOf(const godot::RigidBody3D& body)
{
    const auto* state = godot::PhysicsServer3D::get_singleton()->body_get_direct_state(body.get_rid());
    return body.get_global_position() + (state ? state->get_center_of_mass() : Vector3());
}
}

bool LiberaSharedEffectWorld::set_external_shape(uint64_t id, SharedNames tags, const ExternalFieldShape& shape)
{
    return world_ && world_->setExternalShape(id, tags, shape, basis_) == Result::Ok;
}

void LiberaSharedEffectWorld::takeShapes(FieldShapes& source)
{
    if (std::find(shapes_.begin(), shapes_.end(), &source) == shapes_.end()) shapes_.push_back(&source);
}

void LiberaSharedEffectWorld::forgetShapes(FieldShapes& source) { shapes_.erase(std::remove(shapes_.begin(), shapes_.end(), &source), shapes_.end()); }

void LiberaSharedEffectWorld::remove_external_shape(uint64_t id)
{
    if (world_) world_->removeExternalShape(id);
}

bool LiberaSharedEffectWorld::query_fields(SharedNames tags, int mode, int combine, const Vector3& position,
                                           FieldQueryResult& out) const
{
    out = {};
    if (!world_ || mode < 0 || mode > 2 || combine < 0 || combine > 2) return false;
    const double p[3] = {position.x, position.y, position.z};
    return world_->queryFields(tags, static_cast<uint8_t>(mode), static_cast<uint8_t>(combine), p,
                               basis_, out) == Result::Ok;
}

// Each event pushes the bodies in the World3D of its effect; Core says by how much.
void LiberaSharedEffectWorld::applyPhysicsEvents(const StageItem* items, std::size_t count)
{
    const auto total = world_->physicsEvents(nullptr, 0, basis_);
    if (total == 0) return;
    physics_.resize(std::min<std::size_t>(total, 256));
    world_->physicsEvents(physics_.data(), physics_.size(), basis_);
    for (const auto& event : physics_) {
        if (!(event.radius > 0) || event.speed == 0) continue;
        const auto* item = std::find_if(items, items + count, [&](const StageItem& one) { return one.host == event.host; });
        const auto* effect = item != items + count ? LiberaFxEffect::of(item->user) : nullptr;
        const auto world3d = effect ? worldOf(*effect) : Ref<godot::World3D>{};
        auto* space = world3d.is_valid() ? world3d->get_direct_space_state() : nullptr;
        if (!space) continue;
        Ref<godot::SphereShape3D> sphere;
        sphere.instantiate();
        sphere->set_radius(static_cast<float>(event.radius));
        Ref<godot::PhysicsShapeQueryParameters3D> query;
        query.instantiate();
        query->set_shape(sphere);
        query->set_transform(godot::Transform3D(godot::Basis(), vector(event.position)));
        const auto hits = space->intersect_shape(query, 256);
        auto pushed = std::unordered_set<uint64_t>{};
        for (auto i = int64_t{}; i < hits.size(); ++i) {
            const Dictionary hit = hits[i];
            auto* body = godot::Object::cast_to<godot::RigidBody3D>(static_cast<godot::Object*>(hit.get("collider", Variant())));
            if (!body || body->is_freeze_enabled() || !pushed.insert(body->get_instance_id()).second) continue;
            const auto middle = middleOf(*body);
            const double at[3] = {middle.x, middle.y, middle.z};
            double velocity[3];
            fieldPush(event, at, velocity);
            body->apply_central_impulse(vector(velocity) * body->get_mass());
        }
    }
}

// Gives the shared world its shape each time before the effects step. Actor Field
// (#100, docs/design/actor-field.md): one shape per listed bone of a Skeleton3D, a strength multiplier,
// four Channels effects read, effects that ignore it, and enabled (off removes its shapes).
class LiberaFieldSource final : public godot::Node3D, public FieldShapes {
    GDCLASS(LiberaFieldSource, godot::Node3D)
    PackedStringArray tags_;
    std::vector<NameId> tagNames_;
    int shape_ = 0; // 0 sphere, 1 capsule (along local Y, like CapsuleShape3D), 2 box
    double radius_ = 0.5, height_ = 2;
    Vector3 boxSize_ = Vector3(1, 1, 1);
    bool enabled_ = true;
    double strength_ = 1;
    godot::Vector4 channels_;
    PackedStringArray bones_;
    godot::NodePath skeleton_;
    godot::TypedArray<godot::NodePath> ignored_;
    std::vector<Vector3> last_, velocities_;
    std::vector<bool> hasLast_;
    int registered_ = 0;
    // Entry i: a stable id from this node and i.
    uint64_t id(int entry) const
    {
        return ((static_cast<uint64_t>(get_instance_id()) << 16) | 0x4c46470000000000ull) + static_cast<uint64_t>(entry);
    }
    void removeShapes(LiberaSharedEffectWorld* shared, int keep)
    {
        if (shared)
            for (auto entry = keep; entry < registered_; ++entry) shared->remove_external_shape(id(entry));
        registered_ = std::min(registered_, keep);
        last_.resize(std::min<std::size_t>(last_.size(), static_cast<std::size_t>(keep)));
        hasLast_.resize(last_.size());
        velocities_.resize(last_.size());
    }
    int entries() const { return std::max<int>(1, static_cast<int>(bones_.size())); }
    // Where entry i stands. Nowhere with a missing skeleton or bone.
    std::optional<godot::Transform3D> place(int entry, godot::Skeleton3D* bones) const
    {
        if (bones_.is_empty()) return get_global_transform();
        const auto bone = bones ? bones->find_bone(bones_[entry]) : -1;
        if (bone < 0) return {};
        return bones->get_global_transform() * bones->get_bone_global_pose(bone);
    }
    // The Skeleton3D of bones: the given path, else the nearest ancestor.
    godot::Skeleton3D* skeleton() const
    {
        if (!skeleton_.is_empty()) return godot::Object::cast_to<godot::Skeleton3D>(get_node_or_null(skeleton_));
        for (auto* node = get_parent(); node; node = node->get_parent())
            if (auto* found = godot::Object::cast_to<godot::Skeleton3D>(node)) return found;
        return nullptr;
    }

protected:
    static void _bind_methods()
    {
        using godot::ClassDB;
        using godot::D_METHOD;
        using godot::PropertyInfo;
        ClassDB::bind_method(D_METHOD("set_tags", "tags"), &LiberaFieldSource::set_tags);
        ClassDB::bind_method(D_METHOD("get_tags"), &LiberaFieldSource::get_tags);
        ClassDB::bind_method(D_METHOD("set_shape", "shape"), &LiberaFieldSource::set_shape);
        ClassDB::bind_method(D_METHOD("get_shape"), &LiberaFieldSource::get_shape);
        ClassDB::bind_method(D_METHOD("set_radius", "radius"), &LiberaFieldSource::set_radius);
        ClassDB::bind_method(D_METHOD("get_radius"), &LiberaFieldSource::get_radius);
        ClassDB::bind_method(D_METHOD("set_height", "height"), &LiberaFieldSource::set_height);
        ClassDB::bind_method(D_METHOD("get_height"), &LiberaFieldSource::get_height);
        ClassDB::bind_method(D_METHOD("set_box_size", "size"), &LiberaFieldSource::set_box_size);
        ClassDB::bind_method(D_METHOD("get_box_size"), &LiberaFieldSource::get_box_size);
        ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &LiberaFieldSource::set_enabled);
        ClassDB::bind_method(D_METHOD("get_enabled"), &LiberaFieldSource::get_enabled);
        ClassDB::bind_method(D_METHOD("set_strength", "strength"), &LiberaFieldSource::set_strength);
        ClassDB::bind_method(D_METHOD("get_strength"), &LiberaFieldSource::get_strength);
        ClassDB::bind_method(D_METHOD("set_channels", "channels"), &LiberaFieldSource::set_channels);
        ClassDB::bind_method(D_METHOD("get_channels"), &LiberaFieldSource::get_channels);
        ClassDB::bind_method(D_METHOD("set_bones", "bones"), &LiberaFieldSource::set_bones);
        ClassDB::bind_method(D_METHOD("get_bones"), &LiberaFieldSource::get_bones);
        ClassDB::bind_method(D_METHOD("set_skeleton", "skeleton"), &LiberaFieldSource::set_skeleton);
        ClassDB::bind_method(D_METHOD("get_skeleton"), &LiberaFieldSource::get_skeleton);
        ClassDB::bind_method(D_METHOD("set_ignored_effects", "effects"), &LiberaFieldSource::set_ignored_effects);
        ClassDB::bind_method(D_METHOD("get_ignored_effects"), &LiberaFieldSource::get_ignored_effects);
        ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "tags"), "set_tags", "get_tags");
        ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", godot::PROPERTY_HINT_ENUM, "Sphere,Capsule,Box"), "set_shape", "get_shape");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius", godot::PROPERTY_HINT_RANGE, "0,1000,0.01,or_greater"), "set_radius", "get_radius");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height", godot::PROPERTY_HINT_RANGE, "0,1000,0.01,or_greater"), "set_height", "get_height");
        ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "box_size"), "set_box_size", "get_box_size");
        ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "strength"), "set_strength", "get_strength");
        ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "channels"), "set_channels", "get_channels");
        ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "bones"), "set_bones", "get_bones");
        ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "skeleton", godot::PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_skeleton",
                     "get_skeleton");
        ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "ignored_effects", godot::PROPERTY_HINT_TYPE_STRING,
                                  godot::String::num_int64(Variant::NODE_PATH) + "/" + godot::String::num_int64(godot::PROPERTY_HINT_NODE_PATH_VALID_TYPES) +
                                      ":LiberaFxEffect"),
                     "set_ignored_effects", "get_ignored_effects");
    }
    void _notification(int what)
    {
        if (what == NOTIFICATION_READY) set_process_internal(true); // #508: a script may have a _process of its own
        if (what == NOTIFICATION_INTERNAL_PROCESS) process(get_process_delta_time());
        if (what == NOTIFICATION_EXIT_TREE) {
            auto* shared = LiberaSharedEffectWorld::existing(*this);
            removeShapes(shared, 0);
            if (shared) shared->forgetShapes(*this);
        }
    }

public:
    void set_tags(const PackedStringArray& value) { tags_ = value; tagNames_ = tagNames(value); }
    PackedStringArray get_tags() const { return tags_; }
    void set_shape(int value) { shape_ = std::clamp(value, 0, 2); }
    int get_shape() const { return shape_; }
    void set_radius(double value) { radius_ = std::max(0.0, value); }
    double get_radius() const { return radius_; }
    void set_height(double value) { height_ = std::max(0.0, value); }
    double get_height() const { return height_; }
    void set_box_size(const Vector3& value) { boxSize_ = value.abs(); }
    Vector3 get_box_size() const { return boxSize_; }
    void set_enabled(bool value) { enabled_ = value; }
    bool get_enabled() const { return enabled_; }
    void set_strength(double value) { strength_ = std::isfinite(value) ? value : 0.0; }
    double get_strength() const { return strength_; }
    void set_channels(const godot::Vector4& value) { channels_ = value; }
    godot::Vector4 get_channels() const { return channels_; }
    void set_bones(const PackedStringArray& value) { bones_ = value; }
    PackedStringArray get_bones() const { return bones_; }
    void set_skeleton(const godot::NodePath& value) { skeleton_ = value; }
    godot::NodePath get_skeleton() const { return skeleton_; }
    void set_ignored_effects(const godot::TypedArray<godot::NodePath>& value) { ignored_ = value; }
    godot::TypedArray<godot::NodePath> get_ignored_effects() const { return ignored_; }

    // How fast the shapes move. The world asks for the shapes when the effects step.
    void process(double delta)
    {
        if (auto* shared = LiberaSharedEffectWorld::of(*this)) shared->takeShapes(*this);
        if (!enabled_) return;
        auto* bones = bones_.is_empty() ? nullptr : skeleton();
        const auto count = static_cast<std::size_t>(entries());
        last_.resize(count);
        hasLast_.resize(count);
        velocities_.resize(count);
        for (auto entry = std::size_t{}; entry < count; ++entry) {
            const auto at = place(static_cast<int>(entry), bones);
            velocities_[entry] = at && hasLast_[entry] && delta > 0 ? (at->origin - last_[entry]) / static_cast<float>(delta) : Vector3();
            hasLast_[entry] = at.has_value();
            if (at) last_[entry] = at->origin;
        }
    }

    void publish(LiberaSharedEffectWorld& shared) override
    {
        if (!enabled_) {
            removeShapes(&shared, 0);
            return;
        }
        // Resolved at each step: an effect that the game has just started, also again, is ignored from its first step on.
        std::vector<const SpawnableHost*> ignored;
        for (auto i = int64_t{}; i < ignored_.size() && ignored.size() < kLbMaxIgnoredEffects; ++i) {
            auto* player = godot::Object::cast_to<LiberaFxEffect>(get_node_or_null(ignored_[i]));
            const auto* host = player ? player->field_host() : nullptr;
            if (host && std::find(ignored.begin(), ignored.end(), host) == ignored.end()) ignored.push_back(host);
        }
        auto* bones = bones_.is_empty() ? nullptr : skeleton();
        const auto count = entries();
        for (auto entry = 0; entry < count; ++entry) {
            const auto at = place(entry, bones);
            if (!at) {
                shared.remove_external_shape(id(entry));
                continue;
            }
            const auto& transform = *at;
            const auto position = transform.origin;
            const auto velocity = static_cast<std::size_t>(entry) < velocities_.size() ? velocities_[entry] : Vector3();
            const auto scale = transform.basis.get_scale().abs();
            auto native = ExternalFieldShape{};
            const Vector3 x = transform.basis.get_column(0).normalized(), y = transform.basis.get_column(1).normalized(),
                          z = transform.basis.get_column(2).normalized();
            // The third axis is the up axis (local Y) for every shape: capsules run along it and Push Around turns around it.
            const Vector3 axes[3] = {x, z, y};
            for (auto k = 0; k < 3; ++k) {
                native.center[k] = position[k];
                native.velocity[k] = velocity[k];
                for (auto axis = 0; axis < 3; ++axis) native.axes[axis][k] = axes[axis][k];
            }
            if (shape_ == 1) {
                native.type = 1;
                const auto r = radius_ * std::max(scale.x, scale.z);
                native.extent[0] = r;
                native.extent[2] = std::max(0.0, height_ * 0.5 * scale.y - r);
            } else if (shape_ == 2) {
                native.type = 2;
                native.extent[0] = boxSize_.x * scale.x * 0.5;
                native.extent[1] = boxSize_.z * scale.z * 0.5;
                native.extent[2] = boxSize_.y * scale.y * 0.5;
            } else {
                native.type = 0;
                native.extent[0] = radius_ * std::max({scale.x, scale.y, scale.z});
            }
            native.strength = strength_;
            for (auto k = 0; k < 4; ++k) native.channels[k] = channels_[k];
            native.ignoredEffects = ignored.data();
            native.ignoredEffectCount = ignored.size();
            shared.set_external_shape(id(entry), {tagNames_.data(), tagNames_.size()}, native);
        }
        removeShapes(&shared, count);
        registered_ = count;
    }
};

// Reads the published Fields at its position; with a RigidBody3D parent, pushes it by Force × Force Scale.
class LiberaFieldReceiver final : public godot::Node3D {
    GDCLASS(LiberaFieldReceiver, godot::Node3D)
    PackedStringArray tags_;
    std::vector<NameId> tagNames_;
    int match_ = 0, combine_ = 0;
    double forceScale_ = 1;
    Dictionary last_;

protected:
    static void _bind_methods()
    {
        using godot::ClassDB;
        using godot::D_METHOD;
        using godot::PropertyInfo;
        ClassDB::bind_method(D_METHOD("set_tags", "tags"), &LiberaFieldReceiver::set_tags);
        ClassDB::bind_method(D_METHOD("get_tags"), &LiberaFieldReceiver::get_tags);
        ClassDB::bind_method(D_METHOD("set_match", "match"), &LiberaFieldReceiver::set_match);
        ClassDB::bind_method(D_METHOD("get_match"), &LiberaFieldReceiver::get_match);
        ClassDB::bind_method(D_METHOD("set_combine", "combine"), &LiberaFieldReceiver::set_combine);
        ClassDB::bind_method(D_METHOD("get_combine"), &LiberaFieldReceiver::get_combine);
        ClassDB::bind_method(D_METHOD("set_force_scale", "scale"), &LiberaFieldReceiver::set_force_scale);
        ClassDB::bind_method(D_METHOD("get_force_scale"), &LiberaFieldReceiver::get_force_scale);
        ClassDB::bind_method(D_METHOD("query_at", "position"), &LiberaFieldReceiver::query_at);
        ClassDB::bind_method(D_METHOD("get_last_sample"), &LiberaFieldReceiver::get_last_sample);
        ClassDB::bind_method(D_METHOD("get_last_physics_event_count"), &LiberaFieldReceiver::get_last_physics_event_count);
        ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "tags"), "set_tags", "get_tags");
        ADD_PROPERTY(PropertyInfo(Variant::INT, "match", godot::PROPERTY_HINT_ENUM, "Any Tag,All Tags,None Of The Tags"), "set_match", "get_match");
        ADD_PROPERTY(PropertyInfo(Variant::INT, "combine", godot::PROPERTY_HINT_ENUM, "Add,Strongest,Weakest"), "set_combine", "get_combine");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "force_scale"), "set_force_scale", "get_force_scale");
    }
    void _notification(int what)
    {
        if (what == NOTIFICATION_READY) set_physics_process_internal(true); // #508
        if (what == NOTIFICATION_INTERNAL_PHYSICS_PROCESS) physicsProcess();
    }

public:
    void set_tags(const PackedStringArray& value) { tags_ = value; tagNames_ = tagNames(value); }
    PackedStringArray get_tags() const { return tags_; }
    void set_match(int value) { match_ = std::clamp(value, 0, 2); }
    int get_match() const { return match_; }
    void set_combine(int value) { combine_ = std::clamp(value, 0, 2); }
    int get_combine() const { return combine_; }
    void set_force_scale(double value) { forceScale_ = value; }
    double get_force_scale() const { return forceScale_; }
    Dictionary get_last_sample() const { return last_; }

    // The published Fields at any position (what the last Libera frame published), in Godot units and axes.
    Dictionary query_at(const Vector3& position)
    {
        auto result = FieldQueryResult{};
        auto* shared = LiberaSharedEffectWorld::of(*this);
        if (shared) shared->query_fields({tagNames_.data(), tagNames_.size()}, match_, combine_, position, result);
        Dictionary sample;
        sample["influence"] = result.influence;
        sample["inside"] = result.inside != 0;
        sample["distance"] = result.distance;
        sample["count"] = static_cast<int64_t>(result.count);
        sample["direction"] = vector(result.direction);
        sample["nearest"] = vector(result.nearest);
        sample["force"] = vector(result.force);
        return sample;
    }
    int64_t get_last_physics_event_count()
    {
        auto* shared = LiberaSharedEffectWorld::of(*this);
        return shared ? static_cast<int64_t>(shared->last_physics_events().size()) : 0;
    }

    void physicsProcess()
    {
        auto* body = godot::Object::cast_to<godot::RigidBody3D>(get_parent());
        last_ = query_at(body ? middleOf(*body) : get_global_position());
        const Vector3 force = last_["force"];
        if (forceScale_ != 0 && body && !body->is_freeze_enabled() && force != Vector3())
            body->apply_central_force(force * static_cast<float>(forceScale_) * body->get_mass());
    }
};

void registerFieldNodes()
{
    godot::ClassDB::register_class<LiberaFieldSource>();
    godot::ClassDB::register_class<LiberaFieldReceiver>();
}

}
