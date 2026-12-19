// #300 the material parameters a Sprite or Model draw gives every instance (docs/design/shared-materials.md, section 4).
#include "LbDrawDescriptionDetail.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace liberafx::draw {

// materialParameters of a draw or a GPU renderer: passed parameters with their place in the output row, and the defaults of
// the project's other ones below the highest channel. A block without an entry reads zeros.
auto detail::materialParameters(Reader& reader, const json::Value& item, const std::string& path, bool sprite, std::uint32_t stride,
    MaterialParameters& out) -> bool
{
    out = {};
    const auto& list = item["materialParameters"];
    if (list.isNull()) return true;
    const auto where = path + ".materialParameters";
    if (!list.isArray() || list.size() == 0 || list.size() > kLbMaxMaterialParameterBlocks)
        return reader.fail(where, "expected 1 to 36 material parameters");
    struct Entry { std::int64_t channel = 0, offset = -1; std::array<float, 4> value{}; std::string name; };
    auto entries = std::vector<Entry>{};
    for (auto index = 0u; index < list.size(); ++index)
    {
        const auto& value = list.at(index);
        const auto at = where + "[" + std::to_string(index) + "]";
        auto entry = Entry{};
        entry.name = std::string(value["name"].string());
        if (!value.isObject() || entry.name.empty() || entry.name.size() > 256) return reader.fail(at, "a material parameter needs its full name");
        // A sprite's channels up to 19 are its own system channels.
        if (!reader.whole(value["channel"], sprite ? kLbFirstSpriteParameterChannel : kLbFirstModelParameterChannel, kLbLastParameterChannel, entry.channel) ||
            entry.channel % 4 != 0)
            return reader.fail(at, entry.name + ": the channel is not one a material parameter may use");
        if (value.has("offset") && !reader.whole(value["offset"], 0, static_cast<std::int64_t>(stride) - 4, entry.offset))
            return reader.fail(at, entry.name + ": the offset is outside the Render Graph's output row");
        const auto& defaults = value["default"];
        if (!defaults.isArray() || defaults.size() != 4) return reader.fail(at, entry.name + ": needs four default values");
        for (auto lane = 0u; lane < 4; ++lane)
        {
            auto number = 0.0;
            if (!reader.finite(defaults.at(lane), number)) return reader.fail(at, entry.name + ": the default must be finite");
            entry.value[lane] = static_cast<float>(number);
            if (!std::isfinite(entry.value[lane])) return reader.fail(at, entry.name + ": the default must be finite");
        }
        for (const auto& other : entries)
            if (other.channel == entry.channel || other.name == entry.name) return reader.fail(at, entry.name + ": listed twice");
        entries.push_back(std::move(entry));
    }
    const auto [low, high] = std::minmax_element(entries.begin(), entries.end(),
        [](const Entry& a, const Entry& b) { return a.channel < b.channel; });
    out.firstChannel = static_cast<std::uint32_t>(low->channel);
    out.blocks.resize(static_cast<std::size_t>((high->channel - low->channel) / 4 + 1));
    out.names.resize(out.blocks.size());
    for (auto& entry : entries)
    {
        const auto index = static_cast<std::size_t>((entry.channel - out.firstChannel) / 4);
        out.blocks[index].offset = static_cast<std::int32_t>(entry.offset);
        std::copy(entry.value.begin(), entry.value.end(), out.blocks[index].value);
        out.names[index] = std::move(entry.name);
    }
    return true;
}

void MaterialParameters::write(const double* row, float* destination) const noexcept
{
    for (const auto& block : blocks)
        for (auto lane = 0; lane < 4; ++lane)
        {
            const auto value = block.offset < 0 ? block.value[lane] : static_cast<float>(row[block.offset + lane]);
            *destination++ = std::isfinite(value) ? value : block.value[lane];
        }
}

void MaterialParameters::write(const float* row, float* destination) const noexcept
{
    for (const auto& block : blocks)
        for (auto lane = 0; lane < 4; ++lane)
        {
            const auto value = block.offset < 0 ? block.value[lane] : row[block.offset + lane];
            *destination++ = std::isfinite(value) ? value : block.value[lane];
        }
}

} // namespace liberafx::draw
