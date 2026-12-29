#pragma once

// Internal to the draw description reader (LbDrawDescription.cpp, LbDrawDescriptionRibbon.cpp,
// LbDrawDescriptionProcedural.cpp, LbDrawDescriptionProject.cpp).

#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Package/LbJson.h"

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

    auto id(const json::Value& value, Id& out) const noexcept -> bool;
    auto finite(const json::Value& value, double& out) const noexcept -> bool;
    auto whole(const json::Value& value, std::int64_t low, std::int64_t high, std::int64_t& out) const noexcept -> bool;
    auto decodeBase64(std::string_view text, std::vector<std::uint8_t>& out) const -> bool;

    auto rows(const json::Value& value, std::string_view where, std::optional<std::array<Id, 4>>& out) -> bool;
    auto optionalId(const json::Value& value, std::string_view where, std::optional<Id>& out) -> bool;
    auto target(const json::Value& value, std::string_view where, Target& out) -> bool;
    auto bounds(const json::Value& value, std::string_view where, Bounds fallback, Bounds& out) -> bool;
    auto input(const json::Value& value, std::string_view where, Input& out) -> bool;
    auto resources(const json::Value& item, std::string_view where, std::vector<MaterialSlot>& materials,
        std::vector<Texture>& textures, std::vector<Input>& inputs) -> bool;
    auto renderGraph(const json::Value& value, std::string_view where, Kind kind, Draw& draw) -> bool;
    auto metaball(const json::Value& item, std::string_view where, Metaball& out) -> bool;
};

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
// #300 "materialParameters" of a CPU or GPU sprite or model (LbMaterialParameters.cpp); absent = none.
auto materialParameters(Reader& reader, const json::Value& item, const std::string& path, bool sprite, std::uint32_t stride,
    MaterialParameters& out) -> bool;

// #300 Draw::unmerged: the wired engine parameters that make each effect keep its own material; empty = shared.
auto unmergedReason(const Draw& draw) -> std::string;

// "materialCustomSlots" of a CPU sprite or ribbon: the Custom slot of each custom lane its linked material reads; absent =
// the lanes are the slots.
auto materialCustomSlots(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool;

// A Ribbon renderer entry of cpuParticles[] (LbDrawDescriptionRibbon.cpp).
auto ribbon(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool;
// #302 what only a project's renderer entry has, after the common part (LbDrawDescriptionProject.cpp).
auto projectFields(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool;
// #285 "viewDependent" of a CPU or GPU draw (absent = 0). Null, or why it is refused: a bit that does not fit the draw
// (Sort without a View Depth / Distance sort, RibbonFacing on anything but a ribbon) means the package was compiled
// before the bits were renumbered, which would otherwise load and be evaluated for the wrong reason.
auto viewDependenceProblem(std::uint32_t bits, bool ribbon, bool sorts) noexcept -> const char*;
auto viewDependenceBits(const json::Value& item, bool ribbon, std::uint32_t& out) -> const char*;
auto viewDependence(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool;

// The configuration's proceduralResources (LbDrawDescriptionProcedural.cpp): out.procedural and proceduralBytes.
auto procedural(Reader& reader, const json::Value& root, RenderDescription& out) -> bool;

} // namespace liberafx::draw::detail
