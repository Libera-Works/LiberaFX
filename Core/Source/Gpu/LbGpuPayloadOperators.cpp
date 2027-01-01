// #294 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): the operator names beside a packet. A packet's instruction numbers
// are keys into the operator list beside it; they become the engine's own numbers here, once, at load
// (docs/design/shared-contracts.md 8.6).
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string_view>
#include <unordered_map>

namespace liberafx::gpu_payload {

static_assert(gpu::kLbGpuTableInstructionBytes == gpu::kLbGpuInstructionBytes, "the instruction table hash covers the instruction size");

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

auto operatorCallsHash(std::vector<std::string> calls) -> std::uint32_t
{
    std::sort(calls.begin(), calls.end()); // by operator: a space comes before every character of an id
    auto hash = 2166136261u;
    for (const auto& call : calls)
        for (const auto value : call + "\n")
            hash = (hash ^ static_cast<std::uint8_t>(value)) * 16777619u;
    return hash;
}

auto ribbonMeshNotice(const ScopePayload& scope, bool proceduralMesh) -> std::string
{
    auto most = std::uint64_t{};
    for (const auto& program : scope.programs)
        for (const auto& draw : program.topologyDraws)
            if (draw.material == "builtin:engine-material" || (proceduralMesh && draw.surface()))
                most = std::max(most, std::uint64_t{draw.pointCapacity(program.capacity)} * (draw.crossRibbon ? 2u : 1u));
    constexpr auto kLbQuads = kLbRibbonSurfaceMaxVertices / 6u;
    if (most <= kLbQuads) return {};
    return std::string("A GPU ribbon with ") + (proceduralMesh ? "a material" : "an Engine Material") + " has room for " + std::to_string(most) + " quads, and only the first " + std::to_string(kLbQuads) +
        " are drawn [limit gpu-ribbon-mesh: real constraint]. Lower the Capacity, the Trail points or the Pieces per link.";
}

auto nodePackNotice(const NodePackUse& pack, const std::string& effect) -> std::string
{
    const auto start = "GPU node pack '" + pack.id + "': ";
    return pack.exported == pack.running
        ? start + pack.running + ", changed since the export of '" + effect + "'. It plays with the functions in this game's shaders."
        : start + "this game's shaders have " + pack.running + ", '" + effect + "' was exported with " + pack.exported +
            ". It plays with the functions of " + pack.running + ".";
}

namespace detail {

namespace gpu_payload_operators_detail {

// The packs of one process: written once by the engine, read by every package that is loaded.
struct ProjectState final {
    std::mutex lock;
    std::shared_ptr<const ProjectOperators> operators = std::make_shared<ProjectOperators>();
};

auto projectState() -> ProjectState&
{
    static ProjectState state; // `auto state = ProjectState{}` ends Visual Studio 2022's compiler with C1001 (14.43, 14.44)
    return state;
}

auto hashText(std::string_view text) noexcept -> bool
{
    return text.size() == 8 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

auto versionText(std::string_view text) noexcept -> bool { return token(text) && text.size() <= 64; }

// A pack that a packet declares.
struct Declared final {
    std::string id;
    std::uint32_t table = 0;
    const OperatorPack* pack = nullptr;
    const PacketNames::Pack* entry = nullptr;
    std::string at;
    std::set<std::string> names, calls; // of a project's pack: the operators the packet uses

    auto project() const noexcept -> bool { return id != gpu::kLbGpuBuiltInPack; }
};

// The inputs the packet gives the pack's operators, against the ones the engine's functions have.
auto checkCalls(Reader& reader, Declared& declared) -> bool
{
    if (declared.calls.empty()) return reader.fail(declared.at, "no operator of node pack '" + declared.id + "' is used");
    declared.table = operatorCallsHash({declared.calls.begin(), declared.calls.end()});
    if (declared.entry->table == operatorTableText(declared.table)) return true;
    auto names = std::string{};
    for (const auto& name : declared.names) names += (names.empty() ? "'" : ", '") + declared.id + "/" + name + "'";
    const auto exported = std::string(declared.entry->version);
    const auto& running = declared.pack->version;
    return reader.fail(declared.at, (declared.names.size() > 1 ? "The inputs of one of " : "The inputs of ") + names + " changed: " +
        (exported == running ? "the effect and this game's shaders are both " + running + ", but the pack was changed without a new version"
            : "the effect was exported with pack version " + exported + ", this game's shaders have " + running) +
        ". Export the effect again, or write the shaders again if they are older.", Result::UnsupportedBinary);
}

} // namespace gpu_payload_operators_detail

auto ProjectOperators::find(std::uint32_t number) const noexcept -> const ProjectOperator*
{
    const auto index = std::size_t{number} - gpu::kLbGpuPackNumbers;
    return number >= gpu::kLbGpuPackNumbers && index < operators.size() ? &operators[index] : nullptr;
}

auto projectOperators() -> std::shared_ptr<const ProjectOperators>
{
    auto& state = gpu_payload_operators_detail::projectState();
    const auto guard = std::lock_guard<std::mutex>(state.lock);
    return state.operators;
}

auto resolveOperators(Reader& reader, const PacketNames& given, const std::string& where, std::vector<std::uint8_t>& packet,
    std::vector<NodePackUse>* packs) -> bool
{
    const auto own = projectOperators();
    return own->packs.empty() ? resolveOperators(reader, given, where, packet, builtInOperatorTable(), packs)
        : resolveOperators(reader, given, where, packet, engineOperatorTable(), packs);
}

auto resolveOperators(Reader& reader, const PacketNames& given, const std::string& where,
    std::vector<std::uint8_t>& packet, const OperatorTable& table, std::vector<NodePackUse>* uses) -> bool
{
    using namespace gpu_payload_operators_detail;
    if (packet.size() < gpu::kLbGpuPacketHeaderBytes || std::memcmp(packet.data(), "LGPK", 4) != 0)
        return reader.fail(where, "missing LGPK packet header");
    const auto count = std::uint64_t{word(packet.data() + 12)};
    if (packet.size() < gpu::kLbGpuPacketHeaderBytes + count * gpu::kLbGpuInstructionBytes)
        return reader.fail(where, "invalid LGPK layout or stage");

    const auto& packs = given.packs;
    const auto& operators = given.operators;
    if (packs.empty() || packs.size() > 256 || operators.size() > 65536)
        return reader.fail(where, "a GPU packet needs its operators and operatorPacks lists");
    auto used = std::vector<Declared>{};
    for (auto index = std::size_t{}; index < packs.size(); ++index)
    {
        const auto id = std::string(packs[index].id);
        const auto at = path(where + ".operatorPacks", index);
        if (!token(id) || std::any_of(used.begin(), used.end(), [&](const auto& item) { return item.id == id; }))
            return reader.fail(at, "invalid or duplicate node pack id");
        const auto pack = std::find_if(table.begin(), table.end(), [&](const auto& item) { return item.id == id; });
        used.push_back({id, 0, pack == table.end() ? nullptr : &*pack, &packs[index], at, {}, {}});
        if (used.back().project())
        {
            const auto version = std::string(packs[index].version);
            if (!versionText(version) || !hashText(packs[index].source) || !hashText(packs[index].table))
                return reader.fail(at, "node pack '" + id + "' needs its version, table and source");
            if (!used.back().pack)
                return reader.fail(at, "GPU node pack '" + id + "' " + version + " is not in this game's shaders. Run LiberaFxConverter "
                    "shaders --project with the pack switched on.", Result::UnsupportedBinary);
            continue; // compared below, when the operators that the packet uses are known
        }
        if (!used.back().pack)
            return reader.fail(at, "GPU node pack '" + id + "' is not in this engine's shaders", Result::UnsupportedBinary);
        const auto stored = packs[index].table;
        if (stored != operatorTableText(pack->table))
            return reader.fail(at, "GPU node pack '" + id + "' does not match this engine's shaders (package " +
                std::string(stored.substr(0, 16)) + ", engine " + operatorTableText(pack->table) +
                "): export the effect again with the LIBERA FX version of this plugin", Result::UnsupportedBinary);
        used.back().table = pack->table;
    }

    auto numbers = std::unordered_map<std::uint32_t, std::uint32_t>{};
    for (auto index = std::size_t{}; index < operators.size(); ++index)
    {
        const auto at = path(where + ".operators", index);
        const auto name = operators[index].name;
        const auto slash = name.find('/');
        if (operators[index].number > 0xffff || slash == std::string_view::npos)
            return reader.fail(at, "expected a number and a full operator name");
        const auto id = name.substr(0, slash);
        const auto declared = std::find_if(used.begin(), used.end(), [&](const auto& item) { return item.id == id; });
        if (declared == used.end())
            return reader.fail(at, "operator '" + std::string(name.substr(0, 256)) + "' is of a node pack the packet does not declare");
        const auto* pack = declared->pack;
        const auto entry = std::find_if(pack->operators.begin(), pack->operators.end(),
            [&](const auto& item) { return item.first == name.substr(slash + 1); });
        if (entry == pack->operators.end() && declared->project())
            return reader.fail(at, "GPU node pack '" + declared->id + "' in this game's shaders (" + pack->version + ") has no operator '" +
                std::string(name.substr(slash + 1, 256)) + "'; the effect was exported with " +
                std::string(declared->entry->version) + ".", Result::UnsupportedBinary);
        if (entry == pack->operators.end())
            return reader.fail(at, "unknown GPU operator '" + std::string(name.substr(0, 256)) + "': this engine's plugin is older than the LIBERA FX that exported the effect, or "
                "the operator is gone. Update the plugin or export the effect again", Result::UnsupportedBinary);
        if (!numbers.emplace(operators[index].number, entry->second).second) return reader.fail(at, "duplicate operator number");
        if (!declared->project()) continue;
        declared->names.insert(entry->first);
        declared->calls.insert(pack->calls.at(static_cast<std::size_t>(entry - pack->operators.begin())));
    }
    auto tables = std::vector<std::pair<std::string, std::uint32_t>>{};
    for (auto& declared : used)
    {
        if (declared.project() && !checkCalls(reader, declared)) return false;
        tables.emplace_back(declared.id, declared.table);
    }
    if (word(packet.data() + 24) != packetTableHash(tables))
        return reader.fail(where, "the packet's instruction table hash does not match its node packs (" + used.front().id +
            (used.size() > 1 ? ", ..." : "") + ")", Result::UnsupportedBinary);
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
    for (const auto& declared : used)
        if (uses && declared.project() && std::none_of(uses->begin(), uses->end(), [&](const auto& item) { return item.id == declared.id; }))
            uses->push_back({declared.id, std::string(declared.entry->version), declared.pack->version,
                declared.entry->source != declared.pack->source});
    return true;
}

} // namespace detail

// The block of a project's shader list. False: error says why.
static auto openShaderList(const void* bytes, std::size_t size, blocks::Block& block, draw::DescribeError* error) -> Result
{
    auto message = std::string{};
    const auto fault = block.open(blocks::kLbShaderBlock, static_cast<const std::uint8_t*>(bytes), size, message);
    if (fault == blocks::BlockFault::None) return Result::Ok;
    const auto result = fault == blocks::BlockFault::Unsupported ? Result::UnsupportedBinary : Result::InvalidBinary;
    if (error) *error = {result, std::move(message)};
    return result;
}

auto readProjectShaders(const void* bytes, std::size_t size, ProjectShaders& out, draw::DescribeError* error) -> Result
{
    out = {};
    auto block = blocks::Block{};
    if (const auto result = openShaderList(bytes, size, block, error); result != Result::Ok) return result;
    const auto& list = block.table<blocks::ShaderListRecord>()[0];
    const auto simulate = block.data(list.simulate);
    out.shipped = block.text(list.shipped);
    out.table = block.text(list.table);
    out.simulate.assign(reinterpret_cast<const char*>(simulate.data()), simulate.size());
    for (const auto& file : block.rows(list.files)) out.files.emplace_back(block.text(file.path));
    return Result::Ok;
}

auto setProjectOperators(const void* bytes, std::size_t size, draw::DescribeError* error) -> Result
{
    namespace names = detail::gpu_payload_operators_detail;
    auto next = std::make_shared<detail::ProjectOperators>();
    if (bytes && size != 0)
    {
        auto block = blocks::Block{};
        if (const auto result = openShaderList(bytes, size, block, error); result != Result::Ok) return result;
        const auto fail = [&](const std::string& what) {
            if (error) *error = {Result::InvalidBinary, "The project's shader list is damaged: " + what + "."};
            return Result::InvalidBinary;
        };
        const auto packs = block.rows(block.table<blocks::ShaderListRecord>()[0].packs);
        if (packs.empty()) return fail("it has no node pack");
        for (const auto& from : packs)
        {
            auto pack = OperatorPack{};
            pack.id = block.text(from.id);
            pack.version = block.text(from.version);
            pack.source = block.text(from.source);
            if (!detail::token(pack.id) || pack.id == gpu::kLbGpuBuiltInPack || !names::versionText(pack.version) || !names::hashText(pack.source) ||
                std::any_of(next->packs.begin(), next->packs.end(), [&](const auto& item) { return item.id == pack.id; }))
                return fail("invalid or duplicate node pack '" + pack.id + "'");
            for (const auto& item : block.rows(from.operators))
            {
                const auto id = std::string(block.text(item.id));
                const auto inputs = block.rows(item.inputs);
                auto call = id + (item.typePolicy == blocks::ShaderListPolicy::FloatUnary ? " FloatUnary" : " FloatBroadcast");
                auto valid = detail::token(id) && !inputs.empty();
                for (const auto& input : inputs)
                {
                    const auto name = std::string(block.text(input.id));
                    valid = valid && detail::token(name);
                    call += " " + name + ":Float"; // the one type there is
                }
                // Numbers without a gap, so that the shader's branches and the list cannot disagree on one.
                if (!valid || item.op != gpu::kLbGpuPackNumbers + next->operators.size() || item.op > 0xffff ||
                    std::any_of(pack.operators.begin(), pack.operators.end(), [&](const auto& other) { return other.first == id; }))
                    return fail("invalid operator '" + pack.id + "/" + id + "', or a number out of order");
                pack.operators.emplace_back(id, item.op);
                next->operators.push_back({item.op, static_cast<std::uint32_t>(inputs.size()), pack.id, call});
                pack.calls.push_back(std::move(call));
            }
            next->packs.push_back(std::move(pack));
        }
    }
    auto& state = detail::gpu_payload_operators_detail::projectState();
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

auto resolvePacketOperators(const PacketNames& names, std::vector<std::uint8_t>& packet, const OperatorTable& table,
    draw::DescribeError* error) -> Result
{
    auto reader = detail::Reader{};
    const auto ok = detail::resolveOperators(reader, names, "packet", packet, table);
    if (error) *error = reader.error;
    return ok ? Result::Ok : reader.error.result;
}

} // namespace liberafx::gpu_payload
