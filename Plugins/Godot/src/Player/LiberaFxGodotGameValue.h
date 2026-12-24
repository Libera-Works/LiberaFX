// A value that a game gives to an effect or to the globals (#290, docs/design/game-api.md §3.3).
#pragma once
#include <godot_cpp/variant/variant.hpp>
#include <array>
#include <cstddef>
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
// False: not a type that a value can have.
bool readGameValue(const godot::Variant& value, GameValue& out); // LiberaFxGodotPlayerGameIo.cpp
// The declared kind of a port's value: a World Position, a Matrix, or numbers without coordinates.
std::optional<SpatialValueKind> spatialKindOf(const NamedIoPort* port); // LiberaFxGodotPlayerGameValues.cpp

} // namespace liberafx::godot_adapter
