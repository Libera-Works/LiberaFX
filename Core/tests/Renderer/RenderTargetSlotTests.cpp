#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Package/LbJson.h"
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "liberafx/engine/Renderer/LbTargetSlotBlock.h"
#include "../TestCheck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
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

// JSON to records as a host gets them: its tools convert, its game views.
LiberaResult readC(const std::string& from, LiberaRenderTargetSlot* slots, std::uint32_t capacity, std::uint32_t& count, char (&message)[256])
{
    std::uint8_t block[LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES];
    auto size = count = 0u;
    const auto result = libera_render_target_slots_convert(reinterpret_cast<const std::uint8_t*>(from.data()), from.size(), block, sizeof block, &size, message, sizeof message);
    return result == LIBERA_OK ? libera_render_target_slots_view(block, size, slots, capacity, &count, message, sizeof message) : result;
}

bool same(const draw::TargetSlotView& view, const std::vector<draw::TargetSlot>& slots)
{
    auto equal = view.size() == slots.size();
    for (auto index = std::size_t{}; equal && index < slots.size(); ++index)
    {
        const auto& record = view.slot(index);
        const auto& slot = slots[index];
        equal = view.name(index) == slot.name && view.name(index).data()[slot.name.size()] == 0 && record.clear == slot.clear && record.blend == static_cast<std::uint8_t>(slot.blend) &&
            record.format == static_cast<std::uint8_t>(slot.format) && record.usedChannels == slot.usedChannels && (record.inUse != 0) == slot.inUse &&
            (record.depthTest != 0) == slot.depthTest;
    }
    return equal;
}

// #589 the block of a list gives the same slots, in C++ and in C, and the C interface makes the same block.
void block(const std::string& from, const std::vector<draw::TargetSlot>& slots, const LiberaRenderTargetSlot* records)
{
    auto bytes = std::vector<std::uint8_t>{};
    auto error = std::string{};
    auto loaded = draw::TargetSlotBlock{};
    LIBERAFX_CHECK(draw::writeTargetSlots(slots, bytes, error) && bytes.size() <= draw::kLbMaxTargetSlotBlock);
    LIBERAFX_CHECK(loaded.load(bytes.data(), bytes.size(), error) && !loaded.copied() && same(loaded.slots(), slots));
    std::uint8_t converted[LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES];
    auto size = 0u, count = 0u;
    char message[256];
    LIBERAFX_CHECK(libera_render_target_slots_convert(reinterpret_cast<const std::uint8_t*>(from.data()), from.size(), converted, sizeof converted, &size,
        message, sizeof message) == LIBERA_OK && std::equal(bytes.begin(), bytes.end(), converted, converted + size));
    LiberaRenderTargetSlot read[LIBERA_RENDER_TARGET_SLOTS]{};
    read[0].structSize = sizeof read[0];
    LIBERAFX_CHECK(libera_render_target_slots_view(converted, size, read, LIBERA_RENDER_TARGET_SLOTS, &count, message, sizeof message) == LIBERA_OK &&
        count == slots.size() && (count == 0 || std::memcmp(read, records, count * sizeof read[0]) == 0));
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
    block(from, slots, records);
}

// One block as it lies in a file: "A" (Max, in use, no depth test, 3 channels, clear 1 0 -2 0.5) and "Bc" (Multiply, 1 channel). When this changes,
// the format has changed: docs/design/slot-list-binary.md section 3.
constexpr std::uint8_t kLbFixed[] = {
    'L', 'F', 'R', 'S', 1, 0, 0, 0, 101, 0, 0, 0, 2, 0, 0, 0, 32, 0, 0, 0, 32, 0, 0, 0, 96, 0, 0, 0, 5, 0, 0, 0,
    0, 0, 0x80, 0x3f, 0, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0x3f, 0, 0, 0, 0, 1, 0, 0, 0, 2, 1, 3, 1, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 4, 0, 1, 0, 1, 0, 0, 0,
    'A', 0, 'B', 'c', 0};

void fixedBlock()
{
    const auto list = std::string(R"([{"name":"A","channels":[{"label":"x"},{},{"label":"z"},{}],"blend":"Max","clear":[1,0,-2,0.5],"clearMode":"InUse","depthTest":false},)"
        R"({"name":"Bc","channels":[{"label":"x"},{},{},{}],"blend":"Multiply","clear":[0,0,0,0]}])");
    auto slots = std::vector<draw::TargetSlot>{};
    auto bytes = std::vector<std::uint8_t>{};
    auto error = std::string{};
    LIBERAFX_CHECK(draw::readTargetSlots(list, slots, error) && draw::writeTargetSlots(slots, bytes, error));
    LIBERAFX_CHECK(std::equal(bytes.begin(), bytes.end(), std::begin(kLbFixed), std::end(kLbFixed)));

    // At each address: in place where the structs may stand, else one copy. More may lie behind the block.
    alignas(16) std::uint8_t place[2048]{};
    auto view = draw::TargetSlotView{};
    for (auto shift = std::size_t{}; shift < 8; ++shift)
    {
        std::memset(place, 0xcd, sizeof place);
        std::memcpy(place + shift, kLbFixed, sizeof kLbFixed);
        auto loaded = draw::TargetSlotBlock{};
        LIBERAFX_CHECK(loaded.load(place + shift, sizeof place - shift, error) && loaded.copied() == (shift % 4 != 0) && same(loaded.slots(), slots));
        const auto* first = reinterpret_cast<const std::uint8_t*>(&loaded.slots().slot(0));
        LIBERAFX_CHECK((first == place + shift + 32) == !loaded.copied());
        LIBERAFX_CHECK(draw::viewTargetSlots(place + shift, sizeof kLbFixed, view, error) == !loaded.copied() && (view.size() == 0) == loaded.copied());
    }

    std::memcpy(place, kLbFixed, sizeof kLbFixed);
    const auto refused = [&](const void* from, std::size_t size, const char* says)
    {
        auto loaded = draw::TargetSlotBlock{};
        const auto read = loaded.load(from, size, error);
        if (read || error.find(says) == std::string::npos) std::printf("'%s' is not refused for '%s'\n", error.c_str(), says);
        return !read && loaded.slots().size() == 0 && error.find(says) != std::string::npos;
    };
    for (auto size = std::size_t{}; size < sizeof kLbFixed; ++size) LIBERAFX_CHECK(refused(place, size, size < 4 ? "not a slot block" : "cut off"));
    LIBERAFX_CHECK(refused(nullptr, 5, "no slot block"));
    // As a machine with the other byte order would have written it.
    auto swapped = std::array<std::uint8_t, sizeof kLbFixed>{};
    std::copy(std::begin(kLbFixed), std::end(kLbFixed), swapped.begin());
    for (auto word = std::size_t{}; word + 4 <= 96; word += 4) std::reverse(swapped.begin() + word, swapped.begin() + word + 4);
    LIBERAFX_CHECK(refused(swapped.data(), swapped.size(), "other byte order"));
    // What games passed before.
    for (const auto* json : {"[]", "{}", " \r\n\t{ \"renderTargetSlots\": [] }", "\xEF\xBB\xBF[ ]"}) LIBERAFX_CHECK(refused(json, std::strlen(json), "is JSON"));
    LIBERAFX_CHECK(refused("something else", 14, "not a slot block"));

    const auto word = [&](std::size_t at, std::uint32_t value, const char* says)
    {
        std::memcpy(place, kLbFixed, sizeof kLbFixed);
        std::memcpy(place + at, &value, 4);
        return refused(place, sizeof kLbFixed, says);
    };
    LIBERAFX_CHECK(word(4, 2, "version 2") && word(4, 0, "version 0"));
    for (const auto value : {0xffffffffu, 0x80000000u, 0xfffffff0u, 0xfffffffcu})
    {
        LIBERAFX_CHECK(word(8, value, "cut off"));
        for (const auto at : {12, 16, 20, 24, 28}) LIBERAFX_CHECK(word(static_cast<std::size_t>(at), value, "header"));
        for (const auto at : {48, 52, 80, 84}) LIBERAFX_CHECK(word(static_cast<std::size_t>(at), value, "its name"));
    }
    LIBERAFX_CHECK(word(8, 31, "header") && word(8, 100, "header") && word(12, 9, "header") && word(16, 0, "header") && word(16, 34, "header") &&
        word(16, 40, "header") && word(20, 28, "header") && word(24, 0, "header") && word(24, 97, "header") && word(28, 6, "header") && word(28, 4, "Slot 2"));
    LIBERAFX_CHECK(word(52, 0, "its name") && word(52, 2, "its name") && word(52, 3, "its name") && word(48, 1, "its name") && word(84, 65, "its name"));
    for (const auto value : {0x7f800000u, 0xff800000u, 0x7fc00000u}) LIBERAFX_CHECK(word(36, value, "Slot 1 of the slot block is damaged: its clear value"));
    const auto byte = [&](std::size_t at, std::uint8_t value, const char* says)
    {
        std::memcpy(place, kLbFixed, sizeof kLbFixed);
        place[at] = value;
        return refused(place, sizeof kLbFixed, says);
    };
    LIBERAFX_CHECK(byte(56, 0, "its blend") && byte(56, 5, "its blend") && byte(57, 3, "its format") && byte(58, 5, "used channels") && byte(59, 2, "a flag") &&
        byte(60, 2, "a flag") && byte(88, 255, "Slot 2"));

    // The writer refuses what the reader would.
    const auto unwritten = [&](const std::vector<draw::TargetSlot>& from) { return !draw::writeTargetSlots(from, bytes, error) && bytes.empty() && !error.empty(); };
    auto wrong = slots;
    wrong[1].blend = draw::SlotBlend::Slot;
    LIBERAFX_CHECK(unwritten(wrong) && error.find("Slot 2") != std::string::npos);
    wrong = slots;
    wrong[0].name.clear();
    LIBERAFX_CHECK(unwritten(wrong) && unwritten(std::vector<draw::TargetSlot>(9, slots[0])));
    wrong[0].name = std::string(65, 'n');
    LIBERAFX_CHECK(unwritten(wrong));
    // The largest block.
    auto most = std::vector<draw::TargetSlot>(8, slots[0]);
    for (auto& slot : most) slot.name = std::string(64, static_cast<char>('a' + (&slot - most.data())));
    LIBERAFX_CHECK(draw::writeTargetSlots(most, bytes, error) && bytes.size() == draw::kLbMaxTargetSlotBlock);
    auto loaded = draw::TargetSlotBlock{};
    std::memcpy(place + 1, bytes.data(), bytes.size());
    LIBERAFX_CHECK(loaded.load(place + 1, bytes.size(), error) && loaded.copied() && same(loaded.slots(), most));

    // No block at all: the default slots, the same as those of a project without a list.
    LIBERAFX_CHECK(draw::readTargetSlots("{}", slots, error) && loaded.load(nullptr, 0, error) && !loaded.copied() && same(loaded.slots(), slots));
}

void blockInterface()
{
    auto size = 9u, count = 9u;
    char message[256];
    std::uint8_t bytes[LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES];
    const auto convert = [&](std::string_view from, std::uint8_t* to, std::uint32_t capacity)
    { return libera_render_target_slots_convert(reinterpret_cast<const std::uint8_t*>(from.data()), from.size(), to, capacity, &size, message, sizeof message); };
    LIBERAFX_CHECK(convert("{}", nullptr, 0) == LIBERA_INSUFFICIENT_WORK && size == 75);
    LIBERAFX_CHECK(convert("{}", nullptr, 80) == LIBERA_INVALID_ARGUMENT && size == 0);
    LIBERAFX_CHECK(convert("[", bytes, sizeof bytes) == LIBERA_INVALID_ARGUMENT && size == 0 && !std::strcmp(message, "The slot list is not JSON."));
    LIBERAFX_CHECK(convert("{}", bytes, 75) == LIBERA_OK && size == 75 && message[0] == 0);
    LIBERAFX_CHECK(libera_render_target_slots_convert(nullptr, 5, bytes, sizeof bytes, &size, nullptr, 0) == LIBERA_INVALID_ARGUMENT &&
        libera_render_target_slots_convert(nullptr, 0, bytes, sizeof bytes, nullptr, nullptr, 0) == LIBERA_INVALID_ARGUMENT &&
        libera_render_target_slots_convert(nullptr, 0, bytes, sizeof bytes, &size, nullptr, 0) == LIBERA_OK && size == 75);
    LiberaRenderTargetSlot one[2]{};
    const auto view = [&](const std::uint8_t* from, std::uint64_t length, std::uint32_t capacity)
    { return libera_render_target_slots_view(from, length, one, capacity, &count, message, sizeof message); };
    LIBERAFX_CHECK(view(bytes, 75, 2) == LIBERA_INVALID_ARGUMENT && count == 0); // no structSize
    one[0].structSize = sizeof one[0];
    LIBERAFX_CHECK(view(kLbFixed, sizeof kLbFixed, 1) == LIBERA_INSUFFICIENT_WORK && count == 2 && one[0].name[0] == 0);
    LIBERAFX_CHECK(view(kLbFixed, sizeof kLbFixed, 2) == LIBERA_OK && count == 2 && !std::strcmp(one[1].name, "Bc") && one[0].clear[2] == -2 && one[0].inUse == 1);
    LIBERAFX_CHECK(view(nullptr, 0, 2) == LIBERA_OK && count == 1 && !std::strcmp(one[0].name, "Distortion"));
    LIBERAFX_CHECK(view(nullptr, 3, 2) == LIBERA_INVALID_ARGUMENT && view(bytes, 74, 2) == LIBERA_INVALID_ARGUMENT && !std::strcmp(message, "The slot block is cut off."));
    LIBERAFX_CHECK(libera_render_target_slots_view(bytes, 75, one, 2, nullptr, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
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
    std::uint8_t block[LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES];
    auto size = 0u;
    LIBERAFX_CHECK(libera_render_target_slots_convert(reinterpret_cast<const std::uint8_t*>(bad.data()), 1, block, sizeof block, &size, few, sizeof few) == LIBERA_INVALID_ARGUMENT &&
        !std::strcmp(few, "The "));
    LIBERAFX_CHECK(libera_render_target_slots_convert(reinterpret_cast<const std::uint8_t*>(bad.data()), 1, block, sizeof block, &size, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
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
    fixedBlock();
    blockInterface();
    std::puts("render target slots: ok");
    return 0;
}
