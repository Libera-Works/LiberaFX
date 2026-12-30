// The list of a project's globals as a game loads it (#589): the block LFGI, made from the JSON of project.lfxsettings. Only the tools of an
// engine and the converter call it; a game reads the block (GlobalGameIo::loadList).
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Package/LbJson.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace liberafx {
namespace global_list_convert_detail {

using EntryRecord = blocks::GlobalListEntryRecord;

constexpr std::string_view kLbKinds[]{"inputProperty", "inputSignal", "outputSignal"};
constexpr std::string_view kLbTypes[]{"Float", "Vector2", "Vector3", "Vector4", "Color", "Matrix", "Bool", "WorldPosition"};

template <std::size_t Count>
auto indexOf(const std::string_view (&names)[Count], std::string_view name) noexcept -> std::size_t // Count: none
{
    return static_cast<std::size_t>(std::find(names, names + Count, name) - names);
}

// "00112233-4455-6677-8899-aabbccddeeff" (the dashes may be missing) as the bytes in that order.
auto parseId(std::string_view text, GlobalId& out) noexcept -> bool
{
    auto digits = std::size_t{};
    out = {};
    for (const auto letter : text)
    {
        if (letter == '-') continue;
        const auto low = letter >= 'A' && letter <= 'F' ? static_cast<char>(letter + 32) : letter;
        const auto value = low >= '0' && low <= '9' ? low - '0' : low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1;
        if (value < 0 || digits >= 32) return false;
        out[digits / 2] = static_cast<std::uint8_t>(out[digits / 2] << 4 | value);
        ++digits;
    }
    return digits == 32 && out != GlobalId{};
}

auto number(const json::Value& value, double& out) noexcept -> bool
{
    out = value.number();
    return value.isNumber() && std::isfinite(out) && std::isfinite(static_cast<float>(out));
}

auto initial(const json::Value& value, std::uint8_t type, std::array<double, 16>& out) noexcept -> bool
{
    const auto width = std::size_t{globalTypeWidth(type)};
    if (value.isNull())
    {
        if (width == 16)
            for (auto axis = std::size_t{}; axis < 4; ++axis) out[axis * 5] = 1;
        return true;
    }
    if (type == kLbGlobalTypeBool)
    {
        out[0] = value.boolean() ? 1 : 0;
        return value.isBool();
    }
    if (width == 1) return number(value, out[0]);
    if (!value.isArray() || value.size() != width) return false;
    for (auto lane = std::size_t{}; lane < width; ++lane)
        if (!number(value.at(lane), out[lane])) return false;
    return true;
}

// What is wrong with an entry, or nothing. Its name is not written here.
auto read(const json::Value& entry, EntryRecord& out) noexcept -> const char*
{
    if (!entry.isObject()) return "is no object";
    if (!parseId(entry["id"].string(), out.id)) return "has no valid id";
    const auto name = entry["name"].string();
    if (name.empty() || name.size() > blocks::kLbGlobalListEntryFields[2].limit || name.find('\0') != std::string_view::npos) return "has no valid name";
    const auto kind = indexOf(kLbKinds, entry["kind"].string());
    if (kind == std::size(kLbKinds)) return "is neither an Input Property nor a Signal";
    out.kind = static_cast<blocks::GlobalListKind>(kind);
    const auto property = out.kind == blocks::GlobalListKind::InputProperty;
    if (entry["type"].isNull()) return property ? "has no type" : nullptr;
    const auto type = indexOf(kLbTypes, entry["type"].string());
    if (type == std::size(kLbTypes)) return "has an unknown type";
    out.type = static_cast<blocks::GlobalListType>(type + 1);
    return !property || initial(entry["initial"], static_cast<std::uint8_t>(type), out.initial) ? nullptr : "has an initial value that does not fit its type";
}

void append(std::vector<std::uint8_t>& out, const void* bytes, std::size_t size)
{
    const auto* from = static_cast<const std::uint8_t*>(bytes);
    out.insert(out.end(), from, from + size);
}

auto write(const std::vector<EntryRecord>& records, const std::string& names) -> std::vector<std::uint8_t>
{
    using blocks::BlockHeader;
    using blocks::TableEntry;
    const auto next = [](std::size_t offset) { return (offset + blocks::kLbBlockAlignment - 1) / blocks::kLbBlockAlignment * blocks::kLbBlockAlignment; };
    auto root = blocks::GlobalListRecord{};
    root.globals.count = static_cast<std::uint32_t>(records.size());
    const auto tables = records.empty() ? 1u : 2u;
    const auto rootAt = next(sizeof(BlockHeader) + tables * sizeof(TableEntry)), entriesAt = next(rootAt + sizeof root);
    const auto recordBytes = records.size() * sizeof(EntryRecord);
    const auto namesAt = records.empty() ? rootAt + sizeof root : entriesAt + recordBytes;
    const auto header = BlockHeader{blocks::kLbGlobalBlock.magic, blocks::kLbGlobalBlock.version, static_cast<std::uint32_t>(namesAt + names.size()), tables,
        static_cast<std::uint32_t>(namesAt), static_cast<std::uint32_t>(names.size()), {}};
    const auto first = TableEntry{0, sizeof root, 1, static_cast<std::uint32_t>(rootAt)};
    const auto second = TableEntry{1, sizeof(EntryRecord), root.globals.count, static_cast<std::uint32_t>(entriesAt)};
    auto out = std::vector<std::uint8_t>{};
    append(out, &header, sizeof header);
    append(out, &first, sizeof first);
    if (tables == 2) append(out, &second, sizeof second);
    out.resize(rootAt);
    append(out, &root, sizeof root);
    if (tables == 2) out.resize(entriesAt);
    append(out, records.data(), recordBytes);
    append(out, names.data(), names.size());
    return out;
}

} // namespace global_list_convert_detail
using namespace global_list_convert_detail;

auto convertGlobalList(std::string_view json, std::vector<std::uint8_t>& out, std::string& error) -> bool
{
    out.clear();
    error.clear();
    const auto fail = [&](std::string text) { error = std::move(text); return false; };
    auto document = json::Value{};
    if (!json::parse(json, document) || !document.isObject()) return fail("The project settings are not valid JSON. Save them in the editor again.");
    const auto& list = document["globalGameIo"];
    if (!list.isNull() && !list.isArray()) return fail("\"globalGameIo\" is no list.");
    if (list.size() > kLbMaxGlobals) return fail("A project has at most " + std::to_string(kLbMaxGlobals) + " globals, not " + std::to_string(list.size()) + ".");
    auto records = std::vector<EntryRecord>(list.size());
    auto names = std::string(1, '\0');
    auto known = std::map<std::string, std::uint32_t, std::less<>>{};
    auto ids = std::set<GlobalId>{};
    for (auto index = std::size_t{}; index < records.size(); ++index)
    {
        const auto& entry = list.at(index);
        const auto name = std::string(entry["name"].string());
        const auto* wrong = read(entry, records[index]);
        if (!wrong && !ids.insert(records[index].id).second) wrong = "has the id of another one";
        if (wrong) return fail("Entry " + std::to_string(index + 1) + " of the globals" + (name.empty() ? "" : ", '" + name + "',") + " " + wrong + ".");
        const auto [place, added] = known.try_emplace(name, static_cast<std::uint32_t>(names.size()));
        if (added) names.append(name).push_back('\0');
        records[index].name = {place->second};
    }
    out = write(records, names);
    // The rules for the bytes stand in one place, the check of the reader.
    if (blocks::Block{}.open(blocks::kLbGlobalBlock, out.data(), out.size(), error) == blocks::BlockFault::None) return true;
    out.clear();
    return false;
}

} // namespace liberafx
