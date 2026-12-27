// The event object of LiberaFxEffect's signal_received and property_changed, of bind_script_action's handlers and of LiberaFxGlobals
// (#290, docs/design/game-api.md §3.4). What it holds is a copy: a game may keep
// it; only get_property answers inside its handler alone.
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
        std::int64_t nameId = 0;
    };
    void assign(Data data) { data_ = std::move(data); }
    void setSource(std::uint64_t effect, std::uint64_t delivery, std::uint32_t properties)
    {
        effect_ = effect;
        delivery_ = delivery;
        properties_ = properties;
    }
    void setGlobal(std::uint64_t effect, std::uint64_t delivery, const godot::String& id)
    {
        effect_ = effect;
        delivery_ = delivery;
        globalId_ = id;
    }

    void setPlay(std::uint64_t play, std::uint64_t instance)
    {
        play_ = static_cast<std::int64_t>(play);
        instance_ = static_cast<std::int64_t>(instance);
    }

    // An Output Property as it was in the step that sent this Signal; null when there is none, and outside the handler.
    godot::Variant get_property(const godot::String& name) const;

    godot::String get_name() const { return data_.name; }
    godot::Object* get_effect() const; // who sent it; null when it is gone
    std::int64_t get_effect_id() const { return play_; }          // #352: one Play of an effect
    std::int64_t get_instance_number() const { return instance_; } // over all groups of the effect; 0: the effect itself
    godot::String get_global_id() const { return globalId_; } // empty: a Signal or property of the effect alone
    std::int64_t get_name_id() const { return data_.nameId; } // #593: LiberaFxEffect.name_id of the name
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
    godot::String globalId_;
    std::uint64_t effect_ = 0, delivery_ = 0;
    std::int64_t play_ = 0, instance_ = 0;
    std::uint32_t properties_ = 0;
};

} // namespace liberafx::godot_adapter
