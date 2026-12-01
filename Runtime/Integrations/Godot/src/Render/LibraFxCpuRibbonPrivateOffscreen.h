#pragma once

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <memory>

namespace liberafx::godot_adapter {

struct CpuRibbonPrivateOffscreenState;

// Test-hook-only real Node3D. Its exclusive viewport never enters a normal
// World3D and only CPU pixels escape. No production Scene support is implied.
class LibraCpuRibbonPrivateOffscreen final : public godot::Node3D {
    GDCLASS(LibraCpuRibbonPrivateOffscreen, godot::Node3D)
public:
    ~LibraCpuRibbonPrivateOffscreen() override;
    auto start(const godot::PackedByteArray& package, const godot::PackedByteArray& projectId,
        const godot::PackedByteArray& resourceId, const godot::String& binding,
        const godot::Ref<godot::ShaderMaterial>& material,
        const godot::Ref<godot::Texture2D>& texture, bool approved) -> bool;
    auto startDiagnostic(const godot::PackedByteArray& package,
        const godot::PackedByteArray& projectId) -> bool;
    // Test-hook-only primitive. Returned reference intentionally escapes only
    // to the isolated fixture; real playback must keep its own snapshot private.
    auto testSnapshotImageTexture(const godot::Ref<godot::Texture2D>& source)
        -> godot::Ref<godot::Texture2D>;
    auto advance(double at, double delta, godot::Camera3D* camera) -> bool;
    auto pixels() -> godot::PackedByteArray;
    auto retire() -> bool;
    auto finish() -> bool;
protected:
    static void _bind_methods();
    void _notification(int what);
private:
    auto startImpl(const godot::PackedByteArray& package, const godot::PackedByteArray& projectId,
        const godot::PackedByteArray& resourceId, const godot::String& binding,
        const godot::Ref<godot::ShaderMaterial>& material,
        const godot::Ref<godot::Texture2D>& texture, bool approved, bool diagnostic) -> bool;
    std::shared_ptr<CpuRibbonPrivateOffscreenState> state_;
    bool transitioning_ = false;
};

void registerCpuRibbonPrivateOffscreen();
}
