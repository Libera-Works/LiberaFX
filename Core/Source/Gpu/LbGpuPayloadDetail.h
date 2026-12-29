#pragma once

// Internal to the GPU payload reader (liberafx/engine/Gpu/LbGpuPayload.h): LbGpuPayload.cpp (scope, render configuration
// bindings, generated draw bindings, Local Field), LbGpuPayloadProgram.cpp (programs, resources, renderers),
// LbGpuPayloadPacket.cpp (LGPK validation), LbGpuPayloadOperators.cpp (operator names, #294), LbGpuPayloadTopology.cpp (topology draws, Field sources, Particle
// Fields), LbGpuPayloadFluid.cpp (Fluid 2D / 3D) and LbGpuPayloadCodec.cpp (SHA-256, Base64, ids, JSON text).

#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Package/LbJson.h"
#include "../Renderer/LbDrawDescriptionDetail.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx::gpu_payload::detail {

// The draw description reader: first-failure error, whole / finite numbers, Target, bounds and material resources.
using Reader = draw::detail::Reader;

inline constexpr std::uint32_t kLbMissingRegister = 0xffffffffu;
inline constexpr std::size_t kLbMaxRenderPacketText = 1024 * 1024; // Base64 characters of a Render-stage packet

auto word(const std::uint8_t* bytes) noexcept -> std::uint32_t;
auto floatWord(const std::uint8_t* bytes) noexcept -> float;
inline auto isFloat(std::uint32_t type) noexcept -> bool { return type == 0 || (type >= 4 && type <= 6); }
inline auto lanes(std::uint32_t type) noexcept -> std::uint32_t { return type >= 4 ? type - 2 : 1; }

// A canonical node id: 36 characters (8-4-4-4-12 hex digits), not all zero.
auto nodeId(const json::Value& value, Id& out) noexcept -> bool;
// An id or name token: 1..128 bytes without NUL.
auto token(std::string_view text) noexcept -> bool;
// An engine identity (texture, material, asset path or builtin: token): 1..kLbMaxIdentityBytes bytes without NUL.
auto identity(std::string_view text) noexcept -> bool;
// A tag: 1..kLbMaxTagBytes bytes without NUL.
auto tag(std::string_view text) noexcept -> bool;
// value as strict canonical Base64 of at most maximumText characters.
auto base64(const json::Value& value, std::size_t maximumText, std::vector<std::uint8_t>& out) -> bool;
// A JSON value as compact UTF-8 JSON text.
auto text(const json::Value& value) -> std::string;
auto path(const std::string& base, const char* member) -> std::string;
auto path(const std::string& base, std::size_t index) -> std::string;

// Row node ids (count of them) of a binding; false on a malformed list.
auto rows(const json::Value& value, std::size_t count, std::vector<Id>& out) noexcept -> bool;
// An optional "bounds" (absent: none) and a required-or-absent "target", by the draw description rules.
auto bounds(Reader& reader, const json::Value& item, const std::string& where, std::optional<draw::Bounds>& out) -> bool;

// #294: the packet's operator names (carrier's operators and operatorPacks) to table's numbers (LbGpuPayloadOperators.cpp).
auto resolveOperators(Reader& reader, const json::Value& carrier, const std::string& where,
    std::vector<std::uint8_t>& packet, const OperatorTable& table, std::vector<NodePackUse>* packs = nullptr) -> bool;
// Against engineOperatorTable(). packs receives the project's packs that it does not have yet.
auto resolveOperators(Reader& reader, const json::Value& carrier, const std::string& where, std::vector<std::uint8_t>& packet,
    std::vector<NodePackUse>* packs = nullptr) -> bool;
// #326: an operator of a project's interpreter: element-wise over floats, a Float input widens to the other lanes.
struct ProjectOperator final {
    std::uint32_t number = 0, inputs = 0;
    std::string pack, call; // call: its line in the pack's hash
};
struct ProjectOperators final {
    OperatorTable packs;
    std::vector<ProjectOperator> operators; // [number - kLbGpuPackNumbers]
    auto find(std::uint32_t number) const noexcept -> const ProjectOperator*;
};
// Never null. One project interpreter for each process.
auto projectOperators() -> std::shared_ptr<const ProjectOperators>;

// A Render-stage packet ({base64, stride, outputs}) for a renderer kind, or the Ribbon layout when ribbon is set.
// customWords: the CustomData words per particle the packet may read as named attributes (a CPU sprite's customStride,
// #151 2b, the named attributes of a GPU program, or a ribbon's point values, #225); the packet header must declare the same count. 0: only the particle attributes 0..11.
auto renderProgram(Reader& reader, const json::Value& graph, const std::string& where, RendererKind kind, bool ribbon,
    RenderProgram& out, std::uint32_t customWords = 0) -> bool;
// A Custom Topology rule graph ("custom" of a topology draw).
auto customTopology(Reader& reader, const json::Value& value, const std::string& where, CustomTopology& out) -> bool;

// One program's delivery (programs[i].delivery), without the render configuration bindings.
auto program(Reader& reader, const json::Value& delivery, const std::string& where, Program& out) -> bool;
// delivery.topologyDraws, fieldSource and particleFields.
auto topologyDraws(Reader& reader, const json::Value& delivery, const std::string& where, std::uint32_t capacity,
    std::uint32_t customStride, std::vector<TopologyDraw>& out) -> bool;
auto fieldSource(Reader& reader, const json::Value& owner, const std::string& where, std::optional<FieldSource>& out)
    -> bool;
auto particleFields(Reader& reader, const json::Value& delivery, const std::string& where, std::uint32_t customStride,
    std::vector<ParticleField>& out) -> bool;
auto pointSetPublishes(Reader& reader, const json::Value& delivery, const std::string& where, std::uint32_t capacity,
    const std::vector<TopologyDraw>& draws, std::vector<PointSetPublish>& out) -> bool;
// #175: both packets record events (header word 14 = 1) exactly when an Event Points entry publishes this system.
auto recordsEvents(Reader& reader, const std::string& where, const Program& program) -> bool;
auto eventSpawn(Reader& reader, const json::Value& delivery, const std::string& where, Program& program) -> bool;
// A fluidPrograms / fluid3DPrograms entry (settings, renderer, pushing Field lowering, fieldGrid, fieldSource).
auto fluid2D(Reader& reader, const json::Value& entry, const std::string& where, Fluid2D& out) -> bool;
auto fluid3D(Reader& reader, const json::Value& entry, const std::string& where, Fluid3D& out) -> bool;

} // namespace liberafx::gpu_payload::detail
