#pragma once

#include "liberafx/engine/Renderer/LbRibbonHostUpdate.h"
#include "liberafx/engine/Renderer/LbRibbonStrip.h"
#include "LiberaFxGodotRenderServer.h"
#include "LiberaFxGodotBounds.h"
#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotRibbonMaterial.h"
#include "LiberaFxGodotTopologyCompute.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter {

// #342: Core winds a ribbon's triangles the other way round from Godot's front, so a one-sided material would cull it: where
// to read corner `index` of the triangle list.
constexpr std::uint32_t godotCorner(std::uint32_t index) noexcept { return index % 3 == 0 ? index : index % 3 == 1 ? index + 1 : index - 1; }

// All methods and destruction must run on Godot's owner thread.
class RibbonRenderer final {
public:
    // #254: whether the last update built the strip (false: no camera drew it, only Trail history and topology ran).
    auto buildsMesh() const -> bool { return buildsMesh_; }
    // A Ribbon renderer as Core describes it (draw::Draw::ribbon), checked for Godot.
    static auto prepare(const ribbon_adapter::Definition& described, const godot::Ref<godot::Texture2D>& texture,
                        ribbon_adapter::Definition& definition, godot::String& error) -> bool;
    static auto create(godot::Node3D& scope, const ribbon_adapter::Definition& definition,
                       const godot::Ref<godot::Texture2D>& texture,
                       std::unique_ptr<RibbonRenderer>& output, godot::String& error,
                       const godot::Ref<godot::Material>& hostMaterial = godot::Ref<godot::Material>{},
                       bool slotAdds = false, bool picture = false) -> bool;
    ~RibbonRenderer();

    // Whether the strip is built this frame (#487), asked with the box Godot culls the last one with and where that box is; off: no
    // camera draws it at its quality tier and LOD band. Without a strip there is no box: seen.
    using Gate = std::function<bool(const godot::AABB& box, const godot::Transform3D& placed, bool hasStrip, bool off)>;
    // Shared history belongs to exactly one root/child scope. container == nullptr means root.
    // While the gate says no, the Trail history and the topology go on, and the last strip stays with its box.
    auto update(godot::Node3D& scope, SpawnableHost& host, const std::uint8_t* container, std::uint64_t instance,
                double time, godot::Camera3D* camera, ribbon_adapter::HistoryScope& history,
                const Gate& gate, godot::String& error) -> bool;
    void synchronize(godot::Node3D& scope, bool enabled, bool exiting = false);
    void setTexture(const godot::Ref<godot::Texture2D>& texture);
    // #341: draws with a Procedural Material in the strip's pixels; the returned material takes its program
    // (ProceduralPackageRenderer::bindMaterial).
    auto useProcedural(procedural_adapter::Blend blend, bool doubleSided, bool lodFade, bool normal) -> const godot::Ref<godot::ShaderMaterial>&;
    void setShaderParameter(const godot::StringName& name, const godot::Variant& value);
    // Draw order (sort-order.md): the ribbon's place in the Draw Stack (once, before its first update), and the
    // sort anchor its next update draws from (geometry is placed relative to it).
    // unitsPerMetre: the host basis (#162), so one Draw Stack position is 1 mm in the host.
    void setSort(const draw_order::Key& key, double unitsPerMetre);
    // #285 why the strip depends on the camera (draw::ViewDependence bits; 0: one strip for every camera).
    void setViewDependent(std::uint32_t bits) { viewDependent_ = bits; }
    // Its RenderingServer instance (a Render Texture target puts it on the slot's layer, #132).
    auto renderingInstance() const -> godot::RID { return instance_.get(); }
    void setSortAnchor(const godot::Vector3& anchor) { sortAnchor_ = anchor; }
    // #144 stage 5: the scope's frame (EffectToHost x Translate(O)) relative to the sort anchor, computed in double; the
    // next update places the strip and takes the camera through it instead of the scope's real_t world transform.
    void setScopeRelative(const godot::Transform3D& relative) { scopeRelative_ = relative; hasScopeRelative_ = true; }
    // Bounds (bounds.md): the package box (once) and the scope owner's frame its next update resolves it in.
    void setBounds(const bounds::Box& box) { box_ = box; }
    void setBoundsOwner(const bounds::Owner& owner) { owner_ = owner; }
    auto hasAllocatedInstance() const -> bool { return instance_.isValid(); }
    auto surfaceUpdates() const -> std::uint64_t { return surfaceUpdates_; }
    // Vertices of the last generated geometry (0 while hidden).
    auto vertexCount() const -> std::uint32_t { return hasGeometry_ ? writtenVertices_ : 0; }
    // #88 (tests): where the last update built a particle topology, and the generated vertices as floats.
    auto topologyStatus() const -> const ribbon_adapter::TopologyStatus& { return geometry_.topologyStatus(); }
    auto usesParticles() const -> bool { return definition_.particles; }
    void appendVertexFloats(godot::PackedFloat32Array& output) const;
    // Local bounds of the last generated geometry (meaningful while vertexCount() > 0).
    // The custom AABB Godot culls with (bounds.md) and the instance transform it is in.
    auto cullBounds() const -> godot::AABB { return mesh_.is_valid() ? mesh_->get_custom_aabb() : godot::AABB{}; }
    auto placement() const -> godot::Transform3D { return placed_; }
    auto bounds() const -> godot::AABB
    {
        // As generated (before the package bounds), in the scope's space.
        return godot::AABB(measured_.position - sortShift_, measured_.size);
    }
private:
    explicit RibbonRenderer(const ribbon_adapter::Definition& definition);
    void reserve(std::uint32_t vertices, std::uint32_t indices);
    // #341: the vertices carry the row their segment starts at and the place along it (UV2), and values_ has the rows.
    auto valued() const -> bool { return definition_.materialFloats() != 0; }
    auto initializeSurface(godot::String& error) -> bool;
    auto updateSurface(godot::AABB& bounds, godot::String& error) -> bool;
    // #285 per-camera evaluation (camera-views.md) and #254 (LiberaFxGodotRibbonViews.cpp). beginViews: before the strip is
    // built, whether any camera draws it (else only its Trail history and topology run) and how many groups of cameras get
    // an instance of their own (1 = every camera shares it); updateViewVariants: after it, the further groups' instances.
    auto beginViews(std::uint32_t mask) -> ribbon_adapter::StripGroups;
    // The strip as Core finishes it (ribbon_adapter::readStrip); normals only for a material that reads them.
    template <class Mesh> auto finishedStrip(const Mesh& mesh) const -> ribbon_adapter::Strip
    {
        auto strip = ribbon_adapter::stripOf(mesh);
        if (!withNormals_) strip.normals = nullptr;
        return strip;
    }
    auto stripArrays(const ribbon_adapter::Geometry::Mesh& data, std::uint32_t firstRow, godot::Array& arrays, godot::String& error) const -> bool;
    auto perCamera() const -> bool { return viewDependent_ != 0 && sortKey_.framebuffer; }
    // The camera in the scope's space (an orthographic camera faces strips along back, #124); false with error.
    auto ribbonCamera(const SpawnableHost& host, const godot::Transform3D& scopeTransform, godot::Camera3D* camera,
        ribbon_adapter::Camera& out, godot::String& error) const -> bool;
    auto updateViewVariants(godot::Node3D& scope, const SpawnableHost& host, const godot::Transform3D& scopeTransform,
        const ribbon_adapter::StripGroups& groups, godot::String& error) -> bool;
    void hideViewVariants(std::size_t keep);
    struct ViewVariant final {
        godot::Ref<godot::ArrayMesh> mesh; // null: it shows the ribbon's own (a group that differs only by LOD Fade)
        OwnedRenderingRid instance;
        ribbon_adapter::Geometry::Mesh data;
    };
    std::vector<std::unique_ptr<ViewVariant>> viewVariants_;
    bool buildsMesh_ = true; // #254 (buildsMesh)
    bool materialFades_ = false; // its material reads LOD Fade (checked each frame)
    bool cameraSplit_ = false;
    std::uint32_t viewDependent_ = 0;

    ribbon_adapter::Definition definition_;
    ribbon_adapter::Geometry geometry_;
    // #88: the host's topology backend, set on the first update; ComputeOnly runs on topologyCompute_ when it can.
    void configureTopology(const SpawnableHost& host);
    bool topologyConfigured_ = false;
    std::unique_ptr<TopologyCompute> topologyCompute_;
    OwnedRenderingRid instance_;
    godot::Ref<godot::ArrayMesh> mesh_;
    // #223 the built-in ribbon material: unshaded, its texture times the exact (HDR) colour it reads from CUSTOM0.
    godot::Ref<godot::ShaderMaterial> material_;
    godot::Ref<godot::Shader> shader_;
    ribbon_material::ValueTable values_;
    godot::Ref<godot::Material> hostMaterial_;
    // How many of the first elements of the surface may hold anything but 0: those of the last frame.
    std::uint32_t writtenVertices_ = 0, writtenIndices_ = 0;
    godot::PackedByteArray vertexBytes_;
    godot::PackedByteArray attributeBytes_;
    godot::PackedByteArray indexBytes_;
    std::uint32_t maxVertices_ = 0;
    std::uint32_t maxIndices_ = 0;
    std::uint32_t vertexStride_ = 0;
    std::uint32_t attributeStride_ = 0;
    std::uint32_t indexStride_ = 0;
    std::uint32_t vertexOffset_ = 0;
    std::uint32_t uvOffset_ = 0;
    std::uint32_t segmentOffset_ = 0;
    std::uint32_t colorOffset_ = 0;
    std::uint32_t customOffset_ = 0;
    std::uint32_t normalOffset_ = 0;
    bool withNormals_ = false; // #501: its material reads the normal; the vertices carry it in CUSTOM1
    bool surfaceInitialized_ = false;
    bool hasGeometry_ = false;
    std::uint64_t surfaceUpdates_ = 0;
    godot::Vector3 sortAnchor_;
    // #146/#185: the draw's key (its LOD entry), applied with the LOD view layers every update.
    draw_order::Key sortKey_;
    double sortUnitsPerMetre_ = 1.0;
    godot::Transform3D scopeRelative_;
    bool hasScopeRelative_ = false;
    godot::Vector3 sortShift_;
    bounds::Box box_;
    bounds::Owner owner_;
    godot::AABB measured_;
    godot::Transform3D placed_;
    bool hasPlaced_ = false;
};
}
