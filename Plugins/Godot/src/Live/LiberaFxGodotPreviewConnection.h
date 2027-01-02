#pragma once
// #574: Godot's binding of the live preview library (liberafx/LivePreview.h): finding the LIBERA FX editor, the checks, the order of
// the messages and connecting again are Core's. The host is a node with a script (liberafx_live_preview.gd): it has the WebSocket and
// the player, and its methods _on_socket_*, _on_package and so on are what the library calls.
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include "liberafx/LivePreview.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"

#include <deque>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {

class LiberaPreviewConnection final : public godot::RefCounted {
    GDCLASS(LiberaPreviewConnection, godot::RefCounted)

public:
    ~LiberaPreviewConnection() override;
    // Once, before anything else. renderer: the engine's renderer id.
    bool setup(godot::Object* host, const godot::PackedStringArray& capabilities, const godot::String& renderer);

    // All return a LiberaResult. test_pipe is empty, or the pipe of a test, which LiberaFx.exe need not serve.
    int find_editor(const godot::String& test_pipe);
    godot::Array get_found_editors() const; // [{pipe, process_id}] while the state is CHOOSE
    int select_editor(const godot::String& pipe);
    int connect_invitation(const godot::String& invitation, const godot::String& certificate);
    void disconnect_editor();
    int tick(double seconds);
    int send(const godot::String& text);
    void effect_stopped();

    int get_state() const { return static_cast<int>(status().state); }
    int get_problem() const { return static_cast<int>(status().problem); }
    int get_attempt() const { return static_cast<int>(status().attempt); }
    int get_attempt_count() const { return static_cast<int>(status().attemptCount); }
    int64_t get_program_sequence() const { return static_cast<int64_t>(status().programSequence); }

    // The bytes the script's socket must take in one message.
    int get_maximum_message() const { return LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE; }
    int socket_opened(int64_t socket);
    int socket_received(int64_t socket, const godot::PackedByteArray& message, bool is_text);
    int socket_closed(int64_t socket);

protected:
    static void _bind_methods();

private:
    struct Engine;
    struct Statistics {
        std::deque<std::string> texts; // their addresses stay
        std::vector<LiberaLivePreviewCounter> counters;
        std::vector<LiberaLivePreviewGroup> groups;
        std::vector<LiberaLivePreviewBox> boxes;
        std::vector<const char*> reports;
    };

    LiberaLivePreviewStatus status() const;

    LiberaLivePreviewHandle preview_ = nullptr;
    uint64_t host_ = 0; // an object id: the host owns this object
    Statistics statistics_;
};

/// When the previewed effect steps (Core's PreviewClock), for liberafx_package_preview.gd.
class LiberaPreviewClock final : public godot::RefCounted {
    GDCLASS(LiberaPreviewClock, godot::RefCounted)

public:
    void set_time(double seconds) { clock_.setTime(seconds); }
    // The seconds to step by; 0: done for this frame of the engine; below 0: start the effect again, then ask again with time 0.
    double next(double effect_time, int64_t steps, double milliseconds);
    bool is_behind(double effect_time) const { return clock_.isBehind(effect_time); }

protected:
    static void _bind_methods();

private:
    host::PreviewClock clock_;
};

} // namespace liberafx::godot_adapter
