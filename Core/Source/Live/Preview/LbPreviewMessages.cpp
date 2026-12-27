#include "LbPreviewMessages.h"

#include "liberafx/engine/Package/LbJson.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

namespace liberafx::livepreview {
namespace preview_messages_detail {

constexpr std::size_t kMaximumListed = 64; // of anything in one message
constexpr std::size_t kMaximumGroups = 32;
constexpr std::size_t kMaximumSignals = 32;

void addText(std::string& out, std::string_view text)
{
    out += '"';
    for (const auto letter : text)
    {
        if (letter == '"' || letter == '\\') (out += '\\') += letter;
        else if (static_cast<unsigned char>(letter) < 0x20)
        {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(letter));
            out += escaped;
        }
        else out += letter;
    }
    out += '"';
}

void addMember(std::string& out, std::string_view name, const char* text)
{
    if (!text) return;
    out += ',';
    addText(out, name);
    out += ':';
    addText(out, text);
}

void addNumber(std::string& out, double value)
{
    char number[40];
    std::snprintf(number, sizeof(number), "%.17g", std::isfinite(value) ? value : 0.0);
    for (auto* letter = number; *letter; ++letter) out += *letter == ',' ? '.' : *letter; // the locale of the engine
}

void addId(std::string& out, const PreviewNodeId& id)
{
    static constexpr char digits[] = "0123456789abcdef";
    out += '"';
    for (auto index = std::size_t{}; index < id.size(); ++index)
    {
        if (index == 4 || index == 6 || index == 8 || index == 10) out += '-';
        out += digits[id[index] >> 4];
        out += digits[id[index] & 15];
    }
    out += '"';
}

void addCorner(std::string& out, const char* name, const double (&corner)[3])
{
    ((out += ",\"") += name) += "\":[";
    for (auto axis = 0; axis < 3; ++axis)
    {
        if (axis) out += ',';
        // Tenths of a millimetre: a message goes out when something changed.
        addNumber(out, std::round(corner[axis] * 10000.0) / 10000.0 + 0.0);
    }
    out += ']';
}

auto digit(char letter) noexcept -> int
{
    if (letter >= '0' && letter <= '9') return letter - '0';
    if (letter >= 'a' && letter <= 'f') return letter - 'a' + 10;
    if (letter >= 'A' && letter <= 'F') return letter - 'A' + 10;
    return -1;
}

/// A whole number as text, as the editor sends numbers that may be larger than a double holds. Negative: none.
auto wholeNumber(const json::Value& value) noexcept -> std::int64_t
{
    const auto text = value.string();
    if (text.empty() || text.size() > 18 || (text.size() > 1 && text[0] == '0')) return -1;
    auto result = std::int64_t{};
    for (const auto letter : text)
    {
        if (letter < '0' || letter > '9') return -1;
        result = result * 10 + (letter - '0');
    }
    return result;
}

auto readMotion(const json::Value& object, PreviewControl& out) -> bool
{
    const auto& lanes = object["matrices"];
    if (object.size() != 2 || !lanes.isArray() || lanes.size() == 0 || lanes.size() % 16 != 0 ||
        lanes.size() > 16 * kMaximumListed) return false;
    for (const auto& lane : lanes.items())
    {
        if (!lane.isNumber() || !std::isfinite(lane.number()) || std::fabs(lane.number()) > 1000.0) return false;
        out.matrices.push_back(lane.number());
    }
    for (auto start = std::size_t{}; start < out.matrices.size(); start += 16)
        if (out.matrices[start + 12] != 0 || out.matrices[start + 13] != 0 || out.matrices[start + 14] != 0 ||
            out.matrices[start + 15] != 1) return false;
    return true;
}

auto readWatched(const json::Value& object, PreviewControl& out) -> bool
{
    const auto& ids = object["nodeIds"];
    if (!ids.isArray() || ids.size() > kMaximumListed) return false;
    for (const auto& item : ids.items())
    {
        auto id = PreviewNodeId{};
        if (!readPreviewId(item.string(), id) || std::find(out.nodes.begin(), out.nodes.end(), id) != out.nodes.end()) return false;
        out.nodes.push_back(id);
    }
    return true;
}

auto readSignals(const json::Value& object, PreviewControl& out) -> bool
{
    const auto& requests = object["requests"];
    if (!requests.isArray() || requests.size() == 0 || requests.size() > kMaximumSignals) return false;
    out.numbered = object.has("sequence") || object.has("baseSequence");
    if (out.numbered)
    {
        out.sequence = wholeNumber(object["sequence"]);
        out.baseSequence = wholeNumber(object["baseSequence"]);
        if (out.sequence < 0 || out.baseSequence < 0) return false;
    }
    if (object.has("timeSeconds"))
    {
        out.timeSeconds = object["timeSeconds"].number(-1);
        if (!std::isfinite(out.timeSeconds) || out.timeSeconds < 0) return false;
    }
    auto expected = out.baseSequence;
    for (const auto& request : requests.items())
    {
        auto id = PreviewNodeId{};
        if (!readPreviewId(request["nodeId"].string(), id) ||
            (out.numbered && wholeNumber(request["sequence"]) != ++expected)) return false;
        out.nodes.push_back(id);
    }
    return true;
}

} // namespace preview_messages_detail

auto readPreviewId(std::string_view text, PreviewNodeId& id) noexcept -> bool
{
    if (text.size() != 36) return false;
    auto place = std::size_t{};
    auto any = 0;
    for (auto index = std::size_t{}; index < text.size();)
    {
        if (index == 8 || index == 13 || index == 18 || index == 23)
        {
            if (text[index++] != '-') return false;
            continue;
        }
        const auto high = preview_messages_detail::digit(text[index]);
        const auto low = preview_messages_detail::digit(text[index + 1]);
        if (high < 0 || low < 0) return false;
        any |= high | low;
        id[place++] = static_cast<std::uint8_t>(high << 4 | low);
        index += 2;
    }
    return any != 0;
}

auto previewHello(const LiberaLivePreviewSettings& settings) -> std::string
{
    using namespace preview_messages_detail;
    auto out = std::string{"{\"type\":\"hello\""};
    addMember(out, "engine", settings.engine);
    addMember(out, "role", settings.role ? settings.role : "editor");
    out += ",\"version\":1,\"capabilities\":[";
    if (settings.previewCapability) addText(out, settings.previewCapability);
    for (auto index = 0u; index < settings.capabilityCount; ++index)
    {
        if (index || settings.previewCapability) out += ',';
        addText(out, settings.capabilities[index]);
    }
    out += ']';
    addMember(out, "viewerName", settings.viewerName);
    addMember(out, "viewerId", settings.viewerId);
    addMember(out, "engineVersion", settings.engineVersion);
    addMember(out, "platform", settings.platform);
    addMember(out, "renderer", settings.renderer);
    return out += '}';
}

auto previewAcknowledgement(std::uint64_t programSequence) -> std::string
{
    return "{\"type\":\"package_preview_ack\",\"programSequence\":" + std::to_string(programSequence) + "}";
}

auto previewValues(std::uint64_t programSequence, double timeSeconds, const std::vector<PreviewNodeId>& nodes,
    const std::vector<LiberaLivePreviewValue>& values) -> std::string
{
    using namespace preview_messages_detail;
    auto out = "{\"type\":\"values\",\"programSequence\":" + std::to_string(programSequence) + ",\"evaluationTime\":";
    addNumber(out, timeSeconds);
    out += ",\"values\":[";
    auto first = true;
    for (auto index = std::size_t{}; index < nodes.size(); ++index)
    {
        const auto count = std::min(values[index].componentCount, 4u);
        if (count == 0) continue;
        out += first ? "{\"nodeId\":" : ",{\"nodeId\":";
        first = false;
        addId(out, nodes[index]);
        out += ",\"components\":[";
        for (auto component = 0u; component < count; ++component)
        {
            if (component) out += ',';
            addNumber(out, values[index].components[component]);
        }
        out += "]}";
    }
    return first ? std::string{} : out += "]}";
}

auto previewStatistics(std::uint64_t programSequence, const LiberaLivePreviewStatistics& statistics, bool& hasNews) -> std::string
{
    using namespace preview_messages_detail;
    hasNews = false;
    auto counters = std::map<std::string_view, std::uint64_t>{};
    auto groups = std::vector<LiberaLivePreviewGroup>{};
    if (statistics.playing)
    {
        for (auto index = 0u; index < statistics.counterCount; ++index)
            if (const auto& counter = statistics.counters[index]; counter.id && counter.value) counters[counter.id] += counter.value;
        for (auto index = 0u; index < statistics.groupCount; ++index)
        {
            const auto& group = statistics.groups[index];
            if (!group.id) continue;
            const auto same = std::find_if(groups.begin(), groups.end(), [&](const auto& other) {
                return std::string_view{other.id} == group.id && !other.memory == !group.memory; });
            if (same != groups.end()) same->rejected += group.rejected;
            else if (groups.size() < kMaximumGroups) groups.push_back(group);
        }
    }
    auto reports = std::string{};
    auto reportCount = std::size_t{};
    for (auto index = 0u; index < statistics.reportCount && reportCount < kMaximumListed; ++index)
    {
        const auto* report = statistics.reports[index];
        if (!report || !*report || std::string_view{report} == "{\"signals\":[]}") continue;
        if (reportCount++) reports += ',';
        reports += report;
    }
    if (!statistics.playing && reportCount == 0 && statistics.boxCount == 0) return {};
    hasNews = !counters.empty() || reportCount != 0 || statistics.boxCount != 0;

    auto out = "{\"type\":\"statistics\",\"programSequence\":" + std::to_string(programSequence) + ",\"counters\":{";
    auto first = true;
    for (const auto& [id, value] : counters)
    {
        if (!std::exchange(first, false)) out += ',';
        addText(out, id);
        out += ':' + std::to_string(value);
    }
    out += "},\"limits\":{\"signalValuesPerFrame\":" + std::to_string(statistics.signalValuesPerFrame) + '}';
    first = true;
    for (const auto& group : groups)
    {
        out += std::exchange(first, false) ? ",\"groups\":[{\"id\":" : ",{\"id\":";
        addText(out, group.id);
        addMember(out, "name", group.name ? group.name : "");
        out += ",\"rejected\":" + std::to_string(group.rejected) + ",\"limit\":" + std::to_string(group.limit) +
            (group.memory ? ",\"memory\":true}" : ",\"memory\":false}");
    }
    if (!first) out += ']';
    first = true;
    for (auto index = std::size_t{}; index < std::min<std::size_t>(statistics.boxCount, kMaximumListed); ++index)
    {
        const auto& box = statistics.boxes[index];
        out += std::exchange(first, false) ? ",\"boxes\":[{\"node\":" : ",{\"node\":";
        addText(out, box.node ? box.node : "");
        addMember(out, "renderer", box.renderer ? box.renderer : "");
        out += box.camera ? ",\"camera\":true" : ",\"camera\":false";
        addCorner(out, "min", box.minimum);
        addCorner(out, "max", box.maximum);
        addCorner(out, "nearMin", box.nearMinimum);
        addCorner(out, "nearMax", box.nearMaximum);
        out += '}';
    }
    if (!first) out += ']';
    if (reportCount) out += ",\"effects\":[" + reports + ']';
    return out += '}';
}

auto previewAnswer(std::string_view requestId, std::string_view operation, std::string_view error) -> std::string
{
    using namespace preview_messages_detail;
    auto out = std::string{"{\"type\":\"asset_result\",\"requestId\":"};
    addText(out, requestId);
    addText(out += ",\"operation\":", operation);
    out += ",\"error\":";
    if (error.empty()) out += "null";
    else addText(out, error);
    return out += '}';
}

auto readPreviewControl(std::string_view json) -> PreviewControl
{
    using namespace preview_messages_detail;
    auto control = PreviewControl{};
    auto object = json::Value{};
    if (!json::parse(json, object) || !object["type"].isString()) return control;
    const auto type = object["type"].string();
    constexpr auto signals = std::string_view{"preview_signals"}; // an engine may have its own in front: "godot_preview_signals"
    auto kind = PreviewControlKind::Unknown;
    auto valid = true;
    if (type == "preview_motion")
    {
        kind = PreviewControlKind::Motion;
        valid = readMotion(object, control);
    }
    else if (type == "preview_quality")
    {
        kind = PreviewControlKind::Quality;
        const auto tier = object["tier"].integer(-2);
        valid = object.size() == 2 && tier >= -1 && tier <= 4;
        control.tier = static_cast<std::int32_t>(tier);
    }
    else if (type == "preview_lod_distance")
    {
        kind = PreviewControlKind::LodDistance;
        control.distance = object["distance"].number(-2);
        valid = object.size() == 2 && std::isfinite(control.distance) && (control.distance >= 0 || control.distance == -1);
    }
    else if (type == "preview_reset")
    {
        kind = PreviewControlKind::Reset;
        valid = object.size() == 1;
    }
    else if (type == "watch_values")
    {
        kind = PreviewControlKind::WatchValues;
        valid = readWatched(object, control);
    }
    else if (type.size() >= signals.size() && type.substr(type.size() - signals.size()) == signals)
    {
        kind = PreviewControlKind::Signals;
        valid = readSignals(object, control);
    }
    control.kind = valid ? kind : PreviewControlKind::Invalid;
    return control;
}

auto readPreviewRequest(std::string_view json) -> PreviewRequest
{
    auto object = json::Value{};
    if (!json::parse(json, object)) return {};
    return {std::string{object["type"].string()}, std::string{object["requestId"].string()}};
}

} // namespace liberafx::livepreview
