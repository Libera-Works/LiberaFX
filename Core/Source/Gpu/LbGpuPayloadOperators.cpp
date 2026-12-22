// #294 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): the operator names beside a packet. A packet's instruction numbers
// are keys into the "operators" list of its JSON object; they become the engine's own numbers here, once, at load
// (docs/design/shared-contracts.md 8.6).
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace liberafx::gpu_payload {

static_assert(gpu::kLbGpuTableInstructionBytes == gpu::kLbGpuInstructionBytes &&
    gpu::kLbGpuTableParticleStride == gpu::kLbGpuParticleStrideBytes, "the instruction table hash covers the packet layout");

auto builtInOperatorTable() -> const OperatorTable&
{
    static const auto table = []
    {
        auto pack = OperatorPack{gpu::kLbGpuBuiltInPack, gpu::kLbGpuBuiltInTableHash, {}};
        for (const auto& info : gpu::kLbGpuInstructions) pack.operators.emplace_back(info.id, static_cast<std::uint32_t>(info.op));
        return OperatorTable{std::move(pack)};
    }();
    return table;
}

auto operatorTableText(std::uint32_t table) -> std::string
{
    char text[9];
    std::snprintf(text, sizeof(text), "%08x", table);
    return text;
}

auto packetTableHash(std::vector<std::pair<std::string, std::uint32_t>> packs) -> std::uint32_t
{
    std::sort(packs.begin(), packs.end());
    auto hash = 2166136261u;
    for (const auto& [id, table] : packs)
        for (const auto value : id + "=" + operatorTableText(table) + "\n")
            hash = (hash ^ static_cast<std::uint8_t>(value)) * 16777619u;
    return hash;
}

namespace detail {

namespace {

// The packs of one process: written once by the engine, read by every package that is loaded.
struct ProjectState final {
    std::mutex lock;
    std::shared_ptr<const ProjectOperators> operators = std::make_shared<ProjectOperators>();
};

auto projectState() -> ProjectState&
{
    static auto state = ProjectState{};
    return state;
}

} // namespace

auto ProjectOperators::find(std::uint32_t number) const noexcept -> const ProjectOperator*
{
    const auto index = std::size_t{number} - gpu::kLbGpuPackNumbers;
    return number >= gpu::kLbGpuPackNumbers && index < operators.size() ? &operators[index] : nullptr;
}

auto projectOperators() -> std::shared_ptr<const ProjectOperators>
{
    auto& state = projectState();
    const auto guard = std::lock_guard<std::mutex>(state.lock);
    return state.operators;
}

auto resolveOperators(Reader& reader, const json::Value& carrier, const std::string& where, std::vector<std::uint8_t>& packet) -> bool
{
    const auto own = projectOperators();
    return own->packs.empty() ? resolveOperators(reader, carrier, where, packet, builtInOperatorTable())
        : resolveOperators(reader, carrier, where, packet, engineOperatorTable());
}

auto resolveOperators(Reader& reader, const json::Value& carrier, const std::string& where,
    std::vector<std::uint8_t>& packet, const OperatorTable& table) -> bool
{
    if (packet.size() < gpu::kLbGpuPacketHeaderBytes || std::memcmp(packet.data(), "LGPK", 4) != 0)
        return reader.fail(where, "missing LGPK packet header");
    const auto count = std::uint64_t{word(packet.data() + 12)};
    if (packet.size() < gpu::kLbGpuPacketHeaderBytes + count * gpu::kLbGpuInstructionBytes)
        return reader.fail(where, "invalid LGPK layout or stage");

    const auto& packs = carrier["operatorPacks"];
    const auto& operators = carrier["operators"];
    if (!packs.isArray() || packs.size() == 0 || packs.size() > 256 || !operators.isArray() || operators.size() > 65536)
        return reader.fail(where, "a GPU packet needs its operators and operatorPacks lists");
    auto used = std::vector<std::pair<std::string, std::uint32_t>>{};
    for (auto index = std::size_t{}; index < packs.size(); ++index)
    {
        const auto id = std::string(packs.at(index)["id"].string());
        const auto at = path(where + ".operatorPacks", index);
        if (!token(id) || std::any_of(used.begin(), used.end(), [&](const auto& item) { return item.first == id; }))
            return reader.fail(at, "invalid or duplicate node pack id");
        const auto pack = std::find_if(table.begin(), table.end(), [&](const auto& item) { return item.id == id; });
        if (pack == table.end())
            return reader.fail(at, "GPU node pack '" + id + "' is not in this engine's shaders", Result::UnsupportedBinary);
        const auto stored = packs.at(index)["table"].string();
        if (stored != operatorTableText(pack->table))
            return reader.fail(at, "GPU node pack '" + id + "' does not match this engine's shaders (package " +
                std::string(stored.substr(0, 16)) + ", engine " + operatorTableText(pack->table) +
                "): export the effect again with the LIBERA FX version of this plugin", Result::UnsupportedBinary);
        used.emplace_back(id, pack->table);
    }
    if (word(packet.data() + 24) != packetTableHash(used))
        return reader.fail(where, "the packet's instruction table hash does not match its node packs (" + used.front().first +
            (used.size() > 1 ? ", ..." : "") + ")", Result::UnsupportedBinary);

    auto numbers = std::unordered_map<std::uint32_t, std::uint32_t>{};
    for (auto index = std::size_t{}; index < operators.size(); ++index)
    {
        const auto at = path(where + ".operators", index);
        const auto name = operators.at(index)["name"].string();
        auto key = std::int64_t{};
        const auto slash = name.find('/');
        if (!reader.whole(operators.at(index)["op"], 0, 0xffff, key) || slash == std::string_view::npos)
            return reader.fail(at, "expected a number and a full operator name");
        const auto id = name.substr(0, slash);
        if (std::none_of(used.begin(), used.end(), [&](const auto& item) { return item.first == id; }))
            return reader.fail(at, "operator '" + std::string(name.substr(0, 256)) + "' is of a node pack the packet does not declare");
        const auto pack = std::find_if(table.begin(), table.end(), [&](const auto& item) { return item.id == id; });
        const auto entry = std::find_if(pack->operators.begin(), pack->operators.end(),
            [&](const auto& item) { return item.first == name.substr(slash + 1); });
        if (entry == pack->operators.end())
            return reader.fail(at, "unknown GPU operator '" + std::string(name.substr(0, 256)) + "'", Result::UnsupportedBinary);
        if (!numbers.emplace(static_cast<std::uint32_t>(key), entry->second).second) return reader.fail(at, "duplicate operator number");
    }
    for (auto index = std::uint64_t{}; index < count; ++index)
    {
        auto* at = packet.data() + gpu::kLbGpuPacketHeaderBytes + index * gpu::kLbGpuInstructionBytes;
        const auto found = numbers.find(word(at) & 0xffffu);
        if (found == numbers.end())
            return reader.fail(where, "instruction " + std::to_string(index) + " uses operator number " +
                std::to_string(word(at) & 0xffffu) + ", which has no name");
        at[0] = static_cast<std::uint8_t>(found->second);
        at[1] = static_cast<std::uint8_t>(found->second >> 8);
    }
    return true;
}

} // namespace detail

auto setProjectOperators(const char* text, std::size_t length, draw::DescribeError* error) -> Result
{
    auto next = std::make_shared<detail::ProjectOperators>();
    auto reader = detail::Reader{};
    if (text && length != 0)
    {
        auto root = json::Value{};
        auto ok = json::parse(std::string_view(text, length), root) && root.isObject() ? true : reader.fail("table", "expected a JSON object");
        const auto& packs = root["packs"];
        if (ok && (!packs.isArray() || packs.size() == 0 || packs.size() > 256)) ok = reader.fail("table.packs", "expected 1 to 256 packs");
        for (auto index = std::size_t{}; ok && index < packs.size(); ++index)
        {
            const auto at = detail::path("table.packs", index);
            auto pack = OperatorPack{std::string(packs.at(index)["id"].string()), 0, {}};
            const auto hash = packs.at(index)["table"].string();
            const auto parsed = std::from_chars(hash.data(), hash.data() + hash.size(), pack.table, 16);
            if (!detail::token(pack.id) || pack.id == gpu::kLbGpuBuiltInPack || hash.size() != 8 || parsed.ec != std::errc{} || parsed.ptr != hash.data() + 8 ||
                std::any_of(next->packs.begin(), next->packs.end(), [&](const auto& item) { return item.id == pack.id; }))
            {
                ok = reader.fail(at, "invalid or duplicate node pack");
                break;
            }
            const auto& operators = packs.at(index)["operators"];
            if (!operators.isArray()) ok = reader.fail(at + ".operators", "expected a list");
            for (auto k = std::size_t{}; ok && k < operators.size(); ++k)
            {
                const auto where = detail::path(at + ".operators", k);
                const auto id = std::string(operators.at(k)["id"].string());
                auto number = std::int64_t{}, inputs = std::int64_t{};
                // Numbers without a gap, so that the shader's branches and the list cannot disagree on one.
                if (!detail::token(id) || !reader.whole(operators.at(k)["op"], 0, 0xffff, number) || !reader.whole(operators.at(k)["inputs"], 1, 4, inputs) ||
                    number != static_cast<std::int64_t>(gpu::kLbGpuPackNumbers + next->operators.size()) ||
                    std::any_of(pack.operators.begin(), pack.operators.end(), [&](const auto& item) { return item.first == id; }))
                {
                    ok = reader.fail(where, "invalid operator, or a number out of order");
                    break;
                }
                pack.operators.emplace_back(id, static_cast<std::uint32_t>(number));
                next->operators.push_back({static_cast<std::uint32_t>(number), static_cast<std::uint32_t>(inputs), pack.id, pack.table});
            }
            next->packs.push_back(std::move(pack));
        }
        if (!ok)
        {
            if (error) *error = reader.error;
            return reader.error.result;
        }
    }
    auto& state = detail::projectState();
    const auto guard = std::lock_guard<std::mutex>(state.lock);
    state.operators = std::move(next);
    return Result::Ok;
}

auto engineOperatorTable() -> OperatorTable
{
    auto table = builtInOperatorTable();
    const auto own = detail::projectOperators();
    table.insert(table.end(), own->packs.begin(), own->packs.end());
    return table;
}

auto usesProjectOperators(const std::uint8_t* packet, std::size_t size) noexcept -> bool
{
    if (!packet || size < gpu::kLbGpuPacketHeaderBytes) return false;
    const auto count = std::uint64_t{detail::word(packet + 12)};
    if (size < gpu::kLbGpuPacketHeaderBytes + count * gpu::kLbGpuInstructionBytes) return false;
    for (auto index = std::uint64_t{}; index < count; ++index)
        if ((detail::word(packet + gpu::kLbGpuPacketHeaderBytes + index * gpu::kLbGpuInstructionBytes) & 0xffffu) >= gpu::kLbGpuPackNumbers) return true;
    return false;
}

auto resolvePacketOperators(const char* carrier, std::size_t length, std::vector<std::uint8_t>& packet,
    const OperatorTable& table, draw::DescribeError* error) -> Result
{
    auto reader = detail::Reader{};
    auto value = json::Value{};
    auto ok = carrier && json::parse(std::string_view(carrier, length), value) && value.isObject();
    if (!ok) reader.fail("packet", "expected a JSON object");
    ok = ok && detail::resolveOperators(reader, value, "packet", packet, table);
    if (error) *error = reader.error;
    return ok ? Result::Ok : reader.error.result;
}

} // namespace liberafx::gpu_payload
