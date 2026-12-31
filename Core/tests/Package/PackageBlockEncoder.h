#pragma once

// A second writer of the package's blocks, for tests alone: it makes a block of the JSON that Converter/Gpu/PackageBlock.cs takes, by the
// definition itself (Editor/Assets/Package/Blocks.json, read when a test runs) and the generated places. Unknown keys are passed over, so a
// test can leave its text as it is.
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Package/LbJson.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::blocks::test {

using Bytes = std::vector<std::uint8_t>;

inline auto definition() -> const json::Value&
{
    static const auto value = [] {
        auto file = std::ifstream(LIBERAFX_BLOCKS_DEFINITION, std::ios::binary);
        const auto text = std::string(std::istreambuf_iterator<char>(file), {});
        auto out = json::Value{};
        if (!json::parse(text, out)) throw std::runtime_error("cannot read " LIBERAFX_BLOCKS_DEFINITION);
        return out;
    }();
    return value;
}

inline auto decode64(std::string_view text, Bytes& out) -> bool
{
    if (text.size() % 4 != 0) return false;
    for (auto at = std::size_t{}; at < text.size(); at += 4)
    {
        auto bits = std::uint32_t{};
        auto padding = 0;
        for (auto lane = std::size_t{}; lane < 4; ++lane)
        {
            constexpr auto alphabet = std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
            const auto value = alphabet.find(text[at + lane]);
            if (text[at + lane] == '=' && lane > 1 && at + 4 == text.size()) ++padding;
            else if (value == std::string_view::npos || padding != 0) return false;
            bits = bits << 6 | (padding != 0 ? 0u : static_cast<std::uint32_t>(value));
        }
        for (auto byte = 0; byte < 3 - padding; ++byte) out.push_back(static_cast<std::uint8_t>(bits >> (16 - 8 * byte)));
        if (padding != 0 && (bits & (padding == 1 ? 0xffu : 0xffffu)) != 0) return false;
    }
    return true;
}

class Encoder final {
public:
    explicit Encoder(const BlockInfo& info) : info_(info), records_(info.tableCount), names_(1, '\0')
    {
        for (const auto& block : definition()["blocks"].items())
            if (block["magic"].string() == std::string_view(reinterpret_cast<const char*>(info.magic.data()), 4)) block_ = &block;
        if (!block_ || (*block_)["records"].size() != info.tableCount) fail("the definition", "is not the generated one");
    }

    auto encode(const json::Value& root) -> Bytes
    {
        items_.resize(info_.tableCount);
        items_[0].push_back({&root, {}, "root"});
        for (auto table = std::uint32_t{}; table < info_.tableCount; ++table)
        {
            const auto size = info_.records[table].bytes;
            records_[table].resize(items_[table].size() * size);
            for (auto row = std::size_t{}; row < items_[table].size(); ++row) record(table, row * size, items_[table][row]);
        }
        auto present = std::uint32_t{};
        for (const auto& records : records_) present += records.empty() ? 0u : 1u;
        auto out = Bytes(32 + std::size_t{present} * 16);
        auto entry = std::size_t{32};
        auto places = std::vector<std::size_t>(info_.tableCount);
        for (auto table = std::uint32_t{}; table < info_.tableCount; ++table)
        {
            if (records_[table].empty()) continue;
            align(out);
            places[table] = out.size();
            for (const auto value : {table, info_.records[table].bytes, static_cast<std::uint32_t>(items_[table].size()), static_cast<std::uint32_t>(out.size())})
            {
                std::memcpy(out.data() + entry, &value, 4);
                entry += 4;
            }
            out.insert(out.end(), records_[table].begin(), records_[table].end());
        }
        const auto nameOffset = static_cast<std::uint32_t>(out.size());
        out.insert(out.end(), names_.begin(), names_.end());
        for (const auto& data : data_)
        {
            align(out);
            const auto offset = static_cast<std::uint32_t>(out.size());
            std::memcpy(out.data() + places[data.table] + data.place, &offset, 4);
            out.insert(out.end(), data.bytes.begin(), data.bytes.end());
        }
        const auto header = BlockHeader{info_.magic, info_.version, static_cast<std::uint32_t>(out.size()), present, nameOffset,
            static_cast<std::uint32_t>(names_.size()), {}};
        std::memcpy(out.data(), &header, sizeof header);
        return out;
    }

private:
    struct Item final { const json::Value* value; std::string key, path; };
    struct Data final { std::uint32_t table; std::size_t place; Bytes bytes; };

    [[noreturn]] static void fail(const std::string& path, const std::string& what) { throw std::runtime_error("the writer refuses it: " + path + " " + what); }
    static void align(Bytes& out) { out.resize((out.size() + 15) / 16 * 16); }

    static auto same(const json::Value& a, const json::Value& b) -> bool
    {
        return a.kind() == b.kind() && a.boolean() == b.boolean() && a.number() == b.number() && a.string() == b.string();
    }

    void record(std::uint32_t table, std::size_t at, const Item& item)
    {
        const auto& rules = (*block_)["records"].at(table);
        const auto* value = item.value;
        const auto wrong = [&](const std::string& key, const std::string& what) { fail(item.path + "." + key, what); };
        if (rules.has("inside"))
        {
            const auto& inner = (*value)[rules["inside"].string()];
            if (!inner.isObject()) wrong(std::string(rules["inside"].string()), "is no object");
            if (value->has("nodeId") && (*value)["nodeId"].string() != inner["nodeId"].string()) wrong("nodeId", "invalid program identity");
            value = &inner;
        }
        const auto alone = rules.has("value");
        if (!alone && !value->isObject()) fail(item.path, "is no object");
        for (const auto& [key, expected] : rules["constant"].members())
            if (value->has(key) && !same((*value)[key], expected)) wrong(key, "has an unsupported version or value");
        const auto& info = info_.records[table];
        for (auto index = std::uint32_t{}; index < info.fieldCount; ++index)
        {
            const auto& field = info.fields[index];
            const auto& rule = ruleOf(rules, field.name);
            const auto name = std::string_view(rule["name"].string());
            auto key = json::Value{};
            const auto* found = &(*value)[field.name];
            if (alone && rules["value"].string() == field.name) found = value;
            else if (rules["key"].string() == field.name)
            {
                json::parse("\"" + item.key + "\"", key);
                found = &key;
            }
            if (found->isNull() && rule.has("absent")) found = &rule["absent"];
            const auto path = item.path + "." + std::string(name);
            if (found->isNull())
            {
                if (!field.optional) fail(path, "is missing: expected " + std::string(field.name));
                if (field.type == FieldType::Row || field.type == FieldType::Rows) number(table, at + field.offset, static_cast<std::uint32_t>(items_[field.limit].size()));
                continue;
            }
            write(table, at + field.offset, field, rule, *found, *value, path);
        }
    }

    static auto ruleOf(const json::Value& rules, std::string_view key) -> const json::Value&
    {
        for (const auto& rule : rules["fields"].items())
            if ((rule.has("json") ? rule["json"].string() : rule["name"].string()) == key) return rule;
        fail(std::string(key), "is not in the definition");
    }

    template <typename Number>
    void number(std::uint32_t table, std::size_t place, Number value) { std::memcpy(records_[table].data() + place, &value, sizeof value); }

    static auto real(const json::Value& value, const std::string& path) -> double
    {
        if (!value.isNumber()) fail(path, "is no number");
        return value.number();
    }

    void write(std::uint32_t table, std::size_t place, const FieldInfo& field, const json::Value& rule, const json::Value& value,
        const json::Value& owner, const std::string& path)
    {
        switch (field.type)
        {
        case FieldType::Rows:
        case FieldType::Row:
        {
            auto& rows = items_[field.limit];
            number(table, place, static_cast<std::uint32_t>(rows.size()));
            const auto before = rows.size();
            if (field.type == FieldType::Row) rows.push_back({&value, {}, path});
            else if ((*block_)["records"].at(field.limit).has("key"))
            {
                if (!value.isObject()) fail(path, "is no object");
                for (const auto& [key, item] : value.members()) rows.push_back({&item, key, path});
            }
            else if (std::string_view(info_.records[field.limit].name) == "DrawLevelEntry" && value.isArray() && value.at(0).isArray()) levels(rows, value, owner["offAt"], path);
            else
            {
                if (!value.isArray()) fail(path, "is no list: expected one");
                for (const auto& item : value.items()) rows.push_back({&item, {}, path});
            }
            number(table, place + 4, static_cast<std::uint32_t>(rows.size() - before));
            return;
        }
        case FieldType::Bytes:
        {
            auto bytes = Bytes{};
            if (!value.isString() || !decode64(value.string(), bytes)) fail(path, "is no Base64");
            data(table, place, std::move(bytes));
            return;
        }
        case FieldType::DataF32:
        case FieldType::DataF64:
        {
            auto bytes = Bytes{};
            if (!value.isArray()) fail(path, "is no list");
            for (const auto& item : value.items())
            {
                const auto wide = real(item, path);
                const auto narrow = static_cast<float>(wide);
                const auto* at = field.type == FieldType::DataF64 ? reinterpret_cast<const std::uint8_t*>(&wide) : reinterpret_cast<const std::uint8_t*>(&narrow);
                bytes.insert(bytes.end(), at, at + (field.type == FieldType::DataF64 ? 8 : 4));
            }
            data(table, place, std::move(bytes));
            return;
        }
        default: break;
        }
        const auto size = field.type == FieldType::Id ? 16u : field.type == FieldType::F64 ? 8u : 4u;
        if (field.lanes == 1) return scalar(table, place, field, rule, value, path);
        const auto lanes = rule.has("length") ? static_cast<std::size_t>(owner[rule["length"].string()].number()) : field.lanes;
        if (!value.isArray() || value.size() != lanes || lanes > field.lanes) fail(path, "needs " + std::to_string(lanes) + " values");
        for (auto lane = std::size_t{}; lane < lanes; ++lane) scalar(table, place + lane * size, field, rule, value.at(lane), path);
    }

    // An entry as the compiler has it: true, false or a list of bands for each tier, and offAt beside the entries.
    void levels(std::vector<Item>& rows, const json::Value& entries, const json::Value& offAt, const std::string& path)
    {
        if (!offAt.isNull() && (!offAt.isArray() || offAt.size() != entries.size())) fail(path, "has another number than offAt");
        for (auto index = std::size_t{}; index < entries.size(); ++index)
        {
            const auto& tiers = entries.at(index);
            if (!tiers.isArray() || tiers.size() != 5) fail(path, "has an entry without 5 tiers");
            auto all = 0u;
            std::uint32_t words[10]{};
            for (auto tier = std::size_t{}; tier < 5; ++tier)
            {
                const auto& value = tiers.at(tier);
                if (!value.isBool() && !value.isArray()) fail(path, "has a tier that is no list of bands");
                if (value.boolean()) all |= 1u << tier;
                for (const auto& band : value.items())
                {
                    if (!band.isNumber() || band.number() < 0 || band.number() > 63) fail(path, "names a band past the 64th");
                    const auto bit = static_cast<std::uint32_t>(band.number());
                    words[tier * 2 + bit / 32] |= 1u << bit % 32;
                }
            }
            if (!offAt.isNull() && (!offAt.at(index).isNumber() || offAt.at(index).number() < 0)) fail(path, "has an offAt that is no mask");
            auto text = "{\"all\":" + std::to_string(all) + ",\"offAt\":" + std::to_string(offAt.isNull() ? 0 : offAt.at(index).integer()) + ",\"bands\":[";
            for (const auto& word : words) text += (&word == words ? "" : ",") + std::to_string(word);
            if (!json::parse(text + "]}", made_.emplace_back())) fail(path, "has an entry that is no JSON");
            rows.push_back({&made_.back(), {}, path});
        }
    }

    void data(std::uint32_t table, std::size_t place, Bytes bytes)
    {
        if (bytes.empty()) return;
        number(table, place + 4, static_cast<std::uint32_t>(bytes.size()));
        data_.push_back({table, place, std::move(bytes)});
    }

    void scalar(std::uint32_t table, std::size_t place, const FieldInfo& field, const json::Value& rule, const json::Value& value, const std::string& path)
    {
        const auto whole = [&](double low, double high) {
            const auto out = real(value, path);
            if (out < low || out > high || out != static_cast<double>(static_cast<std::int64_t>(out))) fail(path, "is no whole number in its range");
            return static_cast<std::int64_t>(out);
        };
        switch (field.type)
        {
        case FieldType::U32: number(table, place, static_cast<std::uint32_t>(whole(0, 4294967295.0))); return;
        case FieldType::I32: number(table, place, static_cast<std::int32_t>(whole(-2147483648.0, 2147483647.0))); return;
        case FieldType::F32: number(table, place, static_cast<float>(real(value, path))); return;
        case FieldType::F64: number(table, place, real(value, path)); return;
        case FieldType::Bool:
            if (!value.isBool()) fail(path, "is no boolean");
            number(table, place, value.boolean() ? 1u : 0u);
            return;
        case FieldType::Enum:
        {
            const auto& choices = definition()["enums"][rule["type"].string().substr(5)];
            for (auto index = std::size_t{}; index < choices.size(); ++index)
                if (value.isString() && choices.at(index).string() == value.string()) return number(table, place, static_cast<std::uint32_t>(index));
            fail(path, "is an unknown choice");
        }
        case FieldType::Id:
        {
            auto id = Id{};
            const auto text = value.string();
            auto digits = std::size_t{};
            for (auto index = std::size_t{}; index < text.size(); ++index)
            {
                if (index == 8 || index == 13 || index == 18 || index == 23)
                {
                    if (text[index] != '-') fail(path, "is no node id");
                    continue;
                }
                const auto digit = std::string_view("0123456789abcdef").find(static_cast<char>(text[index] | 0x20));
                if (digit == std::string_view::npos || digits >= 32) fail(path, "is no node id");
                id[digits / 2] = static_cast<std::uint8_t>(id[digits / 2] << 4 | digit);
                ++digits;
            }
            if (digits != 32 || id == Id{}) fail(path, "is no node id");
            number(table, place, id);
            return;
        }
        case FieldType::Name:
        {
            if (!value.isString()) fail(path, "is no text");
            const auto text = std::string(value.string());
            if (text.size() > field.limit || text.find('\0') != std::string::npos) fail(path, "is too long, or has a 0");
            if (text.empty()) return number(table, place, 0u);
            const auto [known, added] = known_.try_emplace(text, static_cast<std::uint32_t>(names_.size()));
            if (added) names_.append(text).push_back('\0');
            number(table, place, known->second);
            return;
        }
        default: fail(path, "has an unknown type");
        }
    }

    const BlockInfo& info_;
    const json::Value* block_ = nullptr;
    std::vector<Bytes> records_;
    std::vector<std::vector<Item>> items_;
    std::vector<Data> data_;
    std::deque<json::Value> made_;
    std::string names_;
    std::map<std::string, std::uint32_t> known_;
};

// The block of a JSON text; throws std::runtime_error when the text cannot be one.
inline auto encode(const BlockInfo& info, const std::string& text) -> Bytes
{
    auto root = json::Value{};
    if (!json::parse(text, root)) throw std::runtime_error("the writer refuses it: not JSON");
    return Encoder(info).encode(root);
}

// The LFDR block of a render configuration.
inline auto drawBlock(const std::string& text) -> Bytes { return encode(kLbDrawBlock, text); }

// The LFGE block of a scope: a list of containers ([{"id":...}]) and the programs, as the compiler has them. No containers: no block.
// In a test's text: the hash of the program as it stands there (docs/design/effect-ir.md, section 4.3).
inline const std::string kLbHashOfProgram = std::string(64, '0');

inline auto contentHash(const json::Value& delivery) -> std::string
{
    auto bytes = Bytes{};
    const auto number = [&](double value) {
        const auto bits = static_cast<std::uint32_t>(static_cast<std::int64_t>(value));
        for (auto shift = 0u; shift < 32u; shift += 8u) bytes.push_back(static_cast<std::uint8_t>(bits >> shift));
    };
    const auto real = [&](double value) {
        const auto narrow = static_cast<float>(value);
        auto bits = std::uint32_t{};
        std::memcpy(&bits, &narrow, sizeof(bits));
        number(bits);
    };
    const auto text = [&](std::string_view value) {
        number(static_cast<double>(value.size()));
        bytes.insert(bytes.end(), value.begin(), value.end());
    };
    const auto& metadata = delivery["metadata"];
    text("LiberaFx.GpuProgram.1");
    number(metadata["capacity"].number());
    number(metadata["particleStride"].number());
    for (const auto* stage : {"Spawn", "Update"})
        for (const auto& kernel : delivery["registerKernels"].items())
        {
            if (kernel["stage"].string() != stage) continue;
            auto packet = Bytes{};
            decode64(kernel["base64"].string(), packet);
            text(kernel["id"].string());
            number(static_cast<double>(packet.size()));
            bytes.insert(bytes.end(), packet.begin(), packet.end());
            number(static_cast<double>(kernel["operators"].size()));
            for (const auto& item : kernel["operators"].items())
            {
                number(item["op"].number());
                text(item["name"].string());
            }
        }
    number(static_cast<double>(metadata["resources"].size()));
    for (const auto& resource : metadata["resources"].items())
    {
        text(resource["id"].string());
        text(resource["kind"].string());
    }
    number(static_cast<double>(metadata["constraints"].size()));
    for (const auto& item : metadata["constraints"].items())
    {
        for (const auto* name : {"iterations", "substeps"}) number(item[name].number());
        for (const auto* name : {"compliance", "bendCompliance", "damping", "breakStretch", "collideRadius", "collideFriction"}) real(item[name].number());
        number(static_cast<double>(item["shapes"].size()));
        for (const auto& shape : item["shapes"].items())
            for (const auto& value : shape.items()) real(value.number());
        for (const auto* name : {"idOffset", "prevOffset", "linkOffset", "restOffset", "invMassOffset", "restScaleOffset", "tensionOffset"}) number(item[name].number());
    }
    return gpu_payload::sha256Hex(bytes.data(), bytes.size());
}

// A block of these programs, each with its own hash where the text has kLbHashOfProgram.
inline auto encodePrograms(std::string text) -> Bytes
{
    auto scope = json::Value{};
    if (json::parse(text, scope) && scope["programs"].isArray())
        for (const auto& program : scope["programs"].items())
            if (program["delivery"]["metadata"]["contentHash"].string() == kLbHashOfProgram)
                text.replace(text.find(kLbHashOfProgram), kLbHashOfProgram.size(), contentHash(program["delivery"]));
    return encode(kLbGpuBlock, text);
}

inline auto gpuBlock(const std::string& containers, const std::string& programs) -> Bytes
{
    auto list = json::Value{};
    if (!json::parse(containers, list) || !list.isArray()) throw std::runtime_error("the writer refuses it: containers");
    if (list.size() == 0) return {};
    auto ids = std::string{};
    for (const auto& item : list.items()) ids += (ids.empty() ? "\"" : ",\"") + std::string(item["id"].string()) + "\"";
    return encodePrograms("{\"containers\":[" + ids + "]," + programs.substr(programs.find('{') + 1));
}

// One program on its own, as a .lfxgpu bundle has it.
inline auto programBlock(const std::string& delivery) -> Bytes
{
    return encodePrograms(R"({"containers":[],"programs":[{"delivery":)" + delivery + "}]}");
}

} // namespace liberafx::blocks::test
