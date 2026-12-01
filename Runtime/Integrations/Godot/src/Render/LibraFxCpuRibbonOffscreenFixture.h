#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <memory>

namespace liberafx::godot_adapter {
struct CpuRibbonFixtureState;

// Test-hook-only offscreen verifier, never a scene renderer/player.
class LibraCpuRibbonOffscreenFixture final : public godot::RefCounted {
    GDCLASS(LibraCpuRibbonOffscreenFixture, godot::RefCounted)
public:
    static void _bind_methods();
    ~LibraCpuRibbonOffscreenFixture() override;
    auto start(const godot::PackedByteArray& fixture) -> bool;
    auto restart() -> bool;
    auto pixels() -> godot::PackedByteArray;
    auto pixelsForFrame(int frameIndex) -> godot::PackedByteArray;
    auto retireFrame(int frameIndex) -> int;
    auto advanceFrame(int frameIndex, double at, double delta) -> int;
    auto finish() -> bool;
    auto finishForce() -> bool;
private:
    auto startImpl(const godot::PackedByteArray& fixture,
        const std::shared_ptr<CpuRibbonFixtureState>& previous) -> bool;
    auto finishImpl(bool force) -> bool;
    std::shared_ptr<CpuRibbonFixtureState> state_;
    bool transitioning_ = false;
};

void registerCpuRibbonOffscreenFixture();
}
