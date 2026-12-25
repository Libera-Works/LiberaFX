#pragma once
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <string>

namespace liberafx::godot_adapter {

// #390: true in a run without a picture (--headless, a dedicated server export): effects advance and send their Signals, and
// nothing is made to be drawn. Asked once. A missing RenderingDevice is another thing: the Compatibility renderer has none
// and draws.
inline auto withoutPicture() -> bool
{
    static const auto answer = [] {
        const auto* display = godot::DisplayServer::get_singleton();
        return display && display->get_name() == godot::String("headless");
    }();
    return answer;
}

// #391 (docs/design/target-renderers.md §12): the renderer in use, by its id in the engine definition (Godot.json); also right
// after Godot fell back to another one. Another renderer keeps its own name, which Core then warns of. It cannot change while
// Godot runs, so it is asked once.
inline auto rendererId() -> const std::string&
{
    static const auto id = [] {
        const auto* server = godot::RenderingServer::get_singleton();
        const auto method = server ? server->get_current_rendering_method() : godot::String{};
        if (method == godot::String("forward_plus")) return std::string("forwardPlus");
        if (method == godot::String("mobile")) return std::string("mobile");
        if (method == godot::String("gl_compatibility")) return std::string("compatibility");
        return std::string(method.utf8().get_data());
    }();
    return id;
}

// The Feature Level of this run for a package: what is off at it is not made. 0: nothing is off.
inline auto featureLevel(const SpawnablePackage& package) -> std::uint32_t
{
    return withoutPicture() ? 0u : featureLevelOf(package, rendererId());
}

} // namespace liberafx::godot_adapter
