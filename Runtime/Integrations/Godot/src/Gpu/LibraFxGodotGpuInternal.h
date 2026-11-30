#pragma once

#include "LibraFxGodotGpu.h"
#include "LibraFxParticleSprite.h"
#include "LibraFxGodotFluid2D.h"
#include "liberafx/gpu/LbFluid2D.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

using Textures = std::unordered_map<std::string, godot::Ref<godot::Texture2D>>;
using Bytes = std::vector<std::uint8_t>;
using NodeId = std::array<std::uint8_t, 16>;
using MatrixRows = std::array<NodeId, 4>;

inline constexpr auto particleStride = liberafx::gpu::kGpuParticleStrideBytes;
inline constexpr auto blockBytes = liberafx::gpu::kGpuInstructionBlockBytes;
inline constexpr auto maxRegisters = liberafx::gpu::kGpuMaxRegisters;
inline constexpr auto maxParticles = liberafx::gpu::kGpuMaxParticlesPerPlayer;
inline constexpr auto maxFlowResources = liberafx::gpu::kGpuMaxFlowResources;
inline constexpr auto maxFlowBytes = liberafx::gpu::kGpuMaxFlowBytes;
inline constexpr auto flowHeaderBytes = liberafx::gpu::kGpuFlowHeaderBytes;
inline constexpr auto missing = std::numeric_limits<std::uint32_t>::max();

struct Kernel {
    godot::String id;
    godot::PackedByteArray packet;
    godot::RID storage;
    godot::RID uniforms;
};

struct Emitter {
    std::uint32_t customFloatStride = 0;
    std::uint32_t presentationColumns = 64;
    std::uint32_t presentationStride = 5;
    godot::RID customStorage;
    std::string proceduralMaterial;
    bool hasSpriteAnimation = false;
    ParticleSpriteAnimation spriteAnimation;
    std::array<Kernel, 2> kernels;
    std::uint32_t capacity = 0;
    std::uint32_t seed = 0;
    float sizeScale = 1.0f;
    bool additive = false;
    godot::Ref<godot::Texture2D> texture;
    std::array<godot::Ref<godot::Texture2D>, maxFlowResources> flowTextures;
    std::array<NodeId, maxFlowResources> flowProducers{};
    std::array<std::uint32_t, maxFlowResources> flowEncodings{};
    std::array<bool, maxFlowResources> generatedPlaneCoordinates{};
    std::array<std::uint32_t, maxFlowResources> generatedFieldIndices{};
    std::array<NodeId, 16> generatedFieldProducers{};
    std::array<godot::Ref<godot::Texture2DRD>, 16> generatedFieldTextures;
    std::uint32_t generatedFieldCount = 0;
    godot::RID flowStorage;
    godot::RID fieldMappingStorage;
    godot::PackedByteArray fieldMappingData;
    godot::RID particles;
    godot::RID output;
    godot::RID publishUniforms;
    godot::Ref<godot::Texture2DRD> outputTexture;
    godot::Ref<godot::ShaderMaterial> material;
    godot::Ref<godot::MultiMesh> multiMesh;
    std::uint64_t visualId = 0;
    NodeId containerId{};
    GeneratorInstanceId instanceId = 0;
    double startTime = 0.0;
    MatrixRows matrixRows{};
    MatrixRows emitterRows{};
    std::array<float, 16> emitterTransform{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    bool hasEmitterMatrix = false;
    bool hasMatrix = false;
    bool generatedTexture = false;
    NodeId textureProducer{};
    godot::String textureOutput;
    double remainder = 0.0;
    double spawnRate = -1.0;
    bool hasBurstTrigger = false;
    NodeId burstCountNode{};
    NodeId burstValueNode{};
    double lastBurstCounter = 0.0;
    std::uint32_t pendingBurst = 0;
    std::uint32_t cursor = 0;
    std::uint32_t frame = 0;
};

struct EmitterTemplate {
    NodeId containerId{};
    std::vector<Emitter> emitters;
    std::vector<Fluid2DProgram> fluids;
    std::vector<GeneratedGpuDrawTexture> drawBindings;
};

auto fail(godot::String& error, const godot::String& detail,
    Result result = Result::InvalidBinary) -> Result;
auto word(const std::uint8_t* bytes) -> std::uint32_t;
auto floatWord(const std::uint8_t* bytes) -> float;
void putWord(std::uint8_t* bytes, std::uint32_t value);
void putFloat(std::uint8_t* bytes, float value);
auto isFloat(std::uint32_t type) -> bool;
auto lanes(std::uint32_t type) -> std::uint32_t;
auto readGeneratedDrawBindings(const Bytes& manifest, const Bytes& renderConfig,
    const std::vector<Fluid2DProgram>& fluids, std::vector<GeneratedGpuDrawTexture>& out,
    godot::String& error) -> Result;
auto readEmitters(const Bytes& containers, const Bytes& manifest, const Bytes& renderConfig,
    const Textures& textures, std::vector<Emitter>& out,
    std::vector<Fluid2DProgram>& fluids, godot::String& error) -> Result;

} // namespace liberafx::godot_adapter::gpu_detail
