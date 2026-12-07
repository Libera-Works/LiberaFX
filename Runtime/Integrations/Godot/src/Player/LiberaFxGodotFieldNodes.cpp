// World Field glue for Godot (world-layers.md §8): LiberaFieldSource registers a tagged shape that
// effects collect (Collect External Shapes, W7a); LiberaFieldReceiver reads the published Fields
// (W7b) and pushes its parent RigidBody3D; the shared world applies Field physics events (part 3).
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_shape_query_parameters3d.hpp>
#include <godot_cpp/classes/rigid_body3d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <unordered_set>

namespace liberafx::godot_adapter {

using godot::PackedStringArray;
using godot::Vector3;
using godot::Variant;

namespace {
// Tags as UTF-8 C strings (at most 64) for the native calls.
struct TagList final {
    std::vector<std::string> storage;
    std::vector<const char*> pointers;
    explicit TagList(const PackedStringArray& tags)
    {
        for (auto i = int64_t{}; i < tags.size() && storage.size() < 64; ++i) {
            const auto text = tags[i].utf8();
            if (text.length() > 0) storage.emplace_back(text.get_data());
        }
        for (const auto& tag : storage) pointers.push_back(tag.c_str());
    }
};
Vector3 vector(const double value[3]) { return Vector3(float(value[0]), float(value[1]), float(value[2])); }
}

bool LiberaSharedEffectWorld::set_external_shape(uint64_t id, const PackedStringArray& tags, const ExternalFieldShape& shape)
{
    if (!world_) return false;
    const auto list = TagList(tags);
    return world_->setExternalShape(id, list.pointers.data(), list.pointers.size(), shape, basis_) == Result::Ok;
}

void LiberaSharedEffectWorld::remove_external_shape(uint64_t id)
{
    if (world_) world_->removeExternalShape(id);
}

bool LiberaSharedEffectWorld::query_fields(const PackedStringArray& tags, int mode, int combine, const Vector3& position,
                                           FieldQueryResult& out) const
{
    out = {};
    if (!world_ || mode < 0 || mode > 2 || combine < 0 || combine > 2) return false;
    const auto list = TagList(tags);
    const double p[3] = {position.x, position.y, position.z};
    return world_->queryFields(list.pointers.data(), list.pointers.size(), static_cast<uint8_t>(mode), static_cast<uint8_t>(combine), p,
                               basis_, out) == Result::Ok;
}

// A burst is one velocity change; otherwise an acceleration this physics step.
void LiberaSharedEffectWorld::applyPhysicsEvents()
{
    const auto total = world_->physicsEvents(nullptr, 0, basis_);
    if (total == 0) return;
    physics_.resize(std::min<std::size_t>(total, 256));
    world_->physicsEvents(physics_.data(), physics_.size(), basis_);
    auto* viewport = get_viewport();
    auto world3d = viewport ? viewport->find_world_3d() : Ref<godot::World3D>{};
    auto* space = world3d.is_valid() ? world3d->get_direct_space_state() : nullptr;
    if (!space) return;
    for (const auto& event : physics_) {
        if (!(event.radius > 0) || event.strength == 0) continue;
        const auto center = vector(event.position);
        const auto axis = vector(event.direction);
        Ref<godot::SphereShape3D> sphere;
        sphere.instantiate();
        sphere->set_radius(static_cast<float>(event.radius));
        Ref<godot::PhysicsShapeQueryParameters3D> query;
        query.instantiate();
        query->set_shape(sphere);
        query->set_transform(godot::Transform3D(godot::Basis(), center));
        const auto hits = space->intersect_shape(query, 256);
        auto pushed = std::unordered_set<uint64_t>{};
        for (auto i = int64_t{}; i < hits.size(); ++i) {
            const Dictionary hit = hits[i];
            auto* body = godot::Object::cast_to<godot::RigidBody3D>(static_cast<godot::Object*>(hit.get("collider", Variant())));
            if (!body || body->is_freeze_enabled() || !pushed.insert(body->get_instance_id()).second) continue;
            const auto offset = body->get_global_position() - center;
            const auto weight = std::clamp(1.0f - offset.length() / static_cast<float>(event.radius), 0.0f, 1.0f);
            const auto direction = event.forceMode == 1 ? axis : event.forceMode == 2 ? axis.cross(offset).normalized() : -offset.normalized();
            const auto push = direction * static_cast<float>(event.strength) * weight * body->get_mass();
            if (event.impulse) body->apply_central_impulse(push);
            else body->apply_central_force(push);
        }
    }
}

// Registers its shape with the shared world every frame (before the shared world advances).
class LiberaFieldSource final : public godot::Node3D {
    GDCLASS(LiberaFieldSource, godot::Node3D)
    PackedStringArray tags_;
    int shape_ = 0; // 0 sphere, 1 capsule (along local Y, like CapsuleShape3D), 2 box
    double radius_ = 0.5, height_ = 2;
    Vector3 boxSize_ = Vector3(1, 1, 1);
    Vector3 last_;
    bool hasLast_ = false, registered_ = false;
    uint64_t id() const { return static_cast<uint64_t>(get_instance_id()) | 0x4c46470000000000ull; }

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
        ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "tags"), "set_tags", "get_tags");
        ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", godot::PROPERTY_HINT_ENUM, "Sphere,Capsule,Box"), "set_shape", "get_shape");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius", godot::PROPERTY_HINT_RANGE, "0,1000,0.01,or_greater"), "set_radius", "get_radius");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height", godot::PROPERTY_HINT_RANGE, "0,1000,0.01,or_greater"), "set_height", "get_height");
        ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "box_size"), "set_box_size", "get_box_size");
    }
    void _notification(int what)
    {
        if (what == NOTIFICATION_READY) set_process(true);
        if (what == NOTIFICATION_EXIT_TREE) {
            if (registered_)
                if (auto* shared = LiberaSharedEffectWorld::of(*this)) shared->remove_external_shape(id());
            registered_ = hasLast_ = false;
        }
    }

public:
    void set_tags(const PackedStringArray& value) { tags_ = value; }
    PackedStringArray get_tags() const { return tags_; }
    void set_shape(int value) { shape_ = std::clamp(value, 0, 2); }
    int get_shape() const { return shape_; }
    void set_radius(double value) { radius_ = std::max(0.0, value); }
    double get_radius() const { return radius_; }
    void set_height(double value) { height_ = std::max(0.0, value); }
    double get_height() const { return height_; }
    void set_box_size(const Vector3& value) { boxSize_ = value.abs(); }
    Vector3 get_box_size() const { return boxSize_; }

    void _process(double delta) override
    {
        auto* shared = LiberaSharedEffectWorld::of(*this);
        if (!shared) return;
        const auto transform = get_global_transform();
        const auto position = transform.origin;
        const auto velocity = hasLast_ && delta > 0 ? (position - last_) / static_cast<float>(delta) : Vector3();
        last_ = position;
        hasLast_ = true;
        const auto scale = transform.basis.get_scale().abs();
        auto native = ExternalFieldShape{};
        const Vector3 x = transform.basis.get_column(0).normalized(), y = transform.basis.get_column(1).normalized(),
                      z = transform.basis.get_column(2).normalized();
        // Godot's capsule runs along local Y; the core's along the third axis.
        const Vector3 axes[3] = {x, shape_ == 1 ? z : y, shape_ == 1 ? y : z};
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
            for (auto k = 0; k < 3; ++k) native.extent[k] = boxSize_[k] * scale[k] * 0.5;
        } else {
            native.type = 0;
            native.extent[0] = radius_ * std::max({scale.x, scale.y, scale.z});
        }
        registered_ = shared->set_external_shape(id(), tags_, native);
    }
};

// Reads the published Fields at its position; with a RigidBody3D parent, pushes it by Force × Force Scale.
class LiberaFieldReceiver final : public godot::Node3D {
    GDCLASS(LiberaFieldReceiver, godot::Node3D)
    PackedStringArray tags_;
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
        if (what == NOTIFICATION_READY) set_physics_process(true);
    }

public:
    void set_tags(const PackedStringArray& value) { tags_ = value; }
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
        if (shared) shared->query_fields(tags_, match_, combine_, position, result);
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

    void _physics_process(double) override
    {
        last_ = query_at(get_global_position());
        auto* body = godot::Object::cast_to<godot::RigidBody3D>(get_parent());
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
