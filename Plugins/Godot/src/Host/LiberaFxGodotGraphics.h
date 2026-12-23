#pragma once
#include <godot_cpp/classes/display_server.hpp>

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

} // namespace liberafx::godot_adapter
