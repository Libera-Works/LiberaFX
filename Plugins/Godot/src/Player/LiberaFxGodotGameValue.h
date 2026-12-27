// A value that a game gives to an effect or to the globals (#290, docs/design/game-api.md §3.3).
#pragma once
#include "liberafx/engine/Math/LbNameId.h"
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace liberafx {
struct NamedIoPort;
enum class SpatialValueKind : unsigned;
}

namespace liberafx::godot_adapter {

// Its numbers, and whether Godot gives it as a place or a transform in the world.
struct GameValue final {
    std::array<double, 16> lanes{};
    std::size_t width = 0;
    bool spatial = false;
};
// #593 (docs/design/names.md): the name in a call of the game. A text and a number both become one, so there is one way behind it.
struct GameName final {
    NameId id;
    godot::String text; // empty: the game gave the number alone

    GameName(const godot::String& name) : id(name.utf8().get_data()), text(name) {}
    static GameName of(std::int64_t number)
    {
        auto name = GameName();
        name.id = NameId::of(static_cast<std::uint64_t>(number));
        return name;
    }
    godot::String shown() const { return text.is_empty() && id ? "number " + godot::String::num_int64(static_cast<std::int64_t>(id.value)) : text; }

private:
    GameName() = default;
};
// False: not a type that a value can have.
bool readGameValue(const godot::Variant& value, GameValue& out); // LiberaFxGodotPlayerGameIo.cpp
// The declared kind of a port's value: a World Position, a Matrix, or numbers without coordinates.
std::optional<SpatialValueKind> spatialKindOf(const NamedIoPort* port); // LiberaFxGodotPlayerGameValues.cpp

} // namespace liberafx::godot_adapter
