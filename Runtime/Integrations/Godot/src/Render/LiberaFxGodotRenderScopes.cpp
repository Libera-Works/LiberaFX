// Render scopes (root and Spawnable instances) and their per-frame update.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxParticleSprite.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaProceduralMaterialShader.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/procedural/LbParticleMaterial.h"
#include "liberafx/LbSceneBindings.h"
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


using render_detail::makeWhiteTexture;
using render_detail::readAnimation;
using render_detail::readArray;
using render_detail::readInteger;
using render_detail::readNumber;
using render_detail::readString;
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
            auto* camera = currentRibbonCamera();
            auto error = godot::String{};
            if (renderable.ribbon && procedural_ &&
                (!draw.proceduralMaterial.empty() || !draw.proceduralTexture.empty()))
            {
                const auto& resourceId = !draw.proceduralMaterial.empty()
                    ? draw.proceduralMaterial
                    : draw.proceduralTexture;
                auto procTexture = godot::Ref<godot::Texture2D>{};
                auto blend = 0;
                auto doubleSided = true;
                auto emission = 1.0f;
                if (procedural_->resolveResourceTexture(
                        child ? child->containerId.data() : nullptr,
                        child ? child->instanceId : 0,
                        resourceId, procTexture, blend, doubleSided, emission))
                {
                    renderable.ribbon->setTexture(procTexture);
                    if (!draw.proceduralMaterial.empty())
                    {
                        renderable.ribbon->applyProceduralSettings(blend, doubleSided, emission);
                    }
                }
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
            if (!scopeNode || !renderable.ribbon ||
                !renderable.ribbon->update(*scopeNode, host,
                    child ? child->containerId.data() : nullptr,
                    child ? child->instanceId : 0, localTime, camera, ribbonHistory, error))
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
        if (!scopeNode || renderable.mesh.is_null()) {
            return Result::InvalidBinary;
        }
        auto position = std::array<double, 4>{};
        auto rotation = std::array<double, 4>{};
        auto scale = std::array<double, 4>{};
        auto result = updateInput(host, draw.position, child, position);
        if (result == Result::Ok) {
            result = updateInput(host, draw.rotation, child, rotation);
        }
        if (result == Result::Ok) {
            result = updateInput(host, draw.scale, child, scale);
        }
        if (result != Result::Ok) {
            return result;
        }
        if (!draw.sprite) {
            auto p = godot::Vector3{};
            auto r = godot::Vector3{};
            auto s = godot::Vector3{};
            if (!toReal(position[0], p.x) || !toReal(position[1], p.y) ||
                !toReal(position[2], p.z) || !toReal(rotation[0], r.x) ||
                !toReal(rotation[1], r.y) || !toReal(rotation[2], r.z) ||
                !toReal(scale[0], s.x) || !toReal(scale[1], s.y) ||
                !toReal(scale[2], s.z)) {
                return Result::NonFinite;
            }
            auto localTransform = godot::Transform3D{};
            localTransform.basis.set_euler_scale(
                godot::Vector3(r.x, r.y, r.z) * static_cast<godot::real_t>(0.017453292519943295769),
                s);
            localTransform.origin = p;
            auto coordinates = godot::Transform3D{};
            const auto converted = effectToHost(host.coordinateBasis(), {}, coordinates);
            if (converted != Result::Ok) return converted;
            localTransform = localTransform * coordinates.affine_inverse();
            renderable.localTransform = localTransform;
            renderable.submitted = true;
            updateInstance(renderable.instance, *scopeNode, localTransform);
            result = updateMaterials(host, draw, renderable, child);
            if (result != Result::Ok) {
                return result;
            }
            continue;
        }

        auto tint = std::array<double, 4>{};
        auto frameValue = std::array<double, 4>{};
        auto columnsValue = std::array<double, 4>{};
        auto rowsValue = std::array<double, 4>{};
        auto fpsValue = std::array<double, 4>{};
        auto playingValue = std::array<double, 4>{};
        result = updateInput(host, draw.tint, child, tint);
        if (result == Result::Ok) {
            result = updateInput(host, draw.frame, child, frameValue);
        }
        if (result == Result::Ok) {
            result = updateInput(host, draw.columns, child, columnsValue);
        }
        if (result == Result::Ok) {
            result = updateInput(host, draw.rows, child, rowsValue);
        }
        if (result == Result::Ok) {
            result = updateInput(host, draw.fps, child, fpsValue);
        }
        if (result == Result::Ok) {
            result = updateInput(host, draw.playing, child, playingValue);
        }
        if (result != Result::Ok) {
            return result;
        }

        auto uv = std::array<double, 4>{0, 0, 1, 1};
        auto compositionWidth = 1.0;
        auto compositionHeight = 1.0;
        if (draw.animation.version == 2) {
            auto frame = std::uint32_t{};
            auto pose = liberafx::SpritePose{};
            if (!liberafx::sampleSpriteComposition(
                    localTime, draw.animation.fps, draw.animation.durationFrames,
                    draw.animation.loop, draw.animation.durations.data(),
                    static_cast<std::uint32_t>(draw.animation.durations.size()),
                    draw.animation.nativeKeys.data(),
                    static_cast<std::uint32_t>(draw.animation.nativeKeys.size()),
                    frame, pose)) {
                return Result::InvalidBinary;
            }
            const auto& selected = draw.animation.frames[frame];
            const auto& cell = draw.animation.cells[selected.cellIndex];
            uv = cell.uv;
            compositionWidth = cell.width;
            compositionHeight = cell.height;
            auto p = godot::Vector3{};
            auto r = godot::Vector3{};
            auto s = godot::Vector3{};
            if (!toReal(pose.x, p.x) || !toReal(pose.y, p.y) ||
                !toReal(pose.rotationDegrees, r.z) ||
                !toReal(pose.scaleX * compositionWidth, s.x) ||
                !toReal(pose.scaleY * compositionHeight, s.y) ||
                !toReal(1, s.z)) {
                return Result::NonFinite;
            }
            auto localTransform = godot::Transform3D{};
            localTransform.basis.set_euler_scale(
                godot::Vector3(r.x, r.y, r.z) * static_cast<godot::real_t>(0.017453292519943295769),
                s);
            localTransform.origin = p;
            renderable.localTransform = localTransform;
            renderable.submitted = true;
            updateInstance(renderable.instance, *scopeNode, localTransform);
        } else {
            auto frame = frameValue[0];
            auto playing = playingValue[0] >= 0.5;
            if (draw.animation.version == 1) {
                if (draw.frame.connected && frame < 0) {
                    return Result::InvalidArgument;
                }
                auto sequenceFrame = std::uint32_t{};
                if (!liberafx::sampleSpriteSequence(frame, localTime, draw.animation.fps,
                        draw.animation.durations.data(),
                        static_cast<std::uint32_t>(draw.animation.durations.size()),
                        draw.animation.startFrame, draw.animation.endFrame,
                        draw.animation.loop, playing, sequenceFrame)) {
                    return Result::InvalidArgument;
                }
                uv = draw.animation.cells[
                    draw.animation.frames[sequenceFrame].cellIndex].uv;
            } else {
                const auto readGridCount = [](double value, std::uint32_t& out) {
                    if (!std::isfinite(value) || value < 1 || value > 65536 ||
                        std::floor(value) != value) {
                        return false;
                    }
                    out = static_cast<std::uint32_t>(value);
                    return true;
                };
                auto columns = std::uint32_t{};
                auto rows = std::uint32_t{};
                if (!readGridCount(columnsValue[0], columns) ||
                    !readGridCount(rowsValue[0], rows) ||
                    !std::isfinite(fpsValue[0]) || fpsValue[0] < 0) {
                    return Result::InvalidArgument;
                }
                if (frame == -1 && !draw.frame.connected) {
                    frame = playing ? std::floor(localTime * fpsValue[0]) : 0;
                }
                auto atlas = liberafx::AtlasFrame{};
                if (!liberafx::sampleSpriteAtlas(frame, columns, rows, atlas)) {
                    return Result::InvalidArgument;
                }
                std::copy(std::begin(atlas.uvRect), std::end(atlas.uvRect), uv.begin());
            }

            auto p = godot::Vector3{};
            auto r = godot::Vector3{};
            auto s = godot::Vector3{};
            if (!toReal(position[0], p.x) || !toReal(position[1], p.y) ||
                !toReal(position[2], p.z) || !toReal(rotation[0], r.x) ||
                !toReal(rotation[1], r.y) || !toReal(rotation[2], r.z) ||
                !toReal(scale[0], s.x) || !toReal(scale[1], s.y) ||
                !toReal(scale[2], s.z)) {
                return Result::NonFinite;
            }
            auto localTransform = godot::Transform3D{};
            localTransform.basis.set_euler_scale(
                godot::Vector3(r.x, r.y, r.z) * static_cast<godot::real_t>(0.017453292519943295769),
                s);
            localTransform.origin = p;
            renderable.localTransform = localTransform;
            renderable.submitted = true;
            updateInstance(renderable.instance, *scopeNode, localTransform);
        }

        auto materialTint = godot::Color{};
        if (!toReal(tint[0], materialTint.r) || !toReal(tint[1], materialTint.g) ||
            !toReal(tint[2], materialTint.b) || !toReal(tint[3], materialTint.a)) {
            return Result::NonFinite;
        }
        auto uvScale = godot::Vector3{};
        auto uvOffset = godot::Vector3{};
        if (!toReal(uv[2], uvScale.x) || !toReal(uv[3], uvScale.y) ||
            !toReal(1, uvScale.z) || !toReal(uv[0], uvOffset.x) ||
            !toReal(uv[1], uvOffset.y) || !toReal(0, uvOffset.z)) {
            return Result::NonFinite;
        }
        renderable.material->set_albedo(materialTint);
        renderable.material->set_uv1_scale(uvScale);
        renderable.material->set_uv1_offset(uvOffset);
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
