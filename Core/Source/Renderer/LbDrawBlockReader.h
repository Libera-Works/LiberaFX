#pragma once

// What the blocks LFDR and LFGE have in common (#589): the Target, the bounds and the material resources of a draw. The records of both
// have the same members, so one function reads either.
#include "LbDrawDescriptionDetail.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace liberafx::draw::detail {

template <typename Number>
auto within(Number value, Number low, Number high) noexcept -> bool { return value >= low && value <= high; }
// The number of a record as today's structures have it; false when it is outside the range.
inline auto whole(std::uint32_t value, std::uint32_t low, std::uint32_t high, std::uint32_t& out) noexcept -> bool
{
    out = value;
    return within(value, low, high);
}
inline auto isId(const Id& id) noexcept -> bool
{
    return std::any_of(id.begin(), id.end(), [](std::uint8_t byte) { return byte != 0; });
}
inline auto optionalId(const Id& id) -> std::optional<Id> { return isId(id) ? std::optional<Id>(id) : std::nullopt; }
inline auto path(const std::string& base, const char* member) -> std::string { return base.empty() ? std::string(member) : base + "." + member; }
inline auto path(const std::string& base, std::size_t index) -> std::string { return base + "[" + std::to_string(index) + "]"; }

template <typename Record>
auto target(const BlockReader& in, blocks::Rows<Record> row, const std::string& where, Target& out) -> bool
{
    out = {};
    const auto* record = in.row(row);
    if (!record) return true; // no target: the framebuffer, Sort Group 0, order 0
    const auto path = where + ".target";
    const auto& groups = in.reader.sortGroups;
    out.kind = static_cast<TargetKind>(record->kind);
    if (out.kind == TargetKind::RenderTexture)
    {
        out.slot = in.string(record->slot);
        if (out.slot.empty()) return in.fail(path, "a renderTexture target names its slot");
        out.blend = static_cast<SlotBlend>(record->blend);
    }
    else
    {
        if (!within(record->group, -1, 15)) return in.fail(path, "group must be 0..15");
        out.group = static_cast<std::uint32_t>(std::max(record->group, 0));
        if (out.group > 0 && out.group >= groups.size()) return in.fail(path, "group names a missing Sort Group");
        out.globalOrder = out.group < groups.size() ? groups[out.group] : 0;
    }
    if (!whole(record->order, 0, kLbMaxOrder, out.order)) return in.fail(path, "order must be 0..2^20");
    if (record->levels != levels::kLbNoLevels && (record->levels < 0 || static_cast<std::size_t>(record->levels) >= in.reader.levelEntries))
        return in.fail(path, "levels names a missing drawLevels entry");
    out.levels = record->levels;
    return true;
}

template <typename Record>
auto bounds(const BlockReader& in, blocks::Rows<Record> row, const std::string& where, std::optional<Bounds>& out) -> bool
{
    out.reset();
    const auto* record = in.row(row);
    if (!record) return true;
    const auto path = where + ".bounds";
    if (!within(record->padding, 0.0, kLbMaxBoundsPadding)) return in.fail(path, "padding must be 0..1e6");
    for (auto lane = 0u; lane < 3u; ++lane)
    {
        if (std::fabs(record->center[lane]) > kLbMaxBoundsLane) return in.fail(path, "center must be 3 numbers within ±1e7");
        if (!within(record->extent[lane], 0.0, kLbMaxBoundsLane)) return in.fail(path, "extent must be 3 numbers in 0..1e7");
    }
    out = Bounds{static_cast<BoundsMode>(record->mode), record->padding, record->center, record->extent};
    return true;
}

template <typename Record>
auto input(const BlockReader& in, const Record& record, const std::string& path, Input& out) -> bool
{
    out.id = in.string(record.id);
    if (out.id.empty() || !whole(record.width, 1, 4, out.width)) return in.fail(path, "an input needs an id and width 1..4");
    if (record.sourceComponent > 3 || record.sourceComponent + out.width > 4) return in.fail(path, "sourceComponent + width must be at most 4");
    out.sourceComponent = record.sourceComponent;
    out.source = optionalId(record.sourceNodeId);
    std::copy_n(record.defaults.begin(), out.width, out.defaults.begin());
    const auto* parameter = in.row(record.materialParameter);
    if (!parameter) return true;
    auto result = MaterialParameter{in.string(parameter->name),
        parameter->kind == blocks::GpuParameterKind::None ? out.width > 1 : parameter->kind == blocks::GpuParameterKind::Vector,
        parameter->slot, parameter->association, parameter->index};
    if (result.name.empty() || !within(result.slot, 0, 255) || !within(result.association, 0, 2) || !within(result.index, -1, 255))
        return in.fail(path + ".materialParameter", "needs a name, slot 0..255, association 0..2 and index -1..255");
    out.parameter = std::move(result);
    return true;
}

// The materials, textures and inputs of a draw or a model.
template <typename Materials, typename Textures, typename Inputs>
auto resources(const BlockReader& in, blocks::Rows<Materials> materialRows, blocks::Rows<Textures> textureRows, blocks::Rows<Inputs> inputRows,
    const std::string& where, std::vector<MaterialSlot>& materials, std::vector<Texture>& textures, std::vector<Input>& inputs) -> bool
{
    materials.clear();
    textures.clear();
    inputs.clear();
    for (const auto& record : in.rows(materialRows))
    {
        if (!within(record.slot, 0, 255)) return in.fail(where + ".materials", "each entry needs slot 0..255 and a path");
        materials.push_back({record.slot, in.string(record.path)});
    }
    for (const auto& record : in.rows(textureRows))
    {
        if (in.text(record.name).empty() || !within(record.slot, 0, 255) || !within(record.association, 0, 2) || !within(record.index, -1, 255))
            return in.fail(where + ".textures", "each entry needs a name, slot 0..255, association 0..2 and index -1..255");
        textures.push_back({in.string(record.name), record.slot, in.string(record.path), record.association, record.index});
    }
    const auto list = in.rows(inputRows);
    inputs.resize(list.size());
    for (auto index = std::size_t{}; index < list.size(); ++index)
        if (!input(in, list[index], path(where + ".inputs", index), inputs[index])) return false;
    return true;
}

} // namespace liberafx::draw::detail
