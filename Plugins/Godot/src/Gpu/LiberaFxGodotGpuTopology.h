// GPU particles as Topology sources in Godot (#82 W8-4), as Unreal's LiberaGpuTopology and Unity's
// LiberaGpuTopology: the program's Ribbon renderers of its particles (GpuProgramDelivery.topologyDraws).
// After each simulation step the generated GpuTopology kernels (Trail, Neighbors, Seed, Relax,
// Build, Args) build the strips' points and segments on the GPU; a Ribbon renderer with its own Render
// Graph (#128) then runs GpuTopologyRender (Measure, Evaluate, Frame) on the built points before Args;
// GpuTopologyPublish copies them into an RGBA32F image
// that a spatial material (the shared GpuTopologyStrip math) draws. The CPU reads nothing back.
#pragma once

#include "LiberaFxGodotSurface.h"
#include "LiberaFxGodotBounds.h"
#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotGpuMetaball.h"
#include "LiberaFxGodotSprites.h"
#include "LiberaFxGodotRenderTarget.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// The strip shader of a ribbon without a material: its colours, blended by alpha.
auto topologyShader(bool slotAdds) -> godot::Ref<godot::Shader>;
// #341: the same strips with a Procedural Material in their pixels; values: it reads the value rows.
auto topologyProgramShader(procedural_adapter::Blend blend, bool doubleSided, bool lodFade, bool values) -> godot::Ref<godot::Shader>;
void releaseTopologyShaders();

// One validated topology draw (copyable authored settings; the material is borrowed).
struct GpuTopologyDraw {
    std::uint32_t rule = 0; // 0 chain, 1 trail, 2 radial, 3 spatial, 4 shortest path, 5 propagation, 6 sequential, 7 custom
    std::uint32_t trailPoints = 0;
    // Neighbour rules (3-5) and the Filter length (every rule).
    float radius = 0, maxDistance = 0, blendWeight = 0, filterLength = 0;
    std::uint32_t maxNeighbors = 0, metric = 0, falloff = 0, aggregate = 0, passes = 0;
    bool includeSelf = false;
    // #409 Interpolate: the pieces of every link (1: no added points) and their curve (0 Catmull-Rom, 1 B-spline, 2 linear).
    std::uint32_t subdivisions = 1, curve = 0;
    float maxAge = 0, maxSegment = 0, tailWidth = 0, tailAlpha = 0, minDistance = 0;
    float width = 1, sizeScale = 1;
    float maxLength = 0; // #149 Trail Max Length (the kernels' Center.w)
    // #89: LIBERA_RIBBON_UV_* and the shader's Uv constant (GpuShared/GpuRibbonUv.lsl).
    std::uint32_t uvMode = 0;
    std::array<float, 4> uv{};
    std::array<float, 3> center{}, up{};
    std::array<float, 4> tint{};
    bool cameraFacing = true, crossRibbon = false;
    bool loop = false; // #186: the renderer's Loop (Build closes every strip of three or more points)
    // #140: built only to publish GPU Topology Points; never drawn (no node, no image).
    bool publishOnly = false;
    // #193: a Constraint Solver link topology (publish-only): 1 Stretch, 2 Bend; built with the identify bit.
    std::uint32_t links = 0;
    std::uint32_t constraint = 0, group = 0; // #469: of one, the Constraint it feeds, and the Constraints that run before it is built
    // #181: the Ribbon renderer's Material pin as Core describes it and, once the player resolved it, the choice:
    // none (white strip), a Procedural Material (it runs in the strip's pixels, bindProceduralMaterials) or an Engine
    // Material, which draws the strips as a surface (LiberaFxGodotGpuTopologySurface.cpp) of surfaceVertices.
    sprites::MaterialSource materialSource;
    sprites::MaterialChoice materialChoice;
    std::uint32_t surfaceVertices = 0;
    std::uint32_t valueRows = 0; // #341 particle values the Procedural Material reads (gpu::TopologyDraw::valueRows)
    // Custom Topology (rule 7): the rule graph's Render-stage register packet, its output row
    // (Link To, Width, Color offsets), wrap and per input (kind, pick, parameter, 0).
    godot::PackedByteArray customPacket;
    std::uint32_t customStride = 0, customLinkTo = 0, customWidth = 0, customColor = 0, customRegisters = 0;
    bool customWrap = false;
    std::vector<std::array<float, 4>> customInputs;
    // #128: the Ribbon renderer's own Render Graph (renderGraph, a Render-stage packet with the Ribbon row: position 0-2,
    // size 3-4, color 5-8, normal 9-11 and, only when wired, width direction 12-14: renderStride) evaluated per built point by GpuTopologyRender; empty = the default graph.
    godot::PackedByteArray renderPacket;
    std::uint32_t renderRegisters = 0, renderStride = 0;
    std::uint32_t viewDependent = 0; // #285 draw::ViewDependence bits; view rows / projection: evaluated per camera
    // #92: the Ribbon renderer's own Draw Matrix rows (FloatX4 values in the program's scope) when connected;
    // it applies on top of the system's Draw Matrix.
    std::array<std::array<std::uint8_t, 16>, 4> drawRows{};
    bool hasDrawRows = false;
    // #286: drawn by a Direct Draw's card: built with drawRows alone (identity without), not on top of the system's.
    bool direct = false;
    std::array<std::uint8_t, 16> nodeId{}; // The Ribbon Renderer's.
    draw_order::Key sort; // Its place in the Draw Stack (sort-order.md).
    render_targets::Target target; // Under a Render Texture target it draws through the slot's layer (#132).
    bounds::Box bounds; // Its package box (bounds.md): Fixed for GPU particles.

    std::int32_t surfaceSet = -1; // #479 Surface Edges: the Point Set of the scope whose edges join the particles

    auto custom() const -> bool { return rule == 7; }
    // #285: its Render Graph reads the camera (view rows or projection), so each camera that draws it gets its own copy.
    auto perCamera() const -> bool
    {
        return rendered() && (viewDependent & (draw::kLbViewDependentViewRows | draw::kLbViewDependentProjection)) != 0;
    }
    auto surface() const -> bool { return materialSource.material == "builtin:engine-material"; }
    // #341: drawn with a Procedural Material in the strip's pixels.
    auto valuesMaterial() const -> bool { return materialChoice.kind == sprites::MaterialKind::Procedural; }
    auto rendered() const -> bool { return !renderPacket.is_empty(); }
    auto planes() const -> std::uint32_t { return crossRibbon ? 2u : 1u; }
    // The Build / Args Planes constant: bit 8 the Loop (#186), bits 9-10 the value rows (#341, GpuTopology.lsl).
    auto buildPlanes() const -> std::uint32_t { return planes() | (loop ? 256u : 0u) | valueRows << 9u; }
    auto neighbours() const -> bool { return rule >= 3 && rule <= 5; }
    // The CurvePieces constant of the draw and of the Render Graph: only Catmull-Rom swings (gpu::TopologyDraw::curvePieces).
    auto curvePieces() const -> std::uint32_t { return curve == 0 ? subdivisions : 1u; }
    // Worst-case points the build makes: a trail's history plus its head, two per radial line or path link,
    // two per neighbour pair (at most capacity x neighbours), one per chain point.
    auto builtCapacity(std::uint32_t capacity) const -> std::uint32_t
    {
        auto points = capacity * (rule == 1 ? trailPoints + 1u : rule == 2 || rule == 4 || rule == 7 ? 2u :
            rule == 3 || rule == 5 ? 2u * maxNeighbors : rule == 9 ? 6u : 1u);
        if (loop) points += points / 3u + 1u; // #186: a seam point per ring (liberafx::gpu::TopologyDraw::builtCapacity)
        return points < 2u ? 2u : points;
    }
    // Worst-case drawn and published points: with Interpolate subdivisions times as many.
    auto pointCapacity(std::uint32_t capacity) const -> std::uint32_t { return builtCapacity(capacity) * subdivisions; }
    // The shader's Rule constant: rule, metric, falloff, aggregate, include self, passes and this relax pass (GpuTopology.lsl).
    auto packedRule(std::uint32_t pass) const -> std::uint32_t
    {
        return rule | metric << 8 | falloff << 10 | aggregate << 12 | (includeSelf ? 1u : 0u) << 14 |
            (links != 0 ? 1u : 0u) << 15 | (passes & 255u) << 16 | (pass & 255u) << 24;
    }
};

// #285 (camera-views.md, "Per-view evaluation"): one further camera's copy of a ribbon whose Render Graph reads the
// camera: the built points copied before the Render Graph rewrites them, evaluated with that camera's view and published
// into its own image, drawn by its own node on that camera's layer (LiberaFxGodotGpuTopologyViews.cpp).
struct GpuTopologyViewVariant {
    // #341: a copy for cameras that see another LOD Fade: it shows the ribbon's own image and has no device objects.
    bool shared = false;
    godot::RID points, output, publish, renderRegisters, renderOutputs;
    std::array<godot::RID, 3> renderUniforms{};
    godot::Ref<godot::Texture2DRD> texture;
    godot::Ref<godot::ShaderMaterial> material;
    godot::Ref<godot::MultiMesh> multiMesh;
    std::uint64_t visualId = 0;
};

// The device objects of one built topology; released by releaseTopologies, never by the destructor.
struct GpuTopologyResources {
    godot::RID history, meta, points, segments, counters, output;
    std::array<godot::RID, 7> uniforms{}; // Trail, Neighbors, Seed, Relax, Build, Args, Publish
    // What the build writes: the set above, or with Interpolate (#409) one of its own that the drawn set is made of
    // (LiberaFxGodotGpuTopologyInterpolate.cpp): the same layout, capacity points; starts: where each strip begins there.
    struct Built { godot::RID points, segments, counters; std::uint32_t capacity = 0; } built;
    godot::RID starts;
    std::array<godot::RID, 4> interpolateUniforms{}; // Begin, Place, Fill, Sides
    std::uint32_t counterWords = 8; // of built.counters
    godot::Ref<godot::Texture2DRD> texture;
    godot::Ref<godot::ShaderMaterial> material;
    godot::Ref<godot::MultiMesh> multiMesh;
    std::uint64_t visualId = 0;
    // Custom Topology: the packet, registers, ranks, outputs, parameters and the Rank / Evaluate / Build sets.
    godot::RID customProgram, customRegisters, customRanks, customOutputs, customParameters;
    std::array<godot::RID, 3> customUniforms{};
    // #128 Render Graph: the packet, registers (#225: points x register words), output rows (points x renderStride floats) and the
    // Measure / Evaluate / Frame sets.
    godot::RID renderProgram, renderRegisters, renderOutputs;
    std::array<godot::RID, 3> renderUniforms{};
    std::uint32_t renderStride = 0; // GpuTopologyDraw::renderStride
    std::uint32_t pointCapacity = 0, width = 1, texels = 0;
    std::uint32_t curvePieces = 1; // GpuTopologyDraw::curvePieces
    // Three float4 a point, then the value rows (#341), rounded up to whole points: what the points buffer holds.
    std::uint32_t pointTriples = 0;
    auto pointBytes() const -> std::uint64_t { return std::uint64_t{48} * pointTriples; }
    // Point width (simulation units) to strip width: the draw's SizeScale; setTopologyTransform adds the units
    // per metre, since the shader widens the strip after topology_sim_to_host (#162).
    float widthScale = 1.0f;
    bool reset = true;
    // #92: rows 0..2 of simulation space -> effect world (the Ribbon renderer's Draw Matrix x the system's),
    // uploaded to the PointRows buffer (binding 6) before each build; topologies live in effect world.
    godot::RID pointRows;
    // #479 Surface Edges: behind the rows, the corners' count with `born`, the particles born up to this step, and the surface
    // (point_set::packSurface), uploaded when it changes. sources: the particles the kernels read and show.
    std::shared_ptr<const point_set::SurfaceEdges> surfaceEdges;
    std::uint32_t born = 0;
    godot::PackedByteArray cornerRows;
    bool surfaceStale = false;
    std::array<godot::RID, 2> sources{};
    std::array<float, 12> pointsToEffect{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    // #181: a surface draw's triangles (GpuTopologySurface Expand) and the image its material reads, as a metaball's.
    GpuMetaballResources surface;
    godot::RID surfaceUniforms, surfacePublish;
    // Host rows (relative to the sort anchor) and the camera in them, set each frame before the expansion.
    std::array<float, 12> surfaceRows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    std::array<float, 4> surfaceCamera{0, 0, 0, 1};
    // #285: the further cameras' copies (main thread adds and retires them; the render thread allocates and frees).
    std::vector<GpuTopologyViewVariant> viewVariants, retiredViewVariants;
    bool culledByBox = false; // the node no longer ignores culling (a split once happened)
    // #285 (camera-views.md): a ribbon whose Render Graph reads the camera, while more than one camera draws it: the
    // camera of each group (group 0 = its own node; main thread, updateTopologyViewVariants) and their view rows + projection
    // in effect world (updateRenderView), which its own and each copy's Render Graph read.
    std::vector<std::uint64_t> viewCameras;
    std::vector<std::array<float, 20>> viewGroupRows;
    bool cameraSplit = false;
    bool materialFades = false; // #341: its Procedural Material reads LOD Fade (main thread, each frame)
    // #254 (quality-lod.md §8.2.8), main thread: no camera's band draws the ribbon: its Trail history and build keep
    // running (Point Sets, links), its arguments, image and per-group copies are not made; renderSkipped: nothing reads
    // the built points either, so its Render Graph is not run.
    bool drawSkipped = false, renderSkipped = false;
};

// #277 (time-determinism.md, "GPU ribbons between two steps"): what recordTopologies records. Without a fixed step All, once
// per simulation step. A fixed-step effect's drawn ribbons run Step after each step (Trail history, neighbours, ranks: what
// joins what) and Frame once per drawn frame (Build from the drawn particles, Render Graph, arguments, image); its
// publish-only topologies are simulation data and run All after each step.
enum class TopologyStage { All, Step, Frame };

// The shared compute pipelines: Trail, Neighbors, Seed, Relax, Build, Args (GpuTopology) and Publish (GpuTopologyPublish).
struct GpuTopologyPipelines {
    static constexpr auto count = 7u, publish = 6u;
    std::array<godot::RID, count> shaders{}, pipelines{};
    // Custom Topology: Rank, Evaluate and Build (GpuTopologyCustom).
    std::array<godot::RID, 3> customShaders{}, customPipelines{};
    // #128 ribbon Render Graphs: Measure, Evaluate and Frame (GpuTopologyRender).
    std::array<godot::RID, 3> renderShaders{}, renderPipelines{};
    // #409 Interpolate: Begin, Place, Fill and Sides (GpuTopologyInterpolate).
    std::array<godot::RID, 4> interpolateShaders{}, interpolatePipelines{};
    // #181 surfaces: Expand (GpuTopologySurface) and the surface publish glue.
    std::array<godot::RID, 2> surfaceShaders{}, surfacePipelines{};

    auto ready() const -> bool { return pipelines[publish].is_valid(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
};

// Custom Topology: compiles its pipelines, allocates one draw's buffers, records its passes (in place
// of Build), and frees them (LiberaFxGodotGpuTopologyCustom.cpp).
auto createCustomPipelines(godot::RenderingDevice& device, GpuTopologyPipelines& pipelines, godot::String& error) -> Result;
auto setupCustom(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, const godot::RID& particles,
    const godot::RID& drawn, std::uint32_t capacity, const GpuTopologyDraw& draw, GpuTopologyResources& topology, godot::String& error) -> Result;
auto updateCustom(godot::RenderingDevice& device, std::uint32_t capacity, float time, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, bool step) -> bool;
void recordCustom(godot::RenderingDevice& device, std::int64_t list, const GpuTopologyPipelines& pipelines,
    std::uint32_t capacity, const GpuTopologyResources& topology, TopologyStage stage);
void releaseCustom(godot::RenderingDevice& device, GpuTopologyResources& topology);

// #409 Interpolate: compiles its pipelines, binds one draw's built and drawn sets, records its passes (after the build, before
// the Render Graph; they write the draw's arguments too) and frees them (LiberaFxGodotGpuTopologyInterpolate.cpp).
auto createInterpolatePipelines(godot::RenderingDevice& device, GpuTopologyPipelines& pipelines, godot::String& error) -> Result;
auto setupInterpolate(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, GpuTopologyResources& topology,
    godot::String& error) -> Result;
void recordInterpolate(godot::RenderingDevice& device, std::int64_t list, const GpuTopologyPipelines& pipelines,
    const GpuTopologyDraw& draw, const GpuTopologyResources& topology);
void releaseInterpolate(godot::RenderingDevice& device, GpuTopologyResources& topology);

// The frame a ribbon Render Graph sees (#128), as the GPU sprite Render Graph's: the effect time, the quality tier
// constant (tier + 1, 0 = not provided), the view rows in effect world (render uniforms 13-16) and the projection (23).
struct GpuTopologyRenderFrame {
    float time = 0;
    std::uint32_t qualityTier = 0;
    std::array<float, 2> finish{}; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    std::array<float, 16> viewRows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::array<float, 4> projection{0.0f, 1.5707964f, 1.0f, 0.1f};
};

// #285: one camera's view rows + projection (20 floats) as a ribbon Render Graph reads them.
inline void useTopologyView(GpuTopologyRenderFrame& frame, const std::array<float, 20>& view)
{
    std::copy_n(view.begin(), 16, frame.viewRows.begin());
    std::copy_n(view.begin() + 16, 4, frame.projection.begin());
}

// Ribbon Render Graphs (#128, LiberaFxGodotGpuRenderGraphs.cpp; Core validates the packet): compiles the pipelines,
// allocates one draw's buffers, records Evaluate + Frame (after the build, before Args) and frees them.
auto createTopologyRenderPipelines(godot::RenderingDevice& device, GpuTopologyPipelines& pipelines, godot::String& error) -> Result;
auto setupTopologyRender(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, godot::String& error) -> Result;
void recordTopologyRender(godot::RenderingDevice& device, std::int64_t list, const GpuTopologyPipelines& pipelines,
    const GpuTopologyRenderFrame& frame, const GpuTopologyResources& topology);
void releaseTopologyRender(godot::RenderingDevice& device, GpuTopologyResources& topology);

// #181 GPU ribbons with an Engine Material (LiberaFxGodotGpuTopologySurface.cpp): compiles Expand and the publish glue,
// allocates one surface draw's triangles and image, records Expand + publish (after the topology build, each presented
// frame, with the camera in surfaceCamera), attaches the surface node with the material and frees the device objects.
auto createSurfacePipelines(godot::RenderingDevice& device, GpuTopologyPipelines& pipelines, godot::String& error) -> Result;
auto setupTopologySurface(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, godot::String& error) -> Result;
auto recordTopologySurfaces(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines,
    const std::vector<GpuTopologyDraw>& draws, const std::vector<GpuTopologyResources>& resources) -> bool;
auto attachTopologySurface(godot::Node3D& root, const GpuTopologyDraw& draw, GpuTopologyResources& topology) -> std::uint64_t;
void releaseTopologySurface(godot::RenderingDevice& device, GpuTopologyResources& topology);
// The surfaces' host rows (effect world -> host, relative to the sort anchor) and the camera's effect-space view rows.
void setTopologySurfaceView(std::vector<GpuTopologyResources>& resources, const std::array<float, 12>& hostRows,
    const float* viewRows, bool orthographic);

// Allocates every draw's buffers, image and uniform sets against the emitter's particle buffer. drawn: the particles its
// drawn ribbons show (Emitter::drawParticles; the particles themselves without a fixed step).
auto setupTopologies(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, const godot::RID& particles,
    const godot::RID& drawn, std::uint32_t capacity, const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& out,
    godot::String& error) -> Result;

// Records Trail / Neighbors / Seed / Relax (by rule), Build, the ribbon Render Graph (#128), Args and Publish after the
// simulation wrote this step's particles; stage: the part of it (TopologyStage). linkGroup: the link topologies that are built behind
// that many Constraints, inside the step (#469, recordConstraintLinks); -1: all the other topologies.
auto recordTopologies(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, std::uint32_t capacity,
    float time, const GpuTopologyRenderFrame& frame, const std::vector<GpuTopologyDraw>& draws,
    std::vector<GpuTopologyResources>& resources, TopologyStage stage, int linkGroup = -1) -> bool;

// Adds one MultiMeshInstance3D per draw (main thread). topLevel matches the billboards' node.
void attachTopologies(godot::Node3D& root, bool topLevel, const std::vector<GpuTopologyDraw>& draws,
    std::vector<GpuTopologyResources>& resources);

// Topology space (effect world, #92) to the effect node: the coordinate basis only.
void setTopologyTransform(std::vector<GpuTopologyResources>& resources, const godot::Transform3D& effectToHost);

// Frees the visuals (main thread) and, on the render thread when device is set, the device objects.
void detachTopologies(std::vector<GpuTopologyResources>& resources);
// #285 per-camera evaluation of GPU ribbons (LiberaFxGodotGpuTopologyViews.cpp). Main thread: the cameras that draw the
// ribbon (lod_views, keyed by its node), one node per further camera on that camera's layer.
void updateTopologyViewVariants(const GpuTopologyDraw& draw, GpuTopologyResources& topology);
// Render thread, inside recordTopologies: allocates the copies' buffers and copies the built points (between compute
// lists), then evaluates and publishes each copy after the topology's own publish.
auto prepareTopologyViewVariants(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines,
    const GpuTopologyDraw& draw, GpuTopologyResources& topology) -> bool;
auto recordTopologyViewVariants(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines,
    const GpuTopologyRenderFrame& frame, GpuTopologyResources& topology, const godot::PackedByteArray& publishPush,
    std::uint32_t publishPushBytes) -> bool;
void releaseTopologyViewVariants(godot::RenderingDevice& device, GpuTopologyResources& topology, bool all);
void detachTopologyViewVariants(GpuTopologyResources& topology);
void releaseTopologies(godot::RenderingDevice& device, std::vector<GpuTopologyResources>& resources);

} // namespace liberafx::godot_adapter::gpu_detail
