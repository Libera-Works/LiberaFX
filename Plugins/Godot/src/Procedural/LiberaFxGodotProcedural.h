#pragma once
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace liberafx::godot_adapter {
// What the plays of an effect share and had to build: the effect's package resource keeps it (docs/design/limits-and-costs.md, "What stays
// while an effect is loaded"). That of the last play's axes and units.
struct KeptResources final
{
    std::unordered_set<std::shared_ptr<const void>> items;
    CoordinateBasis basis{};
    void keep(const CoordinateBasis& builtFor, std::shared_ptr<const void> made)
    {
        if (basis.axes != builtFor.axes || basis.unitsPerMetre != builtFor.unitsPerMetre) items.clear();
        basis = builtFor;
        items.insert(std::move(made));
    }
};

class ProceduralPackageRenderer final
{
public:
    ProceduralPackageRenderer();
    ~ProceduralPackageRenderer();
    // `textures` are the player's texture bindings: an asset can show a constant texture (LiberaFxGodotTextureAssets.h).
    // #488: the live picture of a fluid of a scope, as an Engine Material gets it (PackageGpuRenderer::outputTexture); null: it has none.
    using FluidPicture = std::function<godot::Ref<godot::Texture2D>(const draw::Id& producer, const draw::Id& container, std::uint64_t instance,
        draw::TextureOutput output)>;
    void setFluidPictures(FluidPicture pictures);
    // Whether the material shows the dye of a fluid: without the fluid there is nothing to draw. A template's container, or empty for the root.
    auto showsDye(const draw::Id& container, const std::string& resourceId) const -> bool;
    void prepareNothing(const SpawnablePackage& package); // #390: every template, without resources
    auto prepare(const host::EffectPlan& plan,
        const std::unordered_map<std::string, godot::Ref<godot::Texture2D>>& textures) -> Result;
    // `basis` is the player's coordinate basis: Procedural Models are converted into it, axes and units (#162).
    // `host` has the graphics memory of the effect; error: why the resources do not fit (`effectName` is in it).
    // What the scopes build goes there too.
    void setKept(std::shared_ptr<KeptResources> kept);
    auto attach(godot::Node3D& owner, const CoordinateBasis& basis, SpawnableHost& host, const std::string& effectName, godot::String& error) -> Result;
    auto handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result;
    auto update(SpawnableHost& host, double time) -> Result;
    auto hasResources() const -> bool;
    // A Procedural Model's mesh in a scope, with its pivot at the origin (CPU model renderers draw it at each particle).
    auto resolveModelMesh(const std::uint8_t* container, std::uint64_t instance, const std::string& resourceId,
        godot::Ref<godot::Mesh>& mesh) const -> bool;
    // #351: what the shader of a model that moves from a texture needs, in the player's axes and units. Null: the model stands still.
    struct ModelAnimation final
    {
        godot::Ref<godot::Texture2D> texture;
        godot::Vector3 boxMin, boxSize; // around every vertex in every frame
        float frames = 0, rowsPerFrame = 0;
        bool loop = false, pieces = false;
        void bind(const godot::Ref<godot::ShaderMaterial>& material) const;
    };
    auto modelAnimation(const std::uint8_t* container, std::uint64_t instance, const std::string& resourceId) const -> const ModelAnimation*;
    // A Procedural Material's blend and sidedness in a scope.
    auto resolveMaterialFormat(const std::uint8_t* container, std::uint64_t instance, const std::string& resourceId,
        procedural_adapter::Blend& blend, bool& doubleSided, bool* readsLodFade = nullptr, bool* readsNormal = nullptr) const -> bool;
    // particleTime: the draw carries the local time in its particle values, not in the material, so effects of any age draw
    // with equal materials (#300); it gets the time to write there.
    auto bindMaterial(const std::uint8_t* container, std::uint64_t instance,
        const std::string& resourceId, const godot::Ref<godot::ShaderMaterial>& material, float* particleTime = nullptr) const -> bool;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    // #192: the meshes of all Procedural Models that play, as they are drawn. A Direct Draw has no node to find them by.
    auto testModelMeshes() const -> std::vector<godot::Ref<godot::Mesh>>;
#endif
    // Tests set it false to compare with the time as a material parameter.
    static inline bool timePerParticle = true;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
