// Package GPU manifest reading helpers shared by LiberaFxGodotGpuJson.cpp, LiberaFxGodotGpuPacket.cpp,
// LiberaFxGodotGpuFluid2DManifest.cpp and LiberaFxGodotGpuManifest.cpp.
#pragma once
#include "LiberaFxGodotGpuInternal.h"

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
using liberafx::gpu::Fluid2DSettings;

auto text(const Dictionary& dictionary, const char* key) -> String;
auto number(const Variant& value) -> double;
auto number(const Dictionary& dictionary, const char* key) -> double;
auto textKey(const String& name) -> std::string;
auto noNul(const String& value) -> bool;
auto token(const String& name) -> bool;
auto object(const Variant& value, Dictionary& out) -> bool;
auto array(const Dictionary& dictionary, const char* key, Array& out) -> bool;
auto parseJson(const Bytes& bytes) -> Variant;
auto hexDigit(char32_t c) -> int;
auto guid(const String& name, std::array<std::uint8_t, 16>& out) -> bool;
auto nodeId(const String& value, std::array<std::uint8_t, 16>& out) -> bool;
auto floatWord(const std::uint8_t* bytes) -> float;
void putWord(std::uint8_t* bytes, std::uint32_t value);
void putFloat(std::uint8_t* bytes, float value);
auto lanes(std::uint32_t type) -> std::uint32_t;
auto validatePacket(const Kernel& kernel, std::uint32_t stage, std::uint32_t customStride,
    std::array<bool, kLbMaxFlowResources>& flowUsed, std::array<bool, kLbMaxFlowResources>& fieldUsed,
    std::array<bool, kLbMaxFlowResources>& depthUsed, String& error) -> Result;
// A Field2D slot's contract (#82), as Unreal's ReadFieldSlot: returns the packet encoding
// (channel | outOfBounds << 4 | nearest << 8) and the sampled components.
auto readFieldContract(const Dictionary& resource, std::uint32_t& encoding, std::uint32_t& components, bool& volume, String& error) -> Result;
auto readRenderGraph(const Dictionary& renderer, EmitterConfig& emitter, String& error) -> Result;
auto unsignedSetting(const Dictionary& settings, const char* key, std::uint32_t& output) -> bool;
auto floatSetting(const Dictionary& settings, const char* key, float& output) -> bool;
auto readFluid2DSettings(const Dictionary& values, Fluid2DSettings& settings,
    String& detail, const Array* worldFieldIndices = nullptr) -> bool;
auto readFluid2DPrograms(const Array& entries, std::vector<NodeId>& ids,
    const std::vector<std::pair<NodeId, MatrixRows>>& bindings,
    std::vector<Fluid2DProgram>& programs, String& error) -> Result;
auto readFluid3DPrograms(const Array& entries, std::vector<NodeId>& ids,
    const std::vector<std::pair<NodeId, MatrixRows>>& bindings, std::vector<Fluid3DProgram>& programs, String& error) -> Result;
auto readContainerManifest(const Bytes& containers, const Bytes& manifest,
    std::vector<std::array<std::uint8_t, 16>>& ids, Array& programs,
    Array& fluidPrograms, Array& volumePrograms, String& error) -> Result;
auto readDrawMatrices(const Bytes& renderConfig, const std::vector<NodeId>& ids,
    std::vector<std::pair<NodeId, MatrixRows>>& bindings, String& error, const char* field = "gpuDrawTransforms") -> Result;
auto stageIndex(const String& stage) -> int;
auto readTopologyDraws(const Dictionary& delivery, const Textures& textures, std::uint32_t capacity,
    std::vector<GpuTopologyDraw>& out, String& error) -> Result;
auto readFieldSource(const Dictionary& delivery, GpuFieldSourceConfig& out, String& error) -> Result;
auto readEmitter(const Dictionary& delivery, const Textures& textures, EmitterConfig& emitter,
    String& error) -> Result;

} // namespace liberafx::godot_adapter::gpu_detail
