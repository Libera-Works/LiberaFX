#pragma once
#include "liberafx/LbSpawnableHost.h"
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace liberafx::godot_adapter {
class ProceduralPackageRenderer final
{
public:
    ProceduralPackageRenderer();
    ~ProceduralPackageRenderer();
    auto prepare(const SpawnablePackage& package) -> Result;
    // `basis` is the player's coordinate basis: Procedural Models are converted into it, axes and units (#162).
    auto attach(godot::Node3D& owner, const CoordinateBasis& basis) -> Result;
    auto handleEvent(const SpawnableHostEvent& event) -> Result;
    auto update(SpawnableHost& host, double time) -> Result;
    auto hasResources() const -> bool;
    auto resolveResourceTexture(const std::uint8_t* container, std::uint64_t instance,
                                const std::string& resourceId, godot::Ref<godot::Texture2D>& outTexture,
                                int& outBlend, bool& outDoubleSided, float& outEmission) const -> bool;
    // A Procedural Model's mesh in a scope, and its pivot (CPU model renderers draw it at each particle).
    auto resolveModelMesh(const std::uint8_t* container, std::uint64_t instance, const std::string& resourceId,
        godot::Ref<godot::Mesh>& mesh, godot::Vector3& pivot) const -> bool;
    // A Procedural Material's blend (1 additive) and sidedness in a scope.
    auto resolveMaterialFormat(const std::uint8_t* container, std::uint64_t instance, const std::string& resourceId,
        int& blend, bool& doubleSided, bool* readsLodFade = nullptr) const -> bool;
    auto bindMaterial(const std::uint8_t* container, std::uint64_t instance,
        const std::string& resourceId, const godot::Ref<godot::ShaderMaterial>& material) const -> bool;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
