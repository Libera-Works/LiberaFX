// Fluid 3D in Godot (docs/design/fluid-3d.md): the fluid3DPrograms of a package, one simulation per
// scope instance on the global RenderingDevice, pushing Fields from the scope's World Fields, the
// ray-marched volume (LiberaFxGodotFluid3DVolume) and the Published grid that GPU particles sample.
//
// Spaces: domain metres [0, Domain] (y up); domainToWorld places it in Godot's world: the Draw Matrix
// (exported in world space) or the owner under the effect's coordinate basis.
#pragma once
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "LiberaFxGodotFluid3DEvents.h"
#include "LiberaFxGodotFluidFieldReadback.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/vector4.hpp>
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include <godot_cpp/variant/dictionary.hpp>
#endif
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {

using Fluid3DNodeId = std::array<std::uint8_t, 16>;

struct Fluid3DProgram final {
    Fluid3DNodeId nodeId{};
    Fluid3DNodeId containerId{};
    std::array<Fluid3DNodeId, 4> matrixRows{};
    bool hasMatrix = false;
    liberafx::gpu::Fluid3DSettings settings{};
    // W6-3: dense cells become World Field points while a Field collects these tags.
    std::vector<std::string> fieldTags;
    float fieldCell = 0.5f;
    // Fluid Field (field-kinds.md §7.1): the coarse grid Collect Libera Fluids Fields read by these tags.
    gpu_detail::FluidFieldConfig fluidField;
    std::vector<fluid3d::SurfaceEventsConfig> surfaceEvents; // #399: the Point Sets its water fills
    GeneratorInstanceId instanceId = 0;
    std::uint32_t instanceSeed = 0; // of a spawned instance; the root's comes from the host
    double startTime = 0.0;
};

struct Fluid3DTemplate final {
    Fluid3DNodeId containerId{};
    std::vector<Fluid3DProgram> programs;
};

// A volume publishing its dense cells to the World Field (W6-3): engine source id, tags and table downloads.
struct Fluid3DFieldSource final {
    std::uint32_t id = 0;
    const std::vector<std::string>* tags = nullptr;
    std::shared_ptr<gpu_detail::GpuFieldReadbackState> readback;
    // #92: simulation -> effect world (row-major, 16 lanes); null = identity (a Fluid 3D's Collect points
    // are already in effect world through its DomainToEffect).
    const float* drawRows = nullptr;
    SpawnableScope scope{}; // #377: whose source it is
};

void registerFluid3DClasses();

class PackageFluid3DRenderer final {
public:
    static auto create(std::vector<Fluid3DProgram> rootPrograms, std::vector<Fluid3DTemplate> templates,
        std::unique_ptr<PackageFluid3DRenderer>& out, godot::String& error) -> Result;
    ~PackageFluid3DRenderer();

    auto attach(godot::Node& owner, godot::String& error) -> Result;
    auto handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result;
    // The fluids of one step (settings stepOrder), 0 to lastStep().
    auto advance(SpawnableHost& host, double elapsed, double delta, std::uint32_t step, godot::String& error) -> Result;
    auto lastStep() const noexcept -> std::uint32_t;
    auto isEmpty() const noexcept -> bool;
    // #128: grid bytes of the running fluids (added to bytes) and every fluid the pool cap dropped (added to dropped).
    void costs(std::uint64_t& bytes, std::uint64_t& dropped) const noexcept;
    // GPU particle volume fields: the producer's Published grid and the consumer mapping rows
    // (rows 0-2: consumer simulation space to the normalized domain; row 3: W, H, D, cells).
    auto published(const Fluid3DNodeId& node, const Fluid3DNodeId& container, GeneratorInstanceId instance) const -> godot::RID;
    auto fieldSources() const -> std::vector<Fluid3DFieldSource>;
    // Fluid Field sources: each tagged volume's coarse grid downloads.
    auto fluidFieldSources() const -> std::vector<gpu_detail::FluidFieldSource>;
    // #399: the waters' Point Sets of the running fluids, for recordPointSetPublishes of this frame. They live until the
    // render thread releases the fluid; one released before then has no records any more.
    auto pointSets() const -> std::vector<std::shared_ptr<fluid3d::SurfaceEvents>>;
    // Whether a fluid here, or one that can be spawned, fills a Point Set.
    auto fillsPointSets() const noexcept -> bool;
    auto fieldMapping(const Fluid3DNodeId& node, const Fluid3DNodeId& container, GeneratorInstanceId instance,
        const godot::Transform3D& consumerToWorld, std::array<godot::Vector4, 4>& mapping, godot::String& error) const -> Result;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    // The first root volume: grid size, simulation time and its Published grid (two vectors per cell).
    auto testReadPublished(godot::Dictionary& out, godot::String& error) -> Result;
    // Each Fluid Field source: kind, first tag, grids received and the newest grid's fastest cell.
    void testFluidFields(godot::Array& out) const;
#endif

private:
    struct Impl;
    explicit PackageFluid3DRenderer(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace liberafx::godot_adapter
