#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Package/LbJson.h"
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "../TestCheck.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

// #574 the project's render target slots: Core's reader and its C interface against the cases that the editor's reader follows too.
namespace draw = liberafx::draw;
namespace json = liberafx::json;

namespace
{
// Core's JSON has no writer: this one is enough for the cases.
std::string text(const json::Value& value)
{
    auto out = std::string{};
    const auto quoted = [](std::string_view from)
    {
        auto to = std::string("\"");
        for (const auto c : from)
        {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
            if (static_cast<unsigned char>(c) < 0x20) to += code;
            else (to += c == '"' || c == '\\' ? "\\" : "") += c;
        }
        return to + "\"";
    };
    switch (value.kind())
    {
    case json::Kind::Null: return "null";
    case json::Kind::Bool: return value.boolean() ? "true" : "false";
    case json::Kind::Number: { char number[32]; std::snprintf(number, sizeof number, "%.17g", value.number()); return number; }
    case json::Kind::String: return quoted(value.string());
    case json::Kind::Array:
        for (const auto& item : value.items()) (out += out.empty() ? "" : ",") += text(item);
        return "[" + out + "]";
    case json::Kind::Object:
        for (const auto& [key, item] : value.members()) (out += out.empty() ? "" : ",") += quoted(key) + ":" + text(item);
        return "{" + out + "}";
    }
    return out;
}

bool same(const draw::TargetSlot& slot, const json::Value& expected)
{
    auto equal = slot.name == expected["name"].string() && slot.blend == draw::slotBlend(expected["blend"].string()) &&
        slot.inUse == expected["inUse"].boolean() && slot.depthTest == expected["depthTest"].boolean() &&
        slot.usedChannels == expected["usedChannels"].integer(-1) &&
        slot.format == (expected["format"].string() == "RG16F" ? draw::SlotFormat::RG16F : draw::SlotFormat::RGBA16F);
    for (auto lane = std::size_t{}; lane < 4; ++lane) equal = equal && slot.clear[lane] == static_cast<float>(expected["clear"].at(lane).number(-1));
    return equal;
}

LiberaResult readC(const std::string& from, LiberaRenderTargetSlot* slots, std::uint32_t capacity, std::uint32_t& count, char (&message)[256])
{
    return libera_render_target_slots_read(reinterpret_cast<const std::uint8_t*>(from.data()), from.size(), slots, capacity, &count, message, sizeof message);
}

void check(const json::Value& item, const json::Value& list)
{
    const auto from = text(list);
    auto slots = std::vector<draw::TargetSlot>(3);
    auto error = std::string{};
    const auto read = draw::readTargetSlots(from, slots, error);
    const auto accepted = !item.has("refused");
    std::printf("%s: %s\n", std::string(item["case"].string()).c_str(), read ? "read" : error.c_str());
    LiberaRenderTargetSlot records[LIBERA_RENDER_TARGET_SLOTS]{};
    records[0].structSize = sizeof records[0];
    auto count = 99u;
    char message[256];
    const auto result = readC(from, records, LIBERA_RENDER_TARGET_SLOTS, count, message);
    LIBERAFX_CHECK(read == accepted && (result == LIBERA_OK) == accepted && error == message);
    if (!accepted)
    {
        LIBERAFX_CHECK(slots.empty() && count == 0 && result == LIBERA_INVALID_ARGUMENT && !error.empty());
        LIBERAFX_CHECK(error.find(item["refused"].string()) != std::string::npos && error.find(item["says"].string()) != std::string::npos);
        return;
    }
    const auto& expected = item["slots"];
    LIBERAFX_CHECK(error.empty() && slots.size() == expected.size() && count == slots.size());
    for (auto index = std::size_t{}; index < slots.size(); ++index)
    {
        const auto& slot = slots[index];
        const auto& record = records[index];
        LIBERAFX_CHECK(same(slot, expected.at(index)));
        LIBERAFX_CHECK(record.structSize == sizeof record && slot.name == record.name && record.blend == static_cast<std::uint32_t>(slot.blend) &&
            (record.inUse != 0) == slot.inUse && (record.depthTest != 0) == slot.depthTest && record.usedChannels == slot.usedChannels &&
            record.format == static_cast<std::uint32_t>(slot.format) && std::memcmp(record.clear, slot.clear.data(), sizeof record.clear) == 0);
    }
}

void cInterface()
{
    const auto two = std::string(R"([{"name":"A","channels":[{},{},{},{}],"blend":"Max","clear":[0,0,0,0]},{"name":"B","channels":[{},{},{},{}],"blend":"Alpha","clear":[0,0,0,1]}])");
    auto count = 0u;
    char message[256];
    LIBERAFX_CHECK(readC(two, nullptr, 0, count, message) == LIBERA_INSUFFICIENT_WORK && count == 2);
    LiberaRenderTargetSlot one[2]{};
    LIBERAFX_CHECK(readC(two, one, 2, count, message) == LIBERA_INVALID_ARGUMENT && count == 0); // no structSize
    one[0].structSize = sizeof one[0];
    LIBERAFX_CHECK(readC(two, one, 1, count, message) == LIBERA_INSUFFICIENT_WORK && count == 2 && one[0].name[0] == 0);
    // A host built with a later, longer record: its own size is the distance, and what Core does not know is 0.
    struct Later { LiberaRenderTargetSlot slot; std::uint32_t more[3]; } later[2];
    std::memset(later, 0x7f, sizeof later);
    later[0].slot.structSize = sizeof(Later);
    LIBERAFX_CHECK(readC(two, &later[0].slot, 2, count, message) == LIBERA_OK && count == 2);
    LIBERAFX_CHECK(!std::strcmp(later[0].slot.name, "A") && !std::strcmp(later[1].slot.name, "B") && later[1].slot.structSize == sizeof(Later) &&
        later[1].slot.blend == LIBERA_DRAW_SLOT_BLEND_ALPHA && later[1].slot.clear[3] == 1 && later[0].more[0] == 0 && later[1].more[2] == 0);
    // Not JSON; a cut message; no message; a byte order mark.
    char few[5];
    const auto bad = std::string("[");
    LIBERAFX_CHECK(libera_render_target_slots_read(reinterpret_cast<const std::uint8_t*>(bad.data()), 1, one, 2, &count, few, sizeof few) == LIBERA_INVALID_ARGUMENT &&
        !std::strcmp(few, "The "));
    LIBERAFX_CHECK(libera_render_target_slots_read(reinterpret_cast<const std::uint8_t*>(bad.data()), 1, one, 2, &count, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_render_target_slots_read(nullptr, 5, one, 2, &count, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_render_target_slots_read(nullptr, 0, one, 2, &count, nullptr, 0) == LIBERA_OK && count == 1 &&
        !std::strcmp(one[0].name, "Distortion"));
    LIBERAFX_CHECK(readC("\xEF\xBB\xBF" + two, one, 2, count, message) == LIBERA_OK && count == 2);
    // The scale of a slot's texture.
    constexpr auto inf = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(libera_render_target_slot_scale(.5) == .5f && libera_render_target_slot_scale(7) == 1 && libera_render_target_slot_scale(1e-9) == .0625f);
    for (const auto refused : {0.0, -1.0, inf, -inf, std::nan("")}) LIBERAFX_CHECK(libera_render_target_slot_scale(refused) == 0);
}
} // namespace

int main()
{
    auto file = std::ifstream(LIBERAFX_RENDER_TARGET_SLOT_CASES, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto all = std::string(std::istreambuf_iterator<char>(file), {});
    auto cases = json::Value{};
    LIBERAFX_CHECK(json::parse(all, cases) && cases["lists"].size() > 30 && cases["files"].size() > 5);
    for (const auto& item : cases["lists"].items()) check(item, item["list"]);
    for (const auto& item : cases["files"].items()) check(item, item["file"]);
    cInterface();
    std::puts("render target slots: ok");
    return 0;
}
