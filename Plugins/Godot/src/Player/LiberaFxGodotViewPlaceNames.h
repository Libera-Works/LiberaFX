// #125: every public name of the View Place (docs/design/ui-effects.md §2.2), so that a rename is a change here, in
// doc_classes/LiberaFxViewPlace.xml and in the guide. The class is named by its C++ class.
#pragma once

namespace liberafx::godot_adapter::view_place_names {
inline constexpr auto kLbAddViewPlace = "add_view_place";
inline constexpr auto kLbAddEffect = "add_effect";
inline constexpr auto kLbPlaceToWorld = "place_to_world";
inline constexpr auto kLbView = "view";
inline constexpr auto kLbPixelsPerMetre = "pixels_per_metre";
inline constexpr auto kLbHeightInMetres = "height_in_metres";
inline constexpr auto kLbMargin = "margin";
inline constexpr auto kLbFollowCanvas = "follow_canvas";
// The Input Property (Vector2, metres) of an effect that asks for the size of its place.
inline constexpr auto kLbPlaceSize = "PlaceSize";
} // namespace liberafx::godot_adapter::view_place_names
