#pragma once

// Internal to the GPU payload reader (liberafx/engine/Gpu/LbGpuPayload.h): LbGpuPayload.cpp (scope, render configuration
// bindings, generated draw bindings, Local Field), LbGpuPayloadProgram.cpp (programs, resources, renderers),
// LbGpuPayloadPacket.cpp (LGPK validation), LbGpuPayloadOperators.cpp (operator names, #294), LbGpuPayloadTopology.cpp (topology draws, Field sources, Particle
// Fields), LbGpuPayloadFluid.cpp (Fluid 2D / 3D) and LbGpuPayloadCodec.cpp (SHA-256, Base64, ids).

#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include "../Renderer/LbDrawBlockReader.h"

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
inline constexpr std::size_t kLbMaxRenderPacket = 768 * 1024; // bytes of a Render-stage packet

auto word(const std::uint8_t* bytes) noexcept -> std::uint32_t;
auto floatWord(const std::uint8_t* bytes) noexcept -> float;
inline auto isFloat(std::uint32_t type) noexcept -> bool { return type == 0 || (type >= 4 && type <= 6); }
inline auto lanes(std::uint32_t type) noexcept -> std::uint32_t { return type >= 4 ? type - 2 : 1; }

// An id or name token: 1..128 bytes without NUL.
auto token(std::string_view text) noexcept -> bool;
// An engine identity (texture, material, asset path or builtin: token): 1..kLbMaxIdentityBytes bytes without NUL.
auto identity(std::string_view text) noexcept -> bool;
// A tag: 1..kLbMaxTagBytes bytes without NUL.
auto tag(std::string_view text) noexcept -> bool;
// What both blocks of a scope have (LbDrawBlockReader.h).
using draw::detail::BlockReader;
using draw::detail::within;
using draw::detail::whole;
using draw::detail::isId;
using draw::detail::optionalId;
using draw::detail::path;
using draw::detail::target;
using draw::detail::bounds;
using draw::detail::resources;

inline auto generatedOutput(blocks::GpuFluidOutput output) noexcept -> GeneratedOutput { return static_cast<GeneratedOutput>(static_cast<std::uint32_t>(output) + 1u); }

// The packet's operator names to table's numbers (LbGpuPayloadOperators.cpp).
auto resolveOperators(Reader& reader, const PacketNames& names, const std::string& where,
    std::vector<std::uint8_t>& packet, const OperatorTable& table, std::vector<NodePackUse>* packs = nullptr) -> bool;
// Against engineOperatorTable(). packs receives the project's packs that it does not have yet.
auto resolveOperators(Reader& reader, const PacketNames& names, const std::string& where, std::vector<std::uint8_t>& packet,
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

// A Render-stage packet with its outputs, for a renderer kind, or the Ribbon layout when ribbon is set.
// customWords: the CustomData words per particle the packet may read as named attributes (a CPU sprite's customStride,
// #151 2b, the named attributes of a GPU program, or a ribbon's point values, #225); the packet header must declare the same count. 0: only
// the fixed attributes.
struct GraphOutput final { std::string_view id; std::uint32_t offset = 0, width = 0; };
struct GraphSource final {
    std::vector<std::uint8_t> packet;
    std::uint32_t stride = 0;
    std::vector<GraphOutput> outputs;
    PacketNames names;
};
// #294: the operator names of a packet, as its record has them.
template <typename Operators, typename Packs>
auto packetNames(const BlockReader& in, blocks::Rows<Operators> operators, blocks::Rows<Packs> packs) -> PacketNames
{
    auto names = PacketNames{};
    names.operators.reserve(operators.count);
    for (const auto& record : in.rows(operators)) names.operators.push_back({record.op, in.text(record.name)});
    names.packs.reserve(packs.count);
    for (const auto& record : in.rows(packs))
        names.packs.push_back({in.text(record.id), in.text(record.table), in.text(record.version), in.text(record.source)});
    return names;
}

// The Render Graph of a record of either block.
template <typename Record>
auto graphSource(const BlockReader& in, const Record& record) -> GraphSource
{
    auto graph = GraphSource{in.bytes(record.packet), record.stride, {}, packetNames(in, record.operators, record.operatorPacks)};
    for (const auto& output : in.rows(record.outputs)) graph.outputs.push_back({in.text(output.id), output.offset, output.width});
    return graph;
}

auto renderProgram(Reader& reader, GraphSource graph, const std::string& where, RendererKind kind, bool ribbon,
    RenderProgram& out, std::uint32_t customWords = 0) -> bool;
// A Custom Topology rule graph ("custom" of a topology draw).
auto customTopology(const BlockReader& in, const blocks::GpuCustomTopologyRecord& record, const std::string& where, CustomTopology& out) -> bool;

// One GPU program, without the render configuration bindings.
auto program(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, Program& out) -> bool;
auto topologyDraws(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, std::uint32_t capacity,
    std::uint32_t customStride, std::vector<TopologyDraw>& out) -> bool;
auto fieldSource(const BlockReader& in, blocks::Rows<blocks::GpuFieldSourceRecord> row, const std::string& where, std::optional<FieldSource>& out)
    -> bool;
auto particleFields(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, std::uint32_t customStride,
    std::vector<ParticleField>& out) -> bool;
auto pointSetPublishes(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, std::uint32_t capacity,
    const std::vector<TopologyDraw>& draws, std::vector<PointSetPublish>& out) -> bool;
// #175: both packets record events (header word 14 = 1) exactly when an Event Points entry publishes this system.
auto recordsEvents(Reader& reader, const std::string& where, const Program& program) -> bool;
auto eventSpawn(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, Program& program) -> bool;
// A fluid (settings, renderer, pushing Field lowering, coarse grid, Field source).
auto fluid2D(const BlockReader& in, const blocks::GpuFluid2DRecord& record, const std::string& where, Fluid2D& out) -> bool;
auto fluid3D(const BlockReader& in, const blocks::GpuFluid3DRecord& record, const std::string& where, Fluid3D& out) -> bool;

} // namespace liberafx::gpu_payload::detail
