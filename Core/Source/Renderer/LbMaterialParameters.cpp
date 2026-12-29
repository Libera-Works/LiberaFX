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
    const auto animated = !sprite && item.has("animationOffset"); // #351
    if (list.isNull() && !animated) return true;
    const auto where = path + ".materialParameters";
    if (!list.isNull() && (!list.isArray() || list.size() == 0 || list.size() > kLbMaxMaterialParameterBlocks))
        return reader.fail(where, "expected 1 to 36 material parameters");
    auto entries = std::vector<MaterialParameterEntry>{};
    for (auto index = 0u; index < list.size(); ++index)
    {
        const auto& value = list.at(index);
        const auto at = where + "[" + std::to_string(index) + "]";
        auto entry = MaterialParameterEntry{};
        entry.name = std::string(value["name"].string());
        if (!value.isObject() || !reader.whole(value["channel"], 0, kLbLastParameterChannel, entry.channel))
            return reader.fail(at, "a material parameter needs its full name and its channel");
        if (value.has("offset") && !reader.whole(value["offset"], 0, static_cast<std::int64_t>(stride) - 1, entry.offset))
            return reader.fail(at, entry.name + ": the offset is outside the Render Graph's output row");
        const auto& defaults = value["default"];
        if (!defaults.isArray() || defaults.size() != 4) return reader.fail(at, entry.name + ": needs four default values");
        for (auto lane = 0u; lane < 4; ++lane)
        {
            auto number = 0.0;
            if (!reader.finite(defaults.at(lane), number)) return reader.fail(at, entry.name + ": the default must be finite");
            entry.value[lane] = static_cast<float>(number);
        }
        entries.push_back(std::move(entry));
    }
    auto place = std::int64_t{-1};
    if (animated && !reader.whole(item["animationOffset"], 0, static_cast<std::int64_t>(stride) - 1, place))
        return reader.fail(path + ".animationOffset", "outside the Render Graph's output row");
    return materialParameters(reader, std::move(entries), place, path, sprite, stride, out);
}

auto detail::materialParameters(Reader& reader, std::vector<MaterialParameterEntry> entries, std::int64_t animationOffset, const std::string& path,
    bool sprite, std::uint32_t stride, MaterialParameters& out) -> bool
{
    out = {};
    const auto where = path + ".materialParameters";
    if (entries.size() > kLbMaxMaterialParameterBlocks) return reader.fail(where, "expected 1 to 36 material parameters");
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        const auto at = where + "[" + std::to_string(index) + "]";
        if (entry.name.empty() || entry.name.size() > 256) return reader.fail(at, "a material parameter needs its full name");
        // A sprite's channels up to 19 are its own system channels.
        const auto port = entry.channel == kLbWorldOffsetChannel || entry.channel == kLbWorldDirectionChannel;
        if (entry.channel < kLbFirstModelParameterChannel || entry.channel > kLbLastParameterChannel || entry.channel % 4 != 0 ||
            (sprite && !port && entry.channel < kLbFirstSpriteParameterChannel))
            return reader.fail(at, entry.name + ": the channel is not one a material parameter may use");
        if (entry.offset < -1 || entry.offset > static_cast<std::int64_t>(stride) - (port ? 3 : 4))
            return reader.fail(at, entry.name + ": the offset is outside the Render Graph's output row");
        if (std::any_of(entry.value.begin(), entry.value.end(), [](float value) { return !std::isfinite(value); }))
            return reader.fail(at, entry.name + ": the default must be finite");
        for (auto before = std::size_t{}; before < index; ++before)
            if (entries[before].channel == entry.channel || entries[before].name == entry.name) return reader.fail(at, entry.name + ": listed twice");
    }
    if (animationOffset >= 0) // #351
    {
        if (animationOffset >= static_cast<std::int64_t>(stride)) return reader.fail(path + ".animationOffset", "outside the Render Graph's output row");
        auto entry = MaterialParameterEntry{kLbVertexAnimationChannel, animationOffset, {}, {}};
        for (const auto& other : entries)
            if (other.channel == entry.channel) return reader.fail(where, other.name + ": the channel is the Vertex Animation's");
        entries.push_back(std::move(entry));
    }
    if (entries.empty()) return true;
    const auto [low, high] = std::minmax_element(entries.begin(), entries.end(),
        [](const MaterialParameterEntry& a, const MaterialParameterEntry& b) { return a.channel < b.channel; });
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

auto MaterialParameters::port(std::int64_t channel) const noexcept -> std::int32_t
{
    const auto index = (channel - static_cast<std::int64_t>(firstChannel)) / 4;
    // A block without an offset only fills the gap between two others.
    return channel >= firstChannel && index < static_cast<std::int64_t>(blocks.size()) && blocks[static_cast<std::size_t>(index)].offset >= 0
        ? static_cast<std::int32_t>(index) : -1;
}

auto MaterialParameters::animation() const noexcept -> std::int32_t
{
    // A parameter of the project may lie on the same channel; it has a name.
    const auto block = port(kLbVertexAnimationChannel);
    return block >= 0 && names[static_cast<std::size_t>(block)].empty() ? block : -1;
}

// The one place that knows which channels are world ports.
static auto useOf(std::int64_t channel, std::int32_t offset, bool animation) noexcept -> MaterialParameterUse
{
    if (offset < 0) return MaterialParameterUse::Value;
    if (animation) return MaterialParameterUse::Animation;
    return channel == kLbWorldOffsetChannel ? MaterialParameterUse::WorldOffset
        : channel == kLbWorldDirectionChannel ? MaterialParameterUse::WorldDirection : MaterialParameterUse::Value;
}

auto MaterialParameters::use(std::size_t block) const noexcept -> MaterialParameterUse
{
    return useOf(firstChannel + static_cast<std::int64_t>(block) * 4, blocks[block].offset, static_cast<std::int64_t>(block) == animation());
}

auto materialParameterConstants(const MaterialParameterPass& pass, MaterialParameterConstants& out) noexcept -> bool
{
    const auto color = pass.colorOffset >= 0 ? 1u : 0u;
    if ((pass.blockCount != 0 && !pass.blocks) || pass.blockCount > kLbMaxMaterialParameterBlocks - color || pass.blockCount + color == 0)
        return false;
    auto made = MaterialParameterConstants{};
    made.capacity = pass.capacity;
    made.outputStride = pass.outputStride;
    made.blocks = pass.blockCount + color;
    made.info[0] = pass.parts;
    made.info[1] = pass.partMajor ? 1u : 0u;
    made.info[2] = pass.ordered ? 1u : 0u;
    if (color != 0)
    {
        made.offsets[0] = static_cast<std::uint32_t>(pass.colorOffset);
        std::fill_n(made.values[0], 4, 1.0f);
    }
    for (auto index = 0u; index < pass.blockCount; ++index)
    {
        const auto& block = pass.blocks[index];
        auto& offset = made.offsets[index + color];
        auto* values = made.values[index + color];
        offset = static_cast<std::uint32_t>(std::max(block.offset, -1));
        std::copy_n(block.value, 4, values);
        const auto use = useOf(pass.firstChannel + std::int64_t{index} * 4, block.offset, static_cast<std::int64_t>(index) == pass.animation);
        if (use == MaterialParameterUse::Animation) offset |= kLbVertexAnimationBit;
        else if (use != MaterialParameterUse::Value)
        {
            if (!pass.effectToHost) return false;
            offset |= kLbWorldPortBit;
            EffectToHost::code(pass.effectToHost, pass.effectToHostStride, use == MaterialParameterUse::WorldOffset, values);
        }
    }
    out = made;
    return true;
}

auto MaterialParameters::reach(const double* rows, std::size_t stride, std::size_t count) const noexcept -> double
{
    const auto block = port(kLbWorldOffsetChannel);
    auto longest = 0.0;
    if (block < 0) return longest;
    rows += blocks[static_cast<std::size_t>(block)].offset;
    for (auto index = std::size_t{}; index < count; ++index, rows += stride)
    {
        const auto length = rows[0] * rows[0] + rows[1] * rows[1] + rows[2] * rows[2];
        if (std::isfinite(length)) longest = std::max(longest, length);
    }
    return std::sqrt(longest);
}

template <typename Row>
static void writeBlocks(const MaterialParameters& parameters, const Row* row, float* destination, const EffectToHost& host) noexcept
{
    const auto offset = parameters.port(kLbWorldOffsetChannel), direction = parameters.port(kLbWorldDirectionChannel);
    const auto animation = parameters.animation();
    for (auto index = std::int32_t{}; index < static_cast<std::int32_t>(parameters.blocks.size()); ++index, destination += 4)
    {
        const auto& block = parameters.blocks[static_cast<std::size_t>(index)];
        const auto port = index == offset || index == direction;
        if (index == animation)
        {
            std::fill_n(destination, 4, 0.0f);
            const auto place = static_cast<float>(row[block.offset]);
            if (std::isfinite(place)) destination[kLbVertexAnimationLane] = place;
            continue;
        }
        for (auto lane = 0; lane < 4; ++lane)
        {
            const auto value = block.offset < 0 || (port && lane == 3) ? block.value[lane] : static_cast<float>(row[block.offset + lane]);
            destination[lane] = std::isfinite(value) ? value : block.value[lane];
        }
        if (port) host.turn(destination, index == offset);
    }
}

void MaterialParameters::write(const double* row, float* destination, const EffectToHost& host) const noexcept
{
    writeBlocks(*this, row, destination, host);
}

void MaterialParameters::write(const float* row, float* destination, const EffectToHost& host) const noexcept
{
    writeBlocks(*this, row, destination, host);
}

} // namespace liberafx::draw
