// The event object of LiberaFxEffect's signal_received and property_changed, and of bind_script_action's handlers
// (#290, docs/design/game-api.md §3.4). What it holds is a copy: a game may keep it.
#pragma once
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <cstdint>

namespace liberafx::godot_adapter {

class LiberaFxGameIoEvent final : public godot::RefCounted {
    GDCLASS(LiberaFxGameIoEvent, godot::RefCounted)

public:
    // Written by the effect before it emits; read-only for the game.
    struct Data final {
        godot::String name, kindName, containerId, instanceId;
        std::int64_t kind = 0;
        godot::PackedFloat64Array values;
        bool isColor = false;
        godot::Vector3 position;
    };
    void assign(Data data) { data_ = std::move(data); }

    godot::String get_name() const { return data_.name; }
    std::int64_t get_kind() const { return data_.kind; }
    godot::String get_kind_name() const { return data_.kindName; }
    godot::PackedFloat64Array get_values() const { return data_.values; }
    bool get_is_color() const { return data_.isColor; }
    godot::Vector3 get_position() const { return data_.position; }
    godot::String get_container_id() const { return data_.containerId; }
    godot::String get_instance_id_text() const { return data_.instanceId; }

protected:
    static void _bind_methods();

private:
    Data data_;
};

} // namespace liberafx::godot_adapter
