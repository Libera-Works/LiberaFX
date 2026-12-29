#pragma once

// Internal to the GPU payload reader (liberafx/engine/Gpu/LbGpuPayload.h): LbGpuPayload.cpp (scope, render configuration
// bindings, generated draw bindings, Local Field), LbGpuPayloadProgram.cpp (programs, resources, renderers),
// LbGpuPayloadPacket.cpp (LGPK validation), LbGpuPayloadOperators.cpp (operator names, #294), LbGpuPayloadTopology.cpp (topology draws, Field sources, Particle
// Fields), LbGpuPayloadFluid.cpp (Fluid 2D / 3D) and LbGpuPayloadCodec.cpp (SHA-256, Base64, ids, and the records that every draw has).

#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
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
// A block (LFGE) that was checked, and where the first failure goes.
struct BlockReader final {
    Reader& reader;
    const blocks::Block& block;

    auto fail(std::string where, std::string what, Result result = Result::InvalidBinary) const -> bool
    {
        return reader.fail(std::move(where), std::move(what), result);
    }
    auto text(blocks::Name name) const noexcept -> std::string_view { return block.text(name); }
    auto string(blocks::Name name) const -> std::string { return std::string(block.text(name)); }
    template <typename Record>
    auto rows(blocks::Rows<Record> rows) const noexcept -> blocks::Span<Record> { return block.rows(rows); }
    template <typename Record>
    auto row(blocks::Rows<Record> rows) const noexcept -> const Record* { return block.row(rows); }
};

template <typename Number>
auto within(Number value, Number low, Number high) noexcept -> bool { return value >= low && value <= high; }
// The number of a record as today's structures have it; false when it is outside the range.
inline auto whole(std::uint32_t value, std::uint32_t low, std::uint32_t high, std::uint32_t& out) noexcept -> bool
{
    out = value;
    return within(value, low, high);
}
auto isId(const Id& id) noexcept -> bool;
// A canonical node id as text: 36 characters (8-4-4-4-12 hex digits), not all zero.
auto nodeId(std::string_view text, Id& out) noexcept -> bool;
inline auto optionalId(const Id& id) -> std::optional<Id> { return isId(id) ? std::optional<Id>(id) : std::nullopt; }

auto path(const std::string& base, const char* member) -> std::string;
auto path(const std::string& base, std::size_t index) -> std::string;

inline auto generatedOutput(blocks::GpuFluidOutput output) noexcept -> GeneratedOutput { return static_cast<GeneratedOutput>(static_cast<std::uint32_t>(output) + 1u); }

// The Target of a draw (none: the framebuffer), by the rules of the draw description.
auto target(const BlockReader& in, blocks::Rows<blocks::GpuTargetRecord> row, const std::string& where, draw::Target& out) -> bool;
auto bounds(const BlockReader& in, blocks::Rows<blocks::GpuBoundsRecord> row, const std::string& where, std::optional<draw::Bounds>& out) -> bool;
// The materials, textures and inputs of a draw or a model.
auto resources(const BlockReader& in, blocks::Rows<blocks::GpuMaterialRecord> materialRows, blocks::Rows<blocks::GpuTextureRecord> textureRows,
    blocks::Rows<blocks::GpuInputRecord> inputRows, const std::string& where, std::vector<draw::MaterialSlot>& materials,
    std::vector<draw::Texture>& textures, std::vector<draw::Input>& inputs) -> bool;

// #294: the operator names of a packet, as its record has them.
auto packetNames(const BlockReader& in, blocks::Rows<blocks::GpuOperatorRecord> operators, blocks::Rows<blocks::GpuOperatorPackRecord> packs) -> PacketNames;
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
auto graphSource(const BlockReader& in, const blocks::GpuRenderGraphRecord& record) -> GraphSource;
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
