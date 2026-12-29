#pragma once

// Internal to the draw description reader (LbDrawDescription.cpp, LbDrawDescriptionRibbon.cpp,
// LbDrawDescriptionProcedural.cpp, LbDrawDescriptionProject.cpp).

#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx::draw::detail {

struct Reader final {
    DescribeError error;
    std::vector<std::int32_t> sortGroups;
    std::size_t levelEntries = 0; // drawLevels entries a target may name
    std::uint32_t featureLevel = levels::kLbNoFeatureLevel; // #391 what is off at it is left out

    // Records the first failure; always returns false.
    auto fail(std::string where, std::string what, Result result = Result::InvalidBinary) -> bool;

    // The Render Graph of draw.renderGraphBytes, with the outputs that a draw of this kind needs.
    auto renderGraph(std::string_view where, Kind kind, Draw& draw) -> bool;
};

// A block (LFDR or LFGE) that was checked, and where the first failure goes. What both have in common is read in LbDrawBlockReader.h.
struct BlockReader final {
    Reader& reader;
    const blocks::Block& block;

    auto fail(std::string where, std::string what, Result result = Result::InvalidBinary) const -> bool
    {
        return reader.fail(std::move(where), std::move(what), result);
    }
    auto text(blocks::Name name) const noexcept -> std::string_view { return block.text(name); }
    auto string(blocks::Name name) const -> std::string { return std::string(block.text(name)); }
    auto bytes(blocks::Data data) const -> std::vector<std::uint8_t>
    {
        const auto span = block.data(data);
        return {span.begin(), span.end()};
    }
    template <typename Record>
    auto rows(blocks::Rows<Record> rows) const noexcept -> blocks::Span<Record> { return block.rows(rows); }
    template <typename Record>
    auto row(blocks::Rows<Record> rows) const noexcept -> const Record* { return block.row(rows); }
};

// The scope of an LFDR block, or null: the error is set. kept is opened unless opened (a block that was checked before) is given;
// block is the one that has the scope.
auto openDraws(Reader& reader, const std::uint8_t* bytes, std::size_t count, const blocks::Block* opened, blocks::Block& kept,
    const blocks::Block*& block) -> const blocks::DrawScopeRecord*;
// The Sort Groups and levels of a scope, for the targets of its draws too.
auto scopeOrder(const BlockReader& in, const blocks::DrawScopeRecord& scope, std::vector<std::int32_t>& sortGroups, levels::DrawLevels& levels) -> bool;

// The nodes of a matrix, or none; not some of them.
auto matrixRows(const BlockReader& in, const std::array<Id, 4>& ids, const std::string& path, std::optional<std::array<Id, 4>>& out) -> bool;

// The CPU Model Renderer's Material pin merge (see Model in LbDrawDescription.h).
void mergeMaterialPin(Model& model, std::vector<MaterialSlot> materials, std::vector<Texture> textures,
    std::vector<Input> inputs);

// #300 one parameter that the draw gives every instance. offset: its place in the output row, or -1 for the default alone.
struct MaterialParameterEntry final {
    std::int64_t channel = 0, offset = -1;
    std::array<float, 4> value{};
    std::string name;
};
// animationOffset (#351): the place of a Vertex Animation, or -1.
auto materialParameters(Reader& reader, std::vector<MaterialParameterEntry> entries, std::int64_t animationOffset, const std::string& path,
    bool sprite, std::uint32_t stride, MaterialParameters& out) -> bool;
// #300 "materialParameters" of a CPU sprite or model (LbMaterialParameters.cpp); absent = none.
auto materialParameters(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, bool sprite, std::uint32_t stride,
    MaterialParameters& out) -> bool;

// #300 Draw::unmerged: the wired engine parameters that make each effect keep its own material; empty = shared.
auto unmergedReason(const Draw& draw) -> std::string;

// "materialCustomSlots" of a CPU sprite or ribbon: the Custom slot of each custom lane its linked material reads; absent =
// the lanes are the slots.
auto materialCustomSlots(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool;

// A Ribbon renderer entry of cpuParticles[] (LbDrawDescriptionRibbon.cpp).
auto ribbon(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool;
// #302 what only a project's renderer entry has, after the common part (LbDrawDescriptionProject.cpp).
auto projectFields(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool;
// #285 "viewDependent" of a CPU or GPU draw (absent = 0). Null, or why it is refused: a bit that does not fit the draw
// (Sort without a View Depth / Distance sort, RibbonFacing on anything but a ribbon) means the package was compiled
// before the bits were renumbered, which would otherwise load and be evaluated for the wrong reason.
auto viewDependenceProblem(std::uint32_t bits, bool ribbon, bool sorts) noexcept -> const char*;
auto viewDependence(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool;

// The configuration's proceduralResources (LbDrawDescriptionProcedural.cpp): out.procedural and proceduralBytes.
auto procedural(const BlockReader& in, const blocks::DrawScopeRecord& scope, RenderDescription& out) -> bool;

} // namespace liberafx::draw::detail
