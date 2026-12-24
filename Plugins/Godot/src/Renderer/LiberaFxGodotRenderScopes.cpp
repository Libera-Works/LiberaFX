// Render scopes (root and Spawnable instances) and their per-frame update.
#include "LiberaFxGodotSurface.h"
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotRender.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaProceduralMaterialShader.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Host/LbSceneBindings.h"
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter {


using render_detail::sameId;
using render_detail::toReal;
auto PackageRenderRenderer::makeScope(godot::Node& parent,
    const std::vector<Draw>& draws, godot::Node3D*& node,
    std::vector<RenderInstance>& renderables,
    const std::array<std::uint8_t, 16>& container, const std::uint64_t instance) -> Result
{
    node = memnew(godot::Node3D);
    parent.add_child(node);
    renderables.reserve(draws.size());
    for (const auto& draw : draws) {
        auto renderable = RenderInstance{};
        auto result = makeRenderable(*node, draw, renderable, container, instance);
        if (result != Result::Ok) {
            if (auto* scopeParent = node->get_parent()) {
                scopeParent->remove_child(node);
            }
            node->queue_free();
            node = nullptr;
            renderables.clear();
            return result;
        }
        renderables.push_back(std::move(renderable));
    }
    return Result::Ok;
}

auto PackageRenderRenderer::updateScope(SpawnableHost& host,
    const std::vector<Draw>& draws, std::vector<RenderInstance>& renderables,
    const VisualScope* child, double localTime,
    ribbon_adapter::HistoryScope& ribbonHistory, bool& ribbonHidden,
    bool& visibleBeforeRibbonFailure) -> Result
{
    if (draws.size() != renderables.size()) {
        return Result::InvalidBinary;
    }
    auto* scopeNode = child ? child->node : root_;
    if (ribbonHidden && scopeNode) {
        scopeNode->set_visible(visibleBeforeRibbonFailure);
        ribbonHidden = false;
    }
    ribbonHistory.beginUpdate();
    for (auto index = std::size_t{}; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        auto& renderable = renderables[index];
        if (draw.ribbon)
        {
            auto* camera = render_views::cameraFor(draw.sort.view, root_, currentRibbonCamera()); // #128
            auto error = godot::String{};
            if (renderable.ribbon && procedural_ && !draw.proceduralMaterial.empty())
            {
                // #341: the material runs in the strip's pixels.
                const auto* container = child ? child->containerId.data() : nullptr;
                const auto instance = child ? child->instanceId : 0;
                auto blend = procedural_adapter::Blend::Alpha;
                auto doubleSided = true;
                auto lodFade = false, normal = false;
                if (!procedural_->resolveMaterialFormat(container, instance, draw.proceduralMaterial, blend, doubleSided, &lodFade, &normal) ||
                    !procedural_->bindMaterial(container, instance, draw.proceduralMaterial,
                        renderable.ribbon->useProcedural(surface::inView(blend, draw.sort.viewLayer, draw.target.adds), doubleSided, lodFade, normal)))
                    return Result::InvalidBinary;
            }
            else if (renderable.ribbon && procedural_ && !draw.proceduralTexture.empty())
            {
                auto texture = godot::Ref<godot::Texture2D>{};
                if (procedural_->resolveResourceTexture(child ? child->containerId.data() : nullptr, child ? child->instanceId : 0,
                        draw.proceduralTexture, texture))
                    renderable.ribbon->setTexture(texture);
            }
            if (renderable.ribbon)
            {
                for (const auto& parameter : draw.parameters)
                {
                    if (parameter.texture.is_valid()) continue;
                    auto values = std::array<double, 4>{};
                    const auto paramResult = updateInput(host, parameter.input, child, values);
                    if (paramResult != Result::Ok)
                    {
                        return paramResult;
                    }
                    if (parameter.input.width == 1)
                    {
                        renderable.ribbon->setShaderParameter(parameter.name, static_cast<float>(values[0]));
                    }
                    else
                    {
                        renderable.ribbon->setShaderParameter(parameter.name,
                            godot::Vector4(static_cast<float>(values[0]), static_cast<float>(values[1]),
                                static_cast<float>(values[2]), static_cast<float>(values[3])));
                    }
                }
            }
            if (renderable.ribbon)
            {
                renderable.ribbon->setSortAnchor(drawAnchor_); // #262: the scope's anchor
                // #144 stage 5: the scope sits at the instance origin O; its frame relative to the anchor, in double.
                if (auto relative = godot::Transform3D{};
                    effectToHost(coordinates_, {}, relative, effectOrigin_.data(), &drawAnchor_) == Result::Ok)
                    renderable.ribbon->setScopeRelative(relative);
                renderable.ribbon->setBoundsOwner(owner_);
            }
            // #254 / #487: one of the cards of the visibility skip. A slot's layer view draws whatever is in it.
            const auto build = [&](const godot::AABB& box, const godot::Transform3D& placed, bool hasStrip, bool off) {
                const auto seen = !hasStrip || renderable.layer || visibility_.sees(box, placed);
                return visibility_.build(visibility::Tracker::key(draw.nodeId.data(), child ? child->containerId.data() : nullptr,
                                             child ? child->instanceId : 0, 8u), seen, "cpuRibbon", draw.nodeId.data(), off);
            };
            if (!scopeNode || !renderable.ribbon ||
                !renderable.ribbon->update(*scopeNode, host,
                    child ? child->containerId.data() : nullptr,
                    child ? child->instanceId : 0, localTime, camera, ribbonHistory, build, error))
            {
                if (scopeNode && !ribbonHidden)
                {
                    visibleBeforeRibbonFailure = scopeNode->is_visible();
                    scopeNode->set_visible(false);
                    ribbonHidden = true;
                }
                if (scopeNode) {
                    synchronizePresentation();
                }
                godot::UtilityFunctions::push_error(error.is_empty()
                    ? godot::String("Ribbon render scope is unavailable.") : error);
                return Result::InvalidArgument;
            }
            continue;
        }
        return Result::InvalidBinary; // Models draw through their CPU renderers; only ribbons are scope draws.
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
