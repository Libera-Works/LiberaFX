// What is read of the draws of an effect before it plays: once while its package resource is loaded, as its plan is (#394). The rules
// are the same in every engine: docs/design/limits-and-costs.md, "The draws of an effect are read once".
#pragma once
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotRender.h"
#include "../Gpu/LiberaFxGodotProjectShader.h"

namespace liberafx::godot_adapter {

// What the reading depended on besides the package: another one reads again. Main thread.
class DrawInputs final {
public:
    DrawInputs() = default;
    DrawInputs(std::uint32_t featureLevel, const godot::String& view, const MeshBindings& meshes, const TextureBindings& textures,
        const MaterialBindings& materials);
    // Whether the project's assets are the same objects, and have what a reading asks them for as they had it then.
    auto same(std::uint32_t featureLevel, const godot::String& view, const MeshBindings& meshes, const TextureBindings& textures,
        const MaterialBindings& materials) const -> bool;

private:
    auto facts() const -> std::vector<std::uint64_t>; // of the assets held here, always in the same order
    std::uint32_t featureLevel_ = 0;
    godot::String view_; // of the View Place, which takes the place of Game
    std::uint64_t slots_ = 0; // render_targets::slotRevision
    std::shared_ptr<const project_shader::Interpreter> interpreter_;
    MeshBindings meshes_;
    TextureBindings textures_;
    MaterialBindings materials_;
    std::vector<std::uint64_t> facts_;
};

struct PreparedDraws final {
    PreparedDraws();
    ~PreparedDraws();
    PreparedDraws(const PreparedDraws&) = delete;
    auto operator=(const PreparedDraws&) -> PreparedDraws& = delete;

    DrawInputs inputs;
    std::shared_ptr<const gpu_detail::GpuScopes> gpu;
    std::shared_ptr<const PackageRenderRenderer::Draws> cpu;
    std::uint32_t viewLayers = 0; // of the Render Views that they draw into

    static auto read() noexcept -> std::uint64_t;  // how many there have been
    static auto alive() noexcept -> std::uint64_t; // and how many there are
};

} // namespace liberafx::godot_adapter
