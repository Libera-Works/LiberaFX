#pragma once
// Live Game on Godot (#139): the isolated local spool endpoint, for tuning effects while the real game runs.
// Debug builds only, explicit opt-in, an existing private absolute session root; Core speaks the protocol.
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <memory>

namespace liberafx::host {
class LiveGameSession;
class LiveGameEndpoint;
}

namespace liberafx::godot_adapter {

class LiberaFxEffect;

class LiberaLiveGameEndpoint final : public godot::Node3D {
    GDCLASS(LiberaLiveGameEndpoint, godot::Node3D)

public:
    LiberaLiveGameEndpoint();
    ~LiberaLiveGameEndpoint() override;
    void set_development_opt_in(bool enabled) { developmentOptIn_ = enabled; }
    bool get_development_opt_in() const { return developmentOptIn_; }
    void set_isolated_session_root(const godot::String& path) { isolatedSessionRoot_ = path; }
    godot::String get_isolated_session_root() const { return isolatedSessionRoot_; }
    // Engine resources for the transferred packages: identity -> Mesh, Texture2D or Material.
    void set_resource_bindings(const godot::Dictionary& bindings) { resourceBindings_ = bindings; }
    godot::Dictionary get_resource_bindings() const { return resourceBindings_; }
    bool start_endpoint();
    void pump_endpoint();
    void stop_endpoint();
    godot::String get_endpoint_directory() const { return endpointDirectory_; }
    godot::String get_last_error() const { return lastError_; }
    // Live playbacks: target, label, finished, render_count, player (local diagnostics only).
    godot::Array list_instances() const;
    void _ready() override;
    void _process(double delta) override;
    void _exit_tree() override;

protected:
    static void _bind_methods();

private:
    class Engine;
    void applyBindings(LiberaFxEffect& player) const;
    bool developmentOptIn_ = false;
    godot::String isolatedSessionRoot_;
    godot::Dictionary resourceBindings_;
    godot::String endpointDirectory_, lastError_;
    std::unique_ptr<host::LiveGameSession> session_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<host::LiveGameEndpoint> endpoint_;
};

void registerLiveGameClasses();
// LiberaPreviewConnection. The library of release templates has LiberaFxGodotNoPreview.cpp in place of the live preview.
void registerPreviewConnection();

} // namespace liberafx::godot_adapter
