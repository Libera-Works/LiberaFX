#pragma once

// #139 draw descriptions: Core reads a scope's render configuration (the package's block LFDR) once and
// returns what to draw, with every engine-neutral rule applied (Target and Sort Group resolution, bounds, metaball
// settings, blend, the Material pin merge on model renderers). Adapters turn a DrawDescription into engine draw
// calls; they do not read the block. docs/design/custom-engine-core.md lists the rules.
//
// The C ABI view of the same data is liberafx/Renderer.h.

#include "liberafx/engine/Renderer/LbDrawLevels.h"
#include "liberafx/engine/Particles/LbParticleSort.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::gpu_payload { struct RenderProgram; }
namespace liberafx::blocks { class Block; }

namespace liberafx::draw {

// #285 why a draw depends on the camera that draws it (docs/design/camera-views.md, "Per-view evaluation"). Values
// match the compiler's ViewDependence and LIBERA_VIEW_DEPENDENT_*. A draw with any bit is evaluated once per camera.
enum ViewDependence : std::uint32_t {
    kLbViewDependentViewRows = 1,     // the Render Graph reads the Render View matrix rows
    kLbViewDependentProjection = 2,   // the Render Graph reads the Render View projection
    kLbViewDependentSort = 4,         // sorted by View Depth or Distance
    kLbViewDependentRibbonFacing = 8  // a camera-facing ribbon
};
inline constexpr std::uint32_t kLbViewDependentAll = 15;

using Id = std::array<std::uint8_t, 16>; // compiler big-endian GUID bytes, as everywhere in packages

enum class Kind : std::uint32_t {
    Sprite = 0,     // CPU Sprite Renderer
    Model = 1,      // CPU Model Renderer
    Metaball = 2,   // CPU Metaball Renderer
    Ribbon = 3,     // Ribbon Renderer (CPU / Direct)
    DebugText = 4,  // preview-only text (scene node)
    DebugModel = 5, // preview-only model (scene node)
    Decal = 6,      // #171 Decal Renderer (CPU / Direct): engine decals placed by the Render Graph
    Project = 7,    // #302 a renderer of the project (CPU / Direct): its own engine code draws it (LbRendererFrame.h)
    Light = 8,      // #150 Light Renderer (CPU / Direct): particles that light the scene (LbLights.h)
    RadialBlur = 9, // #556 Radial Blur Renderer (CPU / Direct)
};

enum class TargetKind : std::uint32_t { Framebuffer = 0, RenderTexture = 1 };
// A renderer's override of its slot's blend; Slot = use the slot's own blend.
enum class SlotBlend : std::uint32_t { Slot = 0, Add = 1, Max = 2, Alpha = 3, Multiply = 4 };
enum class BoundsMode : std::uint32_t { Auto = 0, Fixed = 1, Camera = 2 };

// Draw order rules (docs/design/sort-order.md): Global Order −128..127 comes from the scope's Sort Group the renderer
// names; order is the place in the Draw Stack, 0..2^20: in the scope as
// describeRender reads it, in the whole effect from an EffectPlan (#647). A render-texture target has no group (globalOrder 0).
inline constexpr std::int32_t kLbMinGlobalOrder = -128, kLbMaxGlobalOrder = 127;
inline constexpr std::uint32_t kLbMaxOrder = 1u << 20;
// Bounds limits (docs/design/bounds.md): padding 0..1e6, center and extent lanes within ±1e7.
inline constexpr double kLbMaxBoundsPadding = 1e6, kLbMaxBoundsLane = 1e7;
// Preview-only debug draws (liberafx/engine/Host/LbDebugDrawQueue.h): size in (0, 1e4], text and asset path bytes.
inline constexpr double kLbMaxDebugSize = 1e4;
inline constexpr std::size_t kLbMaxDebugTextBytes = 1024, kLbMaxDebugAssetBytes = 512;

struct Target final {
    TargetKind kind = TargetKind::Framebuffer;
    std::string slot;  // RenderTexture: the project slot name
    SlotBlend blend = SlotBlend::Slot;
    std::uint32_t group = 0; // Framebuffer: the scope's Sort Group index
    std::int32_t globalOrder = 0; // resolved from the Sort Group
    std::uint32_t order = 0;
    // #146/#185 the entry of RenderDescription::levels this draw follows (levels::kLbNoLevels = draws everywhere).
    std::int32_t levels = levels::kLbNoLevels;
};

struct Bounds final {
    BoundsMode mode = BoundsMode::Auto;
    double padding = 0.5;
    std::array<double, 3> center{};
    std::array<double, 3> extent{};
};

struct MaterialParameter final {
    std::string name;
    bool vector = false; // false: scalar
    std::int32_t slot = 0, association = 0, index = -1;
};

// A renderer input: a value the adapter reads each frame (a graph node's output when source is set, else defaults)
// and, when parameter is set, writes into that material parameter.
struct Input final {
    std::string id;
    std::uint32_t width = 1; // 1..4
    std::optional<Id> source;
    std::uint32_t sourceComponent = 0;
    std::array<double, 4> defaults{};
    std::optional<MaterialParameter> parameter;
};

// #300 (docs/design/shared-materials.md, section 4): the material parameters every instance of a Sprite or Model draw holds,
// as four channels each. Blocks are contiguous from firstChannel, so instance data is blocks.size() * 4 floats after it:
// offset >= 0 reads the Render Graph's output row there, else every instance holds value. names[i] is empty for a block
// nothing names. Empty blocks (the usual case) cost nothing.
inline constexpr std::int64_t kLbFirstModelParameterChannel = 4, kLbFirstSpriteParameterChannel = 32, kLbLastParameterChannel = 156;
inline constexpr std::size_t kLbMaxMaterialParameterBlocks = 36;
// #375 (docs/design/material-axes.md) the two world ports, on a sprite too: three numbers of the output row, which reach the
// material in the host's axes; World Offset also in its units. No other block is converted.
inline constexpr std::int64_t kLbWorldOffsetChannel = 24, kLbWorldDirectionChannel = 28;
// #351 the block of a Vertex Animation: its lane 2 (channel 22) is the place in the animation, one number of the output row, 0 to 1
// for once through it. The other lanes are 0. The block has no name, because no material of a user reads it.
inline constexpr std::int64_t kLbVertexAnimationChannel = 20;
inline constexpr std::uint32_t kLbVertexAnimationLane = 2;
// In a block's offset for gpu-instance-parameters: a world port, whose value is EffectToHost::code.
inline constexpr std::uint32_t kLbWorldPortBit = 0x40000000u;
// The same for the block of a Vertex Animation: one number for its lane 2.
inline constexpr std::uint32_t kLbVertexAnimationBit = 0x80000000u;
struct MaterialParameterBlock final {
    std::int32_t offset = -1;
    float value[4]{};
};
// What the numbers at a block's offset are. The C ABI has the same numbers (LIBERA_MATERIAL_PARAMETER_*).
enum class MaterialParameterUse : std::uint32_t { Value = 0, WorldOffset = 1, WorldDirection = 2, Animation = 3 };

// The constants of the kernel gpu-instance-parameters, as it reads them: every number has its place in a constant buffer.
struct MaterialParameterConstants final {
    std::uint32_t capacity = 0, outputStride = 0, blocks = 0, base = 0;
    std::uint32_t info[4]{}; // parts, part-major, ordered, 0
    std::uint32_t offsets[kLbMaxMaterialParameterBlocks]{}; // kLbWorldPortBit, kLbVertexAnimationBit; ~0: the values below
    float values[kLbMaxMaterialParameterBlocks][4]{};
};
static_assert(sizeof(MaterialParameterConstants) == 752);

// One run of the kernel (#574): what an engine knows about its draw.
struct MaterialParameterPass final {
    const MaterialParameterBlock* blocks = nullptr;
    std::uint32_t blockCount = 0, firstChannel = 0;
    std::int32_t animation = -1;   // MaterialParameters::animation()
    std::int32_t colorOffset = -1; // 0 or more: a block before the others with the four numbers there (a model's colour)
    std::uint32_t capacity = 0, outputStride = 0, parts = 1;
    bool partMajor = false; // a CPU sprite's instances: part by part
    bool ordered = false;   // a table names the drawn slots
    // For the world ports: three rows, effectToHostStride floats apart, that hold a basis (EffectToHost::code).
    const float* effectToHost = nullptr;
    std::size_t effectToHostStride = 4;
};
// Fills all of out. False, and out is not changed: no blocks, too many, or a world port without effectToHost.
LIBERA_RUNTIME_CORE_API auto materialParameterConstants(const MaterialParameterPass& pass, MaterialParameterConstants& out) noexcept -> bool;

struct MaterialParameters final {
    std::uint32_t firstChannel = 0;
    std::vector<MaterialParameterBlock> blocks;
    std::vector<std::string> names;
    auto empty() const noexcept -> bool { return blocks.empty(); }
    // One past the last channel: the custom data floats an instance needs (0 without parameters).
    auto endChannel() const noexcept -> std::uint32_t
    {
        return blocks.empty() ? 0u : firstChannel + static_cast<std::uint32_t>(blocks.size()) * 4u;
    }
    // The block of a world port (kLbWorldOffsetChannel, kLbWorldDirectionChannel), or -1 when the draw does not pass it.
    LIBERA_RUNTIME_CORE_API auto port(std::int64_t channel) const noexcept -> std::int32_t;
    // The block of a Vertex Animation (MaterialParameters of a draw with animationOffset), or -1.
    LIBERA_RUNTIME_CORE_API auto animation() const noexcept -> std::int32_t;
    LIBERA_RUNTIME_CORE_API auto use(std::size_t block) const noexcept -> MaterialParameterUse;
    // Whether the draw passes a world port: the GPU then runs the kernel WriteWorld, else Write.
    auto world() const noexcept -> bool { return port(kLbWorldOffsetChannel) >= 0 || port(kLbWorldDirectionChannel) >= 0; }
    // The longest World Offset of count output rows, in metres (0 without the port): how much an automatic box grows.
    LIBERA_RUNTIME_CORE_API auto reach(const double* rows, std::size_t stride, std::size_t count) const noexcept -> double;
    // One instance's blocks.size() * 4 floats from its output row; a value that is not finite becomes the default.
    LIBERA_RUNTIME_CORE_API void write(const double* row, float* destination, const EffectToHost& host) const noexcept;
    LIBERA_RUNTIME_CORE_API void write(const float* row, float* destination, const EffectToHost& host) const noexcept;
};

struct MaterialSlot final {
    std::int32_t slot = 0;
    std::string path; // engine material path or binding
};

struct Texture final {
    std::string name;
    std::int32_t slot = 0;
    std::string path;
    std::int32_t association = 0, index = -1;
};

struct SpriteAnimation final {
    std::uint32_t version = 0, partCount = 0;
    std::vector<double> values;
};

struct Metaball final {
    double isoLevel = 0.5, voxelSize = 0.1;
    std::uint32_t maxGridResolution = 48;
};

// #171 a Decal Renderer's settings (docs/site/decal-renderer.md). Surfaces tilted more than maxAngle degrees from
// the box's Y Axis get no decal (180 = every surface); adapters map it onto their engine's angle fade.
inline constexpr double kLbDecalDefaultMaxAngle = 180;
struct Decal final {
    double maxAngle = kLbDecalDefaultMaxAngle;
};

// #150 a Light Renderer's settings (docs/design/light-renderer.md). Fake: drawn over the picture; an engine or renderer that
// cannot do that makes engine lights instead. maximum: how many particles may be engine lights at once.
enum class LightType : std::uint32_t { Fake = 0, Engine = 1 };
inline constexpr std::uint32_t kLbDefaultLights = 8, kLbMaxLights = 4096;
struct LightSettings final {
    LightType type = LightType::Fake;
    std::uint32_t maximum = kLbDefaultLights;
};

// #556 a Radial Blur Renderer (docs/design/post-process.md §10.2): each particle is a place that the radial blur goes out from.
// SpawnableHost::radialBlurPoints works it out, so an adapter leaves this draw alone.
struct RadialBlurSettings final {
    bool depthTest = true; // what stands in front of a place stays sharp
};

// #302 a project's own renderer (docs/design/project-renderers.md): the name and typeId its engine code registers with, and
// the card's own parameters, constant for the draw. What changes per particle is an output of its Render Graph.
inline constexpr std::size_t kLbMaxRendererNameBytes = 256, kLbMaxRendererValues = 64, kLbMaxRendererValueIdBytes = 64,
    kLbMaxRendererValueTextBytes = 1024;
enum class RendererValueType : std::uint32_t { Float = 0, Int = 1, Bool = 2, String = 3 };
struct RendererValue final {
    std::string id;
    RendererValueType type = RendererValueType::Float;
    std::uint32_t width = 0;       // 1..4 numbers; 0 for a String
    std::array<double, 4> value{}; // Bool: 0 or 1
    std::string text;              // String
};
struct ProjectRenderer final {
    std::string name; // "studio.renderers.fx/Shockwave"
    Id typeId{};
    std::vector<RendererValue> values;
};
// <owner>.renderers.<area>/<name>, at most kLbMaxRendererNameBytes, no control characters.
LIBERA_RUNTIME_CORE_API auto validRendererName(std::string_view name) noexcept -> bool;

// #219 soft particles and camera fade of the built-in sprite material (docs/design/soft-particles.md), in metres. Only
// sprites drawn with builtin:default-sprite-alpha carry them (JSON softParticles: distance, cameraFadeStart,
// cameraFadeLength); a Procedural Material uses its Depth Fade and Camera Fade operations instead. The fade multiplies
// the sprite's alpha: saturate(behind / distance) when distance > 0, times saturate((camera distance - start) / length)
// when length > 0. All zero (the default) draws as before.
inline constexpr double kLbMaxSoftDistance = 100, kLbMaxCameraFade = 10000;
struct SoftParticles final {
    double distance = 0;
    double fadeStart = 0, fadeLength = 0;
    auto enabled() const noexcept -> bool { return distance > 0 || fadeLength > 0; }
    // Every value finite and in range: distance and length 0 (off) or up to their maximum, start 0..kLbMaxCameraFade.
    auto valid() const noexcept -> bool
    {
        return distance >= 0 && distance <= kLbMaxSoftDistance && fadeStart >= 0 && fadeStart <= kLbMaxCameraFade &&
            fadeLength >= 0 && fadeLength <= kLbMaxCameraFade;
    }
};

// The model a Model renderer draws, after the Material pin merge: when the card's Material pin carries an Engine
// Material, its slots replace the model's slots of the same number, and the model's textures and material
// parameters for those slots are replaced by the card's.
struct Model final {
    std::string assetPath; // empty for a Procedural Model
    std::vector<MaterialSlot> materials;
    std::vector<Texture> textures;
    std::vector<Input> inputs; // material parameters, then the placement inputs position, rotation, scale, tint
};

// #151 2b: one named attribute of a CPU sprite's GPU program. Per particle the engine writes, as float, the value
// the CPU Render Graph evaluator passes for that input: Seed = SplitMix64 of the ID, ID, Normalized Age (Age / Life
// clamped to 0..1, 0 when Life is 0), the normalized Orientation (identity when zero), or Particle Custom slot index.
struct CpuSpriteGpuInput final {
    enum class Source : std::uint8_t { Seed, Id, NormalizedAge, Orientation, Custom };
    Source source = Source::Seed;
    std::uint32_t index = 0;   // Particle Custom slot (Custom only)
    std::uint32_t offset = 0;  // first word in the uploaded particle
    std::uint32_t width = 1;   // 4 for Orientation, else 1
};

struct CpuSpriteGpuProgram final {
    // How the Render Graph's Position output follows the particle (the compiler's positionSource): Particle = the
    // particle position (Local Position), DrawnParticle = the Draw Matrix times it (Position). With either, Auto bounds
    // are the CPU positions of the current frame plus the drawn sprites' reach (liberafx/engine/Renderer/LbCpuSpriteGpu.h); None =
    // the scene-wide box unless the bounds are Fixed (boundsFallback says why).
    enum class PositionSource : std::uint8_t { None, Particle, DrawnParticle };
    std::shared_ptr<const gpu_payload::RenderProgram> program; // the packet, output stride and sprite slots
    std::vector<CpuSpriteGpuInput> inputs;
    // #394: the rows an uploaded particle has, those the packet reads (gpu::gpuUploadLayout) and those of the inputs. The shaders get it as ParticleLayout.
    std::uint32_t particleLayout = 0;
    PositionSource positionSource = PositionSource::None;
    std::string boundsFallback;
    // The Size output (the compiler's sizeSource): the particle size times the Draw scale (Particle) or sizeConstant
    // (Constant); with either the sprites' reach is bounded on the CPU (cpuSpriteGpuSizeReach) before the GPU
    // measures it.
    enum class SizeSource : std::uint8_t { None, Particle, Constant };
    SizeSource sizeSource = SizeSource::None;
    double sizeConstant[2]{};
};

struct Draw final {
    Kind kind = Kind::Sprite;
    Id nodeId{}; // the renderer's card (or the scene node): its own in every draw
    // The CPU Particle or Direct Draw whose particles this draw shows (the id of cpuParticleCount and the particle reads).
    // Several renderers of one system share it. Zeros for a ribbon (its source is in ribbon) and a scene node.
    Id systemNodeId{};
    Target target;
    Bounds bounds;
    // Sprite: the material ("builtin:default-sprite-alpha", blended as alpha; only a material adds, #342;
    // "builtin:procedural-material", "builtin:engine-material" or an engine path); Ribbon: its asset path;
    // DebugModel: the model asset.
    std::string material;
    double drawScale = 1;
    bool frameBlend = false;
    // #168 Sprite / Model: the order the particles are drawn in (liberafx/engine/Particles/LbParticleSort.h).
    ParticleSortMode sortMode = ParticleSortMode::None;
    // #226 how: Exact, Cells (n^3 cells of the measured box) or Buckets (B key buckets); resolution n or B.
    ParticleSortMethod sortMethod = ParticleSortMethod::Exact;
    std::uint32_t sortResolution = 0;
    // The Render Graph each particle (or ribbon point) is evaluated with; null when the renderer has none.
    std::shared_ptr<const RenderGraphProgram> renderGraph;
    std::vector<std::uint8_t> renderGraphBytes; // the same program as LFRG bytes (C ABI hosts load it themselves)
    // Offsets (in the Render Graph's output floats) of the outputs this kind requires, in this order; -1 past them.
    //   Sprite:   position 3, right 3, up 3, size 2, color 4
    //   Model:    position 3, xAxis 3, yAxis 3, zAxis 3, scale 3, color 4
    //   Metaball: position 3, radius 1, weight 1, color 4
    //   Decal:    position 3, xAxis 3, yAxis 3, zAxis 3, size 3, color 4 (the box projects along -yAxis; size in
    //             metres is width X, projection depth Y, length Z)
    //   Light:    position 3, color 4, brightness 1, radius 1
    //   RadialBlur: position 3, strength 1, reach 1, length 1; the others are found by name (LbRadialBlurCards.h)
    //   Project:  position 3; its other outputs are found by name
    // Ribbon graphs are checked by ribbon_adapter::loadRenderGraph (ribbon->renderGraph).
    std::array<std::int32_t, 6> renderSlots{-1, -1, -1, -1, -1, -1};
    // #151 2b, #285 stage 2, Sprite and Model: the same Render Graph as a GPU Render-stage packet for the GPU chain,
    // with CPU semantics (docs/design/cpu-particle-speed.md, "Fix 2b"); null when the compiler could not lower it that
    // way, and gpuRenderFallback says why (the draw stays on the CPU path).
    std::optional<CpuSpriteGpuProgram> gpuRenderGraph;
    std::string gpuRenderFallback;
    // #285 why the draw depends on the camera that draws it (ViewDependence bits, docs/design/camera-views.md
    // "Per-view evaluation"); 0 = evaluated once per step and shared by every camera.
    std::uint32_t viewDependent = 0;
    MaterialParameters materialParameters; // #300 Sprite, Model
    // #300 (docs/design/shared-materials.md) Sprite, Model, Decal: why each effect needs a material of its own, so its
    // draws do not merge with the same draw of another effect; empty = the material is shared.
    std::string unmerged;
    std::optional<std::array<Id, 4>> drawMatrix;
    std::optional<SpriteAnimation> spriteAnimation;
    std::optional<Id> proceduralTexture, proceduralMaterial, proceduralModel;
    std::vector<MaterialSlot> materials;
    std::vector<Texture> textures;
    std::vector<Input> inputs;
    std::vector<std::int32_t> materialCustomSlots;
    Metaball metaball;           // Metaball
    Decal decal;                 // Decal: materials / textures / inputs hold its Engine Material
    LightSettings light;         // Light
    RadialBlurSettings radialBlur; // RadialBlur
    SoftParticles soft;          // Sprite with a built-in default material (#219)
    std::optional<Model> model;  // Model
    std::optional<ribbon_adapter::Definition> ribbon; // Ribbon
    std::optional<ProjectRenderer> project; // Project: materials / textures / inputs hold its Engine Material
    // DebugText / DebugModel: inputs are row0..row3 (width 4, the world Matrix rows) and visible (width 1).
    std::string text;            // DebugText
    double textSize = 0;         // DebugText / DebugModel
};

// A GPU draw transform binding: the node whose matrix rows (graph outputs) place a GPU system.
struct RowBinding final {
    Id nodeId{};
    std::vector<Id> rows;
};

// Procedural resources (proceduralResources): at most 64 per render configuration, each input
// id at most 128 bytes, models and programs at most 64 MiB together. The pixels of textures are not in that sum: their size is
// the author's choice, 512 MiB for the largest, and the editor shows it.
// #351 VertexAnimation: a model whose vertices move from a texture. A draw names it as its proceduralModel. It has no program and
// no inputs: SpawnablePackage::vertexAnimations has its mesh and frames under `animation`.
// #647 EngineTexture: a picture of the project (ProceduralResource::path) for a texture slot of a material. It has no program either:
// the adapter loads it, and hands it over where it would hand over the pixels of a Procedural Texture.
enum class ProceduralKind : std::uint32_t { Model = 0, Texture = 1, Material = 2, VertexAnimation = 3, EngineTexture = 4 };
inline constexpr std::size_t kLbMaxTexturePathBytes = 1024;
inline constexpr std::size_t kLbMaxProceduralResources = 64, kLbMaxProceduralInputs = 128, kLbMaxPixelInputs = 4096;
inline constexpr std::size_t kLbMaxProceduralInputIdBytes = 128;
inline constexpr std::size_t kLbMaxProceduralNameBytes = 1024;
inline constexpr std::uint64_t kLbMaxProceduralBytes = 64ull * 1024 * 1024;

// What feeds a texture slot of a material: a Procedural Texture (or Engine Texture) of the same configuration, or an output of a Fluid 2D of the scope
// (#488, docs/design/fluid-fields.md section 12), numbered as gpu_payload::GeneratedOutput. The adapter hands over the live picture,
// the same as for an Engine Material (GeneratedDrawBinding), and a black, transparent one where the fluid has none or is off. The
// program knows the order of its rows and its edge.
enum class TextureOutput : std::uint32_t { ProceduralTexture = 0, FluidDye = 1, FluidField = 3 };

// A Procedural Model, Texture or Material node of the scope. Draws name it by nodeId (Draw::proceduralModel,
// proceduralTexture, proceduralMaterial); adapters evaluate it with procedural_adapter::Resource(definition).
struct ProceduralResource final {
    Id nodeId{};
    ProceduralKind kind = ProceduralKind::Model;
    // The decoded program with its inputs (a model: the connected ones and the step each writes; a texture or material:
    // 3 per pixel operation, in order) and, for a material, the mask of its texture slots.
    procedural_adapter::Definition definition;
    std::vector<Id> textures; // material slots, at most LIBERA_PIXEL_MAX_TEXTURES: the Procedural Texture or Engine Texture resource or the Fluid 2D feeding each, or an empty id
    std::vector<TextureOutput> textureOutputs; // for each of them, which of the two it is and the output of the fluid
    // Constant resources only (no connected input, no animation; a material's textures constant too): equal bytes
    // mean equal output, so adapters may share one result between effects. Empty otherwise.
    procedural_adapter::Identity identity;
    // What the evaluated model or the output texture keeps. A model that reads Point Sets: the least; definition.maximumBytes
    // is the most. A Vertex Animation: 0, since only the package knows its size.
    std::uint64_t retainedBytes = 0;
    std::array<std::uint8_t, 16> animation{}; // VertexAnimation: its key in the package
    std::string path;                         // EngineTexture: the texture in the project
};

// The pixels of a Procedural Texture: RGBA16F, no mipmaps. 0 for the other kinds.
[[nodiscard]] inline auto textureBytes(const ProceduralResource& resource) noexcept -> std::uint64_t
{
    const auto side = static_cast<std::uint64_t>(resource.definition.resolution);
    return resource.kind == ProceduralKind::Texture ? side * side * 8 : 0;
}

// What a resource adds to proceduralBytes.
[[nodiscard]] inline auto countedBytes(const ProceduralResource& resource) noexcept -> std::uint64_t
{
    return resource.retainedBytes - textureBytes(resource);
}

struct RenderDescription final {
    std::string renderView = "Game";
    std::vector<std::int32_t> sortGroups; // Global Order per Sort Group
    std::vector<Draw> draws;              // scene nodes first, then CPU particle renderers, in package order
    std::vector<RowBinding> gpuDrawTransforms, gpuEmitterTransforms, gpuDiscontinuity;
    std::vector<ProceduralResource> procedural; // in package order
    std::uint64_t proceduralBytes = 0;          // the sum of retainedBytes without the pixels of textures (textureBytes)
    // #146/#185: which draws draw at which quality tier and LOD band (docs/design/quality-lod.md). Not present = all.
    levels::DrawLevels levels;
};

// The procedural resource with this node id, or null.
LIBERA_RUNTIME_CORE_API auto findProcedural(const RenderDescription& description, const Id& nodeId)
    -> const ProceduralResource*;

// #357: the name of the asset that an import makes from a resource: the name of its node, with "_" for each character that a
// file system or an engine refuses, cut to 96 bytes; "Texture", "Material" or "Model" when it is empty. Two resources can have
// the same one: an import adds a number, in the order of the package.
LIBERA_RUNTIME_CORE_API auto assetName(const ProceduralResource& resource) -> std::string;

struct DescribeError final {
    Result result = Result::Ok;
    std::string message; // what was wrong and where (a field path); empty on success
};

// Whether a slot of the material shows a fluid, and whether it shows the dye: without the fluid such a material has nothing to draw,
// while one that reads only the field reads a fluid that stands still.
[[nodiscard]] inline auto readsFluid(const ProceduralResource& resource, bool dyeOnly = false) noexcept -> bool
{
    for (const auto output : resource.textureOutputs)
        if (output == TextureOutput::FluidDye || (output == TextureOutput::FluidField && !dyeOnly)) return true;
    return false;
}

// #265, #574 (docs/design/draw-batching.md §5a): whether the CPU sprites or models of this draw may be one with those of other effects.
// Not a draw that views hide per effect (a tier or an LOD band), that goes into a render target slot, or whose Render Graph has no
// position to move each effect by; and not one of a stack, which stays together: a draw beside a ribbon, GPU
// particles or another particle renderer of its Sort Group in the same scope. (Lights are in no stack.) The answer holds for
// every play; what the engine itself cannot draw in a batch, it leaves out on top. gpuParticles: the scope has a GPU system.
LIBERA_RUNTIME_CORE_API auto mayShareBatch(const RenderDescription& description, std::size_t draw, bool gpuParticles) noexcept -> bool;

// Reads a render configuration (an LFDR block, docs/design/effect-ir.md 4.3). Debug draws are kept only with includePreview. On failure
// out is unchanged and error (when given) says why: InvalidBinary for malformed or out-of-range data,
// UnsupportedBinary for a block of another version or byte order, for the JSON of an older tool and for a Procedural Model
// of an older converter, InsufficientWork when the procedural resources exceed kLbMaxProceduralBytes. Two draws (or two entries of one
// GPU binding list) with the same node id are malformed, and so is a draw naming a procedural resource the
// configuration does not hold (or one of another kind; only Model renderers take a Procedural Model).
// #391 featureLevel: the level of the renderer in use (SpawnableHost::featureLevel); the draws and procedural resources that are off
// at it are not in the description. 0 describes everything.
// #394 opened: the block, when the caller has checked it already; then the bytes are not read.
LIBERA_RUNTIME_CORE_API auto describeRender(const std::uint8_t* bytes, std::size_t byteCount, RenderDescription& out,
    bool includePreview = false, DescribeError* error = nullptr, std::uint32_t featureLevel = levels::kLbNoFeatureLevel,
    const blocks::Block* opened = nullptr) -> Result;

} // namespace liberafx::draw
