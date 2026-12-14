// Shared Point Sets for Godot (docs/design/shared-point-sets.md §8): LiberaPointSource publishes points (and per-point
// attributes) under a shared name; every Libera effect whose External Points reads that name (From = Shared name) gets
// the points of all its publishers. Several nodes may publish under one name: one effect then lights the candles of
// every chandelier. The node follows moves every frame and leaves the name when it leaves the tree. Loading follows
// Godot's: the points exist while the node that carries them is in the tree.
// #203 stage C: the shared world warns once about a name effects read that nothing publishes (a dangling read), and a
// package's dependency table is logged the first time it plays.
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <mutex>
#include <unordered_set>

namespace liberafx::godot_adapter {

using godot::PackedStringArray;
using godot::PackedVector3Array;
using godot::String;
using godot::Vector3;

bool LiberaSharedEffectWorld::set_shared_points(uint64_t publisher, const std::string& name, const std::vector<double>& positions,
                                                const std::vector<std::string>& attributes, const std::vector<float>& values)
{
    if (!world_ && EffectWorld::create({}, world_) != Result::Ok) return false;
    const auto count = positions.size() / 3;
    if (positions.size() != count * 3 || values.size() != count * attributes.size() * 4) return false;
    auto ids = std::vector<std::uint64_t>(count);
    for (auto i = std::size_t{}; i < count; ++i) ids[i] = i;
    auto pointers = std::vector<const char*>{};
    for (const auto& attribute : attributes) pointers.push_back(attribute.c_str());
    return world_->setSharedPoints(publisher, name.c_str(), positions.data(), ids.data(), count, pointers.data(), pointers.size(),
                                   values.data(), basis_) == Result::Ok;
}

void LiberaSharedEffectWorld::remove_shared_point_publisher(uint64_t publisher)
{
    if (world_) world_->removeSharedPointPublisher(publisher);
}

bool LiberaSharedEffectWorld::shared_point_stats(const std::string& name, shared_points::NameStats& out) const
{
    out = {};
    return world_ && world_->sharedPointStats(name.c_str(), out) == Result::Ok;
}

std::vector<std::string> LiberaSharedEffectWorld::dangling_shared_reads() const
{
    auto names = std::vector<std::string>{};
    auto count = std::size_t{};
    if (!world_ || world_->danglingSharedReads(count) != Result::Ok) return names;
    for (auto index = std::size_t{}; index < count; ++index) {
        char text[516]{};
        auto length = std::size_t{};
        if (world_->danglingSharedRead(index, text, sizeof(text), length) == Result::Ok) names.emplace_back(text);
    }
    return names;
}

// Twice a second: a name dangling for a second is warned about once (again after it was published and dangles anew).
void LiberaSharedEffectWorld::reportDanglingReads()
{
    constexpr int64_t patience = 60, every = 30;
    if (++advances_ % every != 0) return;
    const auto now = dangling_shared_reads();
    for (const auto& name : now) {
        const auto since = danglingSince_.emplace(name, advances_).first->second;
        if (advances_ - since >= patience && std::find(danglingWarned_.begin(), danglingWarned_.end(), name) == danglingWarned_.end()) {
            danglingWarned_.push_back(name);
            godot::UtilityFunctions::push_warning(String("LIBERA FX: effects read the shared Point Set name '") + String::utf8(name.c_str()) +
                "', but nothing publishes it. Add a LiberaPointSource with that shared name to the node that owns the points.");
        }
    }
    for (auto item = danglingSince_.begin(); item != danglingSince_.end();) {
        if (std::find(now.begin(), now.end(), item->first) != now.end()) { ++item; continue; }
        danglingWarned_.erase(std::remove(danglingWarned_.begin(), danglingWarned_.end(), item->first), danglingWarned_.end());
        item = danglingSince_.erase(item);
    }
}

void reportPackageDependencies(const SpawnablePackage& package, const std::uint8_t* bytes, std::size_t count)
{
    if (package.dependencies.empty()) return;
    // Once a package content a process (FNV-1a of its bytes): players replay the same package often.
    static std::mutex mutex;
    static std::unordered_set<std::uint64_t> seen;
    auto hash = std::uint64_t{14695981039346656037ull};
    for (auto i = std::size_t{}; i < count; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
    {
        const auto lock = std::lock_guard<std::mutex>(mutex);
        if (!seen.insert(hash).second) return;
    }
    static const char* const channels[] = {"", "particles", "fields", "fluids", "game", "points"};
    auto embedded = 0, resources = 0;
    auto reads = String{}, publishes = String{};
    for (const auto& item : package.dependencies) {
        const auto name = String::utf8(item.name.c_str());
        const auto channel = String(item.category < 6 ? channels[item.category] : "");
        if (item.kind == 1) ++embedded;
        else if (item.kind == 2) {
            ++resources;
            // Hard: a res:// resource that does not exist (nothing is loaded here).
            if (item.strength == 0 && (name.begins_with("res://") || name.begins_with("uid://")) &&
                !godot::ResourceLoader::get_singleton()->exists(name))
                godot::UtilityFunctions::push_warning(String("LIBERA FX: an effect needs ") + name +
                    ", which does not exist. Restore it, export the effect for this project again, or bind a replacement.");
        }
        else {
            auto& list = item.kind == 3 ? reads : publishes;
            if (!list.is_empty()) list += ", ";
            list += channel + String(" ") + name;
        }
    }
    godot::UtilityFunctions::print(String("LIBERA FX: package depends on ") + String::num_int64(static_cast<int64_t>(package.dependencies.size())) +
        ": " + String::num_int64(embedded) + " embedded effect(s), " + String::num_int64(resources) + " resource(s); reads [" + reads +
        "]; publishes [" + publishes + "]");
}

class LiberaPointSource final : public godot::Node3D {
    GDCLASS(LiberaPointSource, godot::Node3D)
    String sharedName_;
    bool enabled_ = true, includeChildren_ = false, published_ = false;
    std::string publishedName_;
    godot::TypedArray<godot::NodePath> points_;
    PackedVector3Array localPoints_, worldPoints_;
    PackedStringArray attributeNames_;
    std::vector<std::vector<godot::Vector4>> attributeValues_;

    uint64_t publisher() const { return 0x4c50000000000000ull ^ static_cast<uint64_t>(get_instance_id()); }

protected:
    static void _bind_methods()
    {
        using godot::ClassDB;
        using godot::D_METHOD;
        using godot::PropertyInfo;
        using godot::Variant;
        ClassDB::bind_method(D_METHOD("set_shared_name", "name"), &LiberaPointSource::set_shared_name);
        ClassDB::bind_method(D_METHOD("get_shared_name"), &LiberaPointSource::get_shared_name);
        ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &LiberaPointSource::set_enabled);
        ClassDB::bind_method(D_METHOD("get_enabled"), &LiberaPointSource::get_enabled);
        ClassDB::bind_method(D_METHOD("set_points", "points"), &LiberaPointSource::set_points);
        ClassDB::bind_method(D_METHOD("get_points"), &LiberaPointSource::get_points);
        ClassDB::bind_method(D_METHOD("set_local_points", "points"), &LiberaPointSource::set_local_points);
        ClassDB::bind_method(D_METHOD("get_local_points"), &LiberaPointSource::get_local_points);
        ClassDB::bind_method(D_METHOD("set_include_children", "include"), &LiberaPointSource::set_include_children);
        ClassDB::bind_method(D_METHOD("get_include_children"), &LiberaPointSource::get_include_children);
        ClassDB::bind_method(D_METHOD("set_world_points", "points"), &LiberaPointSource::set_world_points);
        ClassDB::bind_method(D_METHOD("set_point_attribute", "name", "values"), &LiberaPointSource::set_point_attribute);
        ClassDB::bind_method(D_METHOD("get_published_points"), &LiberaPointSource::get_published_points);
        ClassDB::bind_method(D_METHOD("publish"), &LiberaPointSource::publish);
        ClassDB::bind_method(D_METHOD("unpublish"), &LiberaPointSource::unpublish);
        ClassDB::bind_method(D_METHOD("get_shared_point_stats", "name"), &LiberaPointSource::get_shared_point_stats);
        ClassDB::bind_method(D_METHOD("get_unpublished_shared_point_names"), &LiberaPointSource::get_unpublished_shared_point_names);
        ADD_PROPERTY(PropertyInfo(Variant::STRING, "shared_name"), "set_shared_name", "get_shared_name");
        ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");
        ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "points", godot::PROPERTY_HINT_TYPE_STRING,
                                  String::num_int64(Variant::NODE_PATH) + "/" + String::num_int64(godot::PROPERTY_HINT_NODE_PATH_VALID_TYPES) + ":Node3D"),
                     "set_points", "get_points");
        ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "local_points"), "set_local_points", "get_local_points");
        ADD_PROPERTY(PropertyInfo(Variant::BOOL, "include_children"), "set_include_children", "get_include_children");
    }
    void _notification(int what)
    {
        if (what == NOTIFICATION_READY) set_process(true);
        if (what == NOTIFICATION_EXIT_TREE) unpublish();
    }

public:
    void set_shared_name(const String& value) { sharedName_ = value; }
    String get_shared_name() const { return sharedName_; }
    void set_enabled(bool value) { enabled_ = value; }
    bool get_enabled() const { return enabled_; }
    void set_points(const godot::TypedArray<godot::NodePath>& value) { points_ = value; }
    godot::TypedArray<godot::NodePath> get_points() const { return points_; }
    void set_local_points(const PackedVector3Array& value) { localPoints_ = value; }
    PackedVector3Array get_local_points() const { return localPoints_; }
    void set_include_children(bool value) { includeChildren_ = value; }
    bool get_include_children() const { return includeChildren_; }
    // Points in global space set from a script, after the nodes, local points and children.
    void set_world_points(const PackedVector3Array& value) { worldPoints_ = value; }
    // One value a point, in the order of the points (missing values are 0). Adds the attribute when missing.
    void set_point_attribute(const String& name, const godot::Array& values)
    {
        auto index = attributeNames_.find(name);
        if (index < 0) {
            attributeNames_.push_back(name);
            attributeValues_.emplace_back();
            index = attributeNames_.size() - 1;
        }
        auto& lanes = attributeValues_[static_cast<std::size_t>(index)];
        lanes.clear();
        for (auto i = int64_t{}; i < values.size(); ++i) {
            const auto& value = values[i];
            if (value.get_type() == godot::Variant::VECTOR4) lanes.push_back(value);
            else if (value.get_type() == godot::Variant::VECTOR3) { const Vector3 v = value; lanes.push_back(godot::Vector4(v.x, v.y, v.z, 0)); }
            else lanes.push_back(godot::Vector4(static_cast<godot::real_t>(static_cast<double>(value)), 0, 0, 0));
        }
    }

    PackedVector3Array get_published_points() const
    {
        auto out = PackedVector3Array{};
        for (auto i = int64_t{}; i < points_.size(); ++i)
            if (auto* node = godot::Object::cast_to<godot::Node3D>(get_node_or_null(points_[i]))) out.push_back(node->get_global_position());
        const auto transform = is_inside_tree() ? get_global_transform() : get_transform();
        for (auto i = int64_t{}; i < localPoints_.size(); ++i) out.push_back(transform.xform(localPoints_[i]));
        if (includeChildren_)
            for (auto i = 0; i < get_child_count(); ++i)
                if (auto* child = godot::Object::cast_to<godot::Node3D>(get_child(i))) out.push_back(child->get_global_position());
        out.append_array(worldPoints_);
        return out;
    }

    bool publish()
    {
        auto* shared = is_inside_tree() ? LiberaSharedEffectWorld::of(*this) : nullptr;
        if (!shared) return false;
        if (!enabled_ || sharedName_.is_empty()) {
            unpublish();
            return false;
        }
        const auto name = std::string(sharedName_.utf8().get_data());
        if (published_ && publishedName_ != name) unpublish(); // a renamed source leaves its old name
        const auto points = get_published_points();
        auto positions = std::vector<double>{};
        for (auto i = int64_t{}; i < points.size(); ++i) positions.insert(positions.end(), {points[i].x, points[i].y, points[i].z});
        auto names = std::vector<std::string>{};
        for (auto i = int64_t{}; i < attributeNames_.size(); ++i) names.emplace_back(attributeNames_[i].utf8().get_data());
        auto values = std::vector<float>(static_cast<std::size_t>(points.size()) * names.size() * 4);
        for (auto column = std::size_t{}; column < names.size(); ++column)
            for (auto point = std::size_t{}; point < static_cast<std::size_t>(points.size()) && point < attributeValues_[column].size(); ++point)
                for (auto lane = 0; lane < 4; ++lane)
                    values[(point * names.size() + column) * 4 + lane] = static_cast<float>(attributeValues_[column][point][lane]);
        const auto ok = shared->set_shared_points(publisher(), name, positions, names, values);
        published_ = ok && !points.is_empty();
        publishedName_ = name;
        return ok;
    }

    void unpublish()
    {
        if (!published_) return;
        published_ = false;
        if (auto* shared = is_inside_tree() ? LiberaSharedEffectWorld::of(*this) : nullptr) shared->remove_shared_point_publisher(publisher());
    }

    godot::Dictionary get_shared_point_stats(const String& name)
    {
        auto out = godot::Dictionary{};
        auto* shared = is_inside_tree() ? LiberaSharedEffectWorld::of(*this) : nullptr;
        auto stats = shared_points::NameStats{};
        if (!shared || !shared->shared_point_stats(name.utf8().get_data(), stats)) return out;
        out["publishers"] = static_cast<int64_t>(stats.publishers);
        out["points"] = static_cast<int64_t>(stats.points);
        out["rejected_publishers"] = static_cast<int64_t>(stats.rejectedPublishers);
        out["dropped_points"] = static_cast<int64_t>(stats.droppedPoints);
        out["missing_attributes"] = static_cast<int64_t>(stats.missingAttributes);
        out["readers"] = static_cast<int64_t>(stats.readers);
        return out;
    }

    PackedStringArray get_unpublished_shared_point_names()
    {
        auto out = PackedStringArray{};
        if (auto* shared = is_inside_tree() ? LiberaSharedEffectWorld::of(*this) : nullptr)
            for (const auto& name : shared->dangling_shared_reads()) out.push_back(String::utf8(name.c_str()));
        return out;
    }

    // Every frame, before the shared world (it processes last): the points follow the node.
    void _process(double) override { (void)publish(); }
};

void registerPointSourceNodes()
{
    godot::ClassDB::register_class<LiberaPointSource>();
}

} // namespace liberafx::godot_adapter
