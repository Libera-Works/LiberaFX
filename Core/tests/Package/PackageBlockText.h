#pragma once

// The JSON of a block, for tests that change a value of a package: read the text, change it, and write it again with the encoder. Written
// from the definition too, so a new field needs nothing here.
#include "PackageBlockEncoder.h"

#include <cstdio>

namespace liberafx::blocks::test {

class Decoder final {
public:
    Decoder(const BlockInfo& info, const Bytes& bytes) : info_(info), bytes_(bytes), tables_(info.tableCount)
    {
        const auto count = number<std::uint32_t>(12);
        names_ = number<std::uint32_t>(16);
        for (auto at = std::size_t{32}; at < 32 + std::size_t{count} * 16; at += 16) tables_[number<std::uint32_t>(at)] = number<std::uint32_t>(at + 12);
        for (const auto& block : definition()["blocks"].items())
            if (block["magic"].string() == std::string_view(reinterpret_cast<const char*>(info.magic.data()), 4)) records_ = &block["records"];
    }
    auto text() const -> std::string { return record(0, 0); }

private:
    template <typename Number>
    auto number(std::size_t at) const -> Number
    {
        auto value = Number{};
        std::memcpy(&value, bytes_.data() + at, sizeof value);
        return value;
    }
    static auto print(double value) -> std::string
    {
        char text[40];
        std::snprintf(text, sizeof text, "%.17g", value);
        return text;
    }
    auto name(std::size_t at) const -> std::string { return reinterpret_cast<const char*>(bytes_.data() + names_ + number<std::uint32_t>(at)); }
    static auto quoted(const std::string& value) -> std::string
    {
        auto out = std::string("\"");
        for (const auto letter : value)
        {
            char code[8];
            if (static_cast<unsigned char>(letter) < 0x20) { std::snprintf(code, sizeof code, "\\u%04x", letter); out += code; }
            else { if (letter == '"' || letter == '\\') out += '\\'; out += letter; }
        }
        return out + '"';
    }

    auto rule(const json::Value& rules, const char* key) const -> const json::Value&
    {
        for (const auto& item : rules["fields"].items())
            if ((item.has("json") ? item["json"].string() : item["name"].string()) == key) return item;
        throw std::runtime_error(std::string(key) + " is not in the definition");
    }

    auto record(std::uint32_t table, std::uint32_t row) const -> std::string
    {
        const auto& rules = records_->at(table);
        const auto& info = info_.records[table];
        const auto at = tables_[table] + std::size_t{row} * info.bytes;
        auto out = std::string{};
        for (const auto& [key, value] : rules["constant"].members())
            out += quoted(key) + ":" + (value.isString() ? quoted(std::string(value.string())) : value.isBool() ? "true" : print(value.number())) + ",";
        for (auto index = std::uint32_t{}; index < info.fieldCount; ++index)
        {
            const auto& field = info.fields[index];
            const auto& rule = this->rule(rules, field.name);
            if (rules["key"].string() == field.name) continue; // written by the list
            const auto value = this->field(field, rule, at);
            if (rules["value"].string() == field.name) return value;
            if (!value.empty()) out += quoted(field.name) + ":" + value + ",";
        }
        if (!out.empty()) out.pop_back();
        return rules.has("inside") ? "{" + quoted(std::string(rules["inside"].string())) + ":{" + out + "}}" : "{" + out + "}";
    }

    // Empty: nothing is there.
    auto field(const FieldInfo& field, const json::Value& rule, std::size_t record) const -> std::string
    {
        const auto at = record + field.offset;
        const auto first = number<std::uint32_t>(at);
        const auto list = [](std::size_t count, const auto& item) {
            auto out = std::string("[");
            for (auto index = std::size_t{}; index < count; ++index) out += (index ? "," : "") + item(index);
            return out + "]";
        };
        switch (field.type)
        {
        case FieldType::Row:
        case FieldType::Rows:
        {
            const auto count = number<std::uint32_t>(at + 4);
            if (count == 0 && field.optional) return {};
            if (field.type == FieldType::Row) return this->record(field.limit, first);
            const auto& key = (*records_).at(field.limit)["key"];
            if (key.isNull()) return list(count, [&](std::size_t index) { return this->record(field.limit, first + static_cast<std::uint32_t>(index)); });
            auto out = std::string("{");
            for (auto index = first; index < first + count; ++index)
            {
                const auto& info = info_.records[field.limit];
                for (auto each = std::uint32_t{}; each < info.fieldCount; ++each)
                    if (key.string() == info.fields[each].name)
                        out += (index != first ? "," : "") + quoted(name(tables_[field.limit] + std::size_t{index} * info.bytes + info.fields[each].offset));
                out += ":" + this->record(field.limit, index);
            }
            return out + "}";
        }
        case FieldType::Bytes:
        {
            constexpr auto alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            const auto count = number<std::uint32_t>(at + 4);
            auto out = std::string("\"");
            for (auto byte = std::uint32_t{}; byte < count; byte += 3)
            {
                const auto part = [&](std::uint32_t place) { return byte + place < count ? std::uint32_t{bytes_[first + byte + place]} : 0u; };
                const auto bits = part(0) << 16 | part(1) << 8 | part(2);
                for (auto lane = 0u; lane < 4; ++lane) out += byte + lane > count ? '=' : alphabet[bits >> (18 - lane * 6) & 63];
            }
            return out + '"';
        }
        case FieldType::DataF32: return list(number<std::uint32_t>(at + 4) / 4, [&](std::size_t index) { return print(number<float>(first + index * 4)); });
        case FieldType::DataF64: return list(number<std::uint32_t>(at + 4) / 8, [&](std::size_t index) { return print(number<double>(first + index * 8)); });
        default: break;
        }
        const auto scalar = [&](std::size_t lane) -> std::string {
            switch (field.type)
            {
            case FieldType::U32: return std::to_string(number<std::uint32_t>(at + lane * 4));
            case FieldType::I32: return std::to_string(number<std::int32_t>(at + lane * 4));
            case FieldType::F32: return print(number<float>(at + lane * 4));
            case FieldType::F64: return print(number<double>(at + lane * 8));
            case FieldType::Bool: return number<std::uint32_t>(at + lane * 4) != 0 ? "true" : "false";
            case FieldType::Enum: return quoted(std::string(definition()["enums"][rule["type"].string().substr(5)].at(number<std::uint32_t>(at + lane * 4)).string()));
            case FieldType::Name: return quoted(name(at + lane * 4));
            default: break;
            }
            auto out = std::string("\"");
            for (auto byte = std::size_t{}; byte < 16; ++byte)
            {
                char digits[4];
                std::snprintf(digits, sizeof digits, "%02x", bytes_[at + lane * 16 + byte]);
                out += (byte == 4 || byte == 6 || byte == 8 || byte == 10 ? "-" : "") + std::string(digits);
            }
            return out + '"';
        };
        if (field.type == FieldType::Id && number<Id>(at) == Id{}) return {};
        if (field.lanes == 1) return scalar(0);
        auto lanes = std::size_t{field.lanes};
        if (rule.has("length"))
            for (auto index = std::uint32_t{}; index < tableOf(field).fieldCount; ++index)
                if (rule["length"].string() == tableOf(field).fields[index].name) lanes = number<std::uint32_t>(record + tableOf(field).fields[index].offset);
        return list(lanes, scalar);
    }

    auto tableOf(const FieldInfo& field) const -> const RecordInfo&
    {
        for (auto table = std::uint32_t{}; table < info_.tableCount; ++table)
            if (&field >= info_.records[table].fields && &field < info_.records[table].fields + info_.records[table].fieldCount) return info_.records[table];
        throw std::runtime_error("a field without a record");
    }

    const BlockInfo& info_;
    const Bytes& bytes_;
    std::vector<std::uint32_t> tables_;
    std::uint32_t names_ = 0;
    const json::Value* records_ = nullptr;
};

inline auto decode(const BlockInfo& info, const Bytes& bytes) -> std::string { return Decoder(info, bytes).text(); }
inline auto drawText(const Bytes& block) -> std::string { return block.empty() ? std::string{} : decode(kLbDrawBlock, block); }

} // namespace liberafx::blocks::test
