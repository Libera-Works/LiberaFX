#pragma once
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <array>
#include <memory>

namespace liberafx::godot_adapter {
// #304 render thread: the compute program every Procedural Texture is filled with, made once (sharedCompute).
auto createProceduralTextureProgram(godot::RenderingDevice& device, godot::String& detail) -> bool;

class ProceduralGpu final
{
public:
    using Textures = std::array<godot::Ref<godot::Texture2D>, LIBERA_PIXEL_MAX_TEXTURES>;
    ProceduralGpu();
    ~ProceduralGpu();
    auto initialize(const procedural_adapter::Definition& definition,
        const Textures& textures, godot::String& error) -> bool;
    auto update(const std::vector<float>& rows, double time) -> bool;
    auto texture() const -> godot::Ref<godot::Texture2DRD>;
private:
    struct State;
    std::shared_ptr<State> state_;
};
}
