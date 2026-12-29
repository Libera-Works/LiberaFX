// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): SHA-256, strict Base64, ids, packed words, and the records
// of an LFGE block that every draw has: target, bounds, materials and inputs.
#include "LbGpuPayloadDetail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace liberafx::gpu_payload {

namespace gpu_payload_codec_detail {

// FIPS 180-4 SHA-256.
class Sha256 final {
public:
    void update(const std::uint8_t* bytes, std::size_t count) noexcept
    {
        for (auto index = std::size_t{}; index < count; ++index)
        {
            block_[used_++] = bytes[index];
            if (used_ == 64)
            {
                compress();
                used_ = 0;
            }
        }
        length_ += static_cast<std::uint64_t>(count) * 8u;
    }

    auto finish() noexcept -> std::array<std::uint8_t, 32>
    {
        const auto bits = length_;
        const std::uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (used_ != 56) update(&zero, 1);
        std::uint8_t size[8];
        for (auto index = 0; index < 8; ++index) size[index] = static_cast<std::uint8_t>(bits >> (56 - index * 8));
        update(size, 8);
        auto digest = std::array<std::uint8_t, 32>{};
        for (auto index = 0; index < 32; ++index)
            digest[static_cast<std::size_t>(index)] = static_cast<std::uint8_t>(state_[index / 4] >> (24 - (index % 4) * 8));
        return digest;
    }

private:
    static auto rotate(std::uint32_t value, int count) noexcept -> std::uint32_t
    {
        return (value >> count) | (value << (32 - count));
    }

    void compress() noexcept
    {
        static constexpr std::uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (auto index = 0; index < 16; ++index)
            w[index] = std::uint32_t{block_[index * 4]} << 24 | std::uint32_t{block_[index * 4 + 1]} << 16 |
                std::uint32_t{block_[index * 4 + 2]} << 8 | std::uint32_t{block_[index * 4 + 3]};
        for (auto index = 16; index < 64; ++index)
        {
            const auto s0 = rotate(w[index - 15], 7) ^ rotate(w[index - 15], 18) ^ (w[index - 15] >> 3);
            const auto s1 = rotate(w[index - 2], 17) ^ rotate(w[index - 2], 19) ^ (w[index - 2] >> 10);
            w[index] = w[index - 16] + s0 + w[index - 7] + s1;
        }
        auto a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        auto e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (auto index = 0; index < 64; ++index)
        {
            const auto t1 = h + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) + ((e & f) ^ (~e & g)) + k[index] + w[index];
            const auto t2 = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::uint32_t state_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::uint8_t block_[64]{};
    std::size_t used_ = 0;
    std::uint64_t length_ = 0;
};

auto hexDigit(char c) noexcept -> int
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// 36-character dashed (8-4-4-4-12) or 32-digit GUID text.
auto guid(std::string_view text, Id& out) noexcept -> bool
{
    const auto dashed = text.size() == 36;
    if (!dashed && text.size() != 32) return false;
    auto position = std::size_t{};
    for (auto lane = 0; lane < 16; ++lane)
    {
        if (dashed && (lane == 4 || lane == 6 || lane == 8 || lane == 10) && text[position++] != '-') return false;
        const auto high = hexDigit(text[position++]);
        const auto low = hexDigit(text[position++]);
        if (high < 0 || low < 0) return false;
        out[static_cast<std::size_t>(lane)] = static_cast<std::uint8_t>(high << 4 | low);
    }
    return true;
}

auto base64Value(char c) noexcept -> int
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

} // namespace gpu_payload_codec_detail
using namespace gpu_payload_codec_detail;

auto sha256Hex(const std::uint8_t* bytes, std::size_t byteCount) -> std::string
{
    auto hash = Sha256{};
    if (bytes) hash.update(bytes, byteCount);
    const auto digest = hash.finish();
    static constexpr char digits[] = "0123456789abcdef";
    auto out = std::string{};
    out.reserve(64);
    for (const auto byte : digest)
    {
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

auto decodeBase64(const char* text, std::size_t length, std::vector<std::uint8_t>& out) -> bool
{
    out.clear();
    if (!text || length == 0 || length % 4 != 0) return false;
    out.reserve(length / 4 * 3);
    for (auto index = std::size_t{}; index < length; index += 4)
    {
        const auto last = index + 4 == length;
        int v[4]{};
        auto padding = 0;
        for (auto k = 0; k < 4; ++k)
        {
            const auto c = text[index + static_cast<std::size_t>(k)];
            if (c == '=' && last && k >= 2)
            {
                ++padding;
                continue;
            }
            if (padding || (v[k] = base64Value(c)) < 0) return false;
        }
        // Canonical: the bits a padded group drops are zero.
        if ((padding == 1 && (v[2] & 3) != 0) || (padding == 2 && (v[1] & 15) != 0)) return false;
        const auto bits = static_cast<std::uint32_t>(v[0] << 18 | v[1] << 12 | v[2] << 6 | v[3]);
        out.push_back(static_cast<std::uint8_t>(bits >> 16));
        if (padding < 2) out.push_back(static_cast<std::uint8_t>(bits >> 8));
        if (padding < 1) out.push_back(static_cast<std::uint8_t>(bits));
    }
    return true;
}

auto kernelKey(const std::string& kernelId) -> Id
{
    auto key = Id{};
    if (guid(kernelId, key)) return key;
    const auto digest = sha256Hex(reinterpret_cast<const std::uint8_t*>(kernelId.data()), kernelId.size());
    for (auto lane = 0u; lane < 16u; ++lane)
        key[lane] = static_cast<std::uint8_t>(hexDigit(digest[lane * 2]) << 4 | hexDigit(digest[lane * 2 + 1]));
    return key;
}

} // namespace liberafx::gpu_payload

namespace liberafx::gpu_payload::detail {

auto word(const std::uint8_t* bytes) noexcept -> std::uint32_t
{
    return std::uint32_t{bytes[0]} | std::uint32_t{bytes[1]} << 8 | std::uint32_t{bytes[2]} << 16 | std::uint32_t{bytes[3]} << 24;
}

auto floatWord(const std::uint8_t* bytes) noexcept -> float
{
    const auto bits = word(bytes);
    auto value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

auto isId(const Id& id) noexcept -> bool
{
    return std::any_of(id.begin(), id.end(), [](std::uint8_t byte) { return byte != 0; });
}

auto nodeId(std::string_view text, Id& out) noexcept -> bool { return text.size() == 36 && guid(text, out) && isId(out); }

auto token(std::string_view text) noexcept -> bool
{
    return !text.empty() && text.size() <= 128 && text.find('\0') == std::string_view::npos;
}

auto identity(std::string_view text) noexcept -> bool
{
    return !text.empty() && text.size() <= kLbMaxIdentityBytes && text.find('\0') == std::string_view::npos;
}

auto tag(std::string_view text) noexcept -> bool
{
    return !text.empty() && text.size() <= kLbMaxTagBytes && text.find('\0') == std::string_view::npos;
}

auto path(const std::string& base, const char* member) -> std::string
{
    return base.empty() ? std::string(member) : base + "." + member;
}

auto path(const std::string& base, std::size_t index) -> std::string
{
    return base + "[" + std::to_string(index) + "]";
}

auto target(const BlockReader& in, blocks::Rows<blocks::GpuTargetRecord> row, const std::string& where, draw::Target& out) -> bool
{
    out = {};
    const auto* record = in.row(row);
    if (!record) return true; // no target: the framebuffer, Sort Group 0, order 0
    const auto path = where + ".target";
    const auto& groups = in.reader.sortGroups;
    out.kind = static_cast<draw::TargetKind>(record->kind);
    if (out.kind == draw::TargetKind::RenderTexture)
    {
        out.slot = in.string(record->slot);
        if (out.slot.empty()) return in.fail(path, "a renderTexture target names its slot");
        out.blend = static_cast<draw::SlotBlend>(record->blend);
    }
    else
    {
        if (!within(record->group, -1, 15)) return in.fail(path, "group must be 0..15");
        out.group = static_cast<std::uint32_t>(std::max(record->group, 0));
        if (out.group > 0 && out.group >= groups.size()) return in.fail(path, "group names a missing Sort Group");
        out.globalOrder = out.group < groups.size() ? groups[out.group] : 0;
    }
    if (!whole(record->order, 0, draw::kLbMaxOrder, out.order)) return in.fail(path, "order must be 0..2^20");
    if (record->levels != levels::kLbNoLevels && (record->levels < 0 || static_cast<std::size_t>(record->levels) >= in.reader.levelEntries))
        return in.fail(path, "levels names a missing drawLevels entry");
    out.levels = record->levels;
    return true;
}

auto bounds(const BlockReader& in, blocks::Rows<blocks::GpuBoundsRecord> row, const std::string& where, std::optional<draw::Bounds>& out) -> bool
{
    out.reset();
    const auto* record = in.row(row);
    if (!record) return true;
    const auto path = where + ".bounds";
    if (!within(record->padding, 0.0, draw::kLbMaxBoundsPadding)) return in.fail(path, "padding must be 0..1e6");
    for (auto lane = 0u; lane < 3u; ++lane)
    {
        if (std::fabs(record->center[lane]) > draw::kLbMaxBoundsLane) return in.fail(path, "center must be 3 numbers within ±1e7");
        if (!within(record->extent[lane], 0.0, draw::kLbMaxBoundsLane)) return in.fail(path, "extent must be 3 numbers in 0..1e7");
    }
    out = draw::Bounds{static_cast<draw::BoundsMode>(record->mode), record->padding, record->center, record->extent};
    return true;
}

namespace gpu_payload_codec_detail {

auto input(const BlockReader& in, const blocks::GpuInputRecord& record, const std::string& path, draw::Input& out) -> bool
{
    out.id = in.string(record.id);
    if (out.id.empty() || !whole(record.width, 1, 4, out.width)) return in.fail(path, "an input needs an id and width 1..4");
    if (record.sourceComponent > 3 || record.sourceComponent + out.width > 4) return in.fail(path, "sourceComponent + width must be at most 4");
    out.sourceComponent = record.sourceComponent;
    out.source = optionalId(record.sourceNodeId);
    std::copy_n(record.defaults.begin(), out.width, out.defaults.begin());
    const auto* parameter = in.row(record.materialParameter);
    if (!parameter) return true;
    auto result = draw::MaterialParameter{in.string(parameter->name),
        parameter->kind == blocks::GpuParameterKind::None ? out.width > 1 : parameter->kind == blocks::GpuParameterKind::Vector,
        parameter->slot, parameter->association, parameter->index};
    if (result.name.empty() || !within(result.slot, 0, 255) || !within(result.association, 0, 2) || !within(result.index, -1, 255))
        return in.fail(path + ".materialParameter", "needs a name, slot 0..255, association 0..2 and index -1..255");
    out.parameter = std::move(result);
    return true;
}

} // namespace gpu_payload_codec_detail

auto resources(const BlockReader& in, blocks::Rows<blocks::GpuMaterialRecord> materialRows, blocks::Rows<blocks::GpuTextureRecord> textureRows,
    blocks::Rows<blocks::GpuInputRecord> inputRows, const std::string& where, std::vector<draw::MaterialSlot>& materials,
    std::vector<draw::Texture>& textures, std::vector<draw::Input>& inputs) -> bool
{
    materials.clear();
    textures.clear();
    inputs.clear();
    for (const auto& record : in.rows(materialRows))
    {
        if (!within(record.slot, 0, 255)) return in.fail(where + ".materials", "each entry needs slot 0..255 and a path");
        materials.push_back({record.slot, in.string(record.path)});
    }
    for (const auto& record : in.rows(textureRows))
    {
        if (in.text(record.name).empty() || !within(record.slot, 0, 255) || !within(record.association, 0, 2) || !within(record.index, -1, 255))
            return in.fail(where + ".textures", "each entry needs a name, slot 0..255, association 0..2 and index -1..255");
        textures.push_back({in.string(record.name), record.slot, in.string(record.path), record.association, record.index});
    }
    const auto list = in.rows(inputRows);
    inputs.resize(list.size());
    for (auto index = std::size_t{}; index < list.size(); ++index)
        if (!gpu_payload_codec_detail::input(in, list[index], path(where + ".inputs", index), inputs[index])) return false;
    return true;
}

auto packetNames(const BlockReader& in, blocks::Rows<blocks::GpuOperatorRecord> operators, blocks::Rows<blocks::GpuOperatorPackRecord> packs) -> PacketNames
{
    auto names = PacketNames{};
    names.operators.reserve(operators.count);
    for (const auto& record : in.rows(operators)) names.operators.push_back({record.op, in.text(record.name)});
    names.packs.reserve(packs.count);
    for (const auto& record : in.rows(packs))
        names.packs.push_back({in.text(record.id), in.text(record.table), in.text(record.version), in.text(record.source)});
    return names;
}

auto graphSource(const BlockReader& in, const blocks::GpuRenderGraphRecord& record) -> GraphSource
{
    const auto packet = in.block.data(record.packet);
    auto graph = GraphSource{{packet.begin(), packet.end()}, record.stride, {}, packetNames(in, record.operators, record.operatorPacks)};
    for (const auto& output : in.rows(record.outputs)) graph.outputs.push_back({in.text(output.id), output.offset, output.width});
    return graph;
}

} // namespace liberafx::gpu_payload::detail
