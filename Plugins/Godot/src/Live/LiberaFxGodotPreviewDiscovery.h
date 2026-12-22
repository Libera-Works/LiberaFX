#pragma once
// #237: find a running LIBERA FX editor on this PC, as Unreal's "Connect to Libera" does. The editor serves
// \\.\pipe\LiberaFX.Preview.<pid> (same Windows user, LiberaFx.exe): one request line gets the connection
// invitation, another the public TLS certificate. The certificate is checked against the invitation's fingerprint
// by connect_package_local before anything is trusted. Windows only; elsewhere no candidates (paste instead).
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace liberafx::godot_adapter {

class LiberaPreviewDiscovery final : public godot::RefCounted {
    GDCLASS(LiberaPreviewDiscovery, godot::RefCounted)

public:
    // Blocking (at most 2 s per pipe): call it from a Thread. override_pipe is a test pipe name
    // ("LiberaFX.Preview.<anything>"); it skips the LiberaFx.exe check, as Unreal's override does.
    // Returns [{pipe, invitation, certificate}]; get_last_error() says why it is empty.
    godot::Array discover(const godot::String& override_pipe);
    godot::String get_last_error() const { return lastError_; }

protected:
    static void _bind_methods();

private:
    godot::String lastError_;
};

} // namespace liberafx::godot_adapter
