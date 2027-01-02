// LiberaFxEffect: the renderers of a play, and what the plays of an effect share of them.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotPreparedDraws.h"
#include "../Host/LiberaFxGodotEditor.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "../Renderer/LiberaFxGodotDrawOrder.h"
#include "liberafx/engine/Host/LbEffectPlan.h"

namespace liberafx::godot_adapter {

bool LiberaFxEffect::hasOwnBindings() const
{
    return !bindingMaps_[0].is_empty() || !bindingMaps_[1].is_empty() || !bindingMaps_[2].is_empty() ||
        meshBindings_.size() + textureBindings_.size() + materialBindings_.size() != packageBindings_.size();
}

Result LiberaFxEffect::prepareDraws(const std::shared_ptr<const liberafx::host::EffectPlan>& plan, SpawnableHost& host, Playback& candidate,
    std::uint32_t& viewLayers)
{
    const auto& package = plan->package();
    const auto level = featureLevel(package);
    auto held = Ref<LiberaFxHeldPlan>{};
    // In the editor a shader or a model changes in place.
    if (package_.is_valid() && !candidate.assetOverride && !hasOwnBindings() && !withoutPicture() && !PackageGpuRenderer::withoutRenderingDevice() &&
        !inEditor())
        held = Ref<LiberaFxHeldPlan>(package_->get("plan"));
    if (held.is_valid() && held->plan != plan) held.unref();

    const auto view = placeView_.is_empty() ? renderView_ : placeView_; // #125, #580
    auto views = draw_order::ScopedViews(view);
    playView_ = draw_order::renderView({});
    const auto kept = held.is_valid() && held->draws && held->draws->inputs.same(level, view, meshBindings_, textureBindings_, materialBindings_)
        ? held->draws : nullptr;
    auto gpu = kept ? kept->gpu : nullptr;
    auto cpu = kept ? kept->cpu : nullptr;
    auto result = PackageGpuRenderer::create(*plan, host, textureBindings_, candidate.gpu, gpuError_,
        [this](const draw::Model& model, godot::Ref<godot::Mesh>& mesh, godot::Ref<godot::Material>& material, std::vector<GpuModelInput>& inputs) {
            return PackageRenderRenderer::prepareModelMesh(model, meshBindings_, textureBindings_, materialBindings_, mesh,
                material, inputs);
        },
        [this](const sprites::MaterialSource& renderer, sprites::MaterialChoice& choice) {
            return PackageRenderRenderer::prepareSpriteMaterial(renderer, textureBindings_, materialBindings_, choice);
        }, String(get_name()).utf8().get_data(), &gpu);
    if (result == Result::Ok) {
        result = PackageRenderRenderer::create(*plan, meshBindings_, textureBindings_, materialBindings_,
            candidate.renderer, gpuError_, candidate.gpu.get(), &cpu);
    }
    if (result != Result::Ok)
    {
        const auto missing = host::missingEngineAssets(package, [this](host::EngineAssetKind kind, std::string_view path) {
            return hasResourceBinding(kind, std::string(path)); });
        if (!missing.empty()) gpuError_ = String::utf8(missing.c_str());
        return result;
    }
    viewLayers = kept ? kept->viewLayers : views.layers;
    if (held.is_valid() && !kept)
    {
        const auto draws = std::make_shared<PreparedDraws>();
        draws->inputs = DrawInputs(level, view, meshBindings_, textureBindings_, materialBindings_);
        draws->gpu = gpu;
        draws->cpu = cpu;
        draws->viewLayers = viewLayers;
        held->draws = draws;
    }
    if (candidate.gpu)
        for (const auto& pack : candidate.gpu->nodePacks()) project_shader::note(pack, get_name()); // #326
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
