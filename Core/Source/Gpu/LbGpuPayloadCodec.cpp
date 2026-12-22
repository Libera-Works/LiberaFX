// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): SHA-256, strict Base64, ids, packed words and JSON text.
#include "LbGpuPayloadDetail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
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

void appendString(std::string& out, std::string_view value)
{
    out += '"';
    for (const auto c : value)
    {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += c;
        }
        else if (byte < 0x20)
        {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", byte);
            out += escaped;
        }
        else
        {
            out += c;
        }
    }
    out += '"';
}

void append(std::string& out, const json::Value& value)
{
    switch (value.kind())
    {
    case json::Kind::Null: out += "null"; break;
    case json::Kind::Bool: out += value.boolean() ? "true" : "false"; break;
    case json::Kind::Number:
    {
        char number[32];
        const auto x = value.number();
        if (std::floor(x) == x && std::fabs(x) < 9007199254740992.0) std::snprintf(number, sizeof(number), "%.0f", x);
        else std::snprintf(number, sizeof(number), "%.17g", x);
        out += number;
        break;
    }
    case json::Kind::String: appendString(out, value.string()); break;
    case json::Kind::Array:
    {
        out += '[';
        auto first = true;
        for (const auto& item : value.items())
        {
            if (!first) out += ',';
            first = false;
            append(out, item);
        }
        out += ']';
        break;
    }
    case json::Kind::Object:
    {
        out += '{';
        auto first = true;
        for (const auto& [name, item] : value.members())
        {
            if (!first) out += ',';
            first = false;
            appendString(out, name);
            out += ':';
            append(out, item);
        }
        out += '}';
        break;
    }
    }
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

auto nodeId(const json::Value& value, Id& out) noexcept -> bool
{
    const auto text = value.string();
    return value.isString() && text.size() == 36 && guid(text, out) &&
        std::any_of(out.begin(), out.end(), [](std::uint8_t byte) { return byte != 0; });
}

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

auto base64(const json::Value& value, std::size_t maximumText, std::vector<std::uint8_t>& out) -> bool
{
    const auto encoded = value.string();
    return value.isString() && !encoded.empty() && encoded.size() <= maximumText &&
        decodeBase64(encoded.data(), encoded.size(), out);
}

auto text(const json::Value& value) -> std::string
{
    auto out = std::string{};
    append(out, value);
    return out;
}

auto path(const std::string& base, const char* member) -> std::string
{
    return base.empty() ? std::string(member) : base + "." + member;
}

auto path(const std::string& base, std::size_t index) -> std::string
{
    return base + "[" + std::to_string(index) + "]";
}

auto rows(const json::Value& value, std::size_t count, std::vector<Id>& out) noexcept -> bool
{
    out.clear();
    if (!value.isArray() || value.size() != count) return false;
    for (const auto& row : value.items())
    {
        out.emplace_back();
        if (!nodeId(row, out.back())) return false;
    }
    return true;
}

auto bounds(Reader& reader, const json::Value& item, const std::string& where, std::optional<draw::Bounds>& out) -> bool
{
    out.reset();
    if (item["bounds"].isNull()) return true;
    auto result = draw::Bounds{};
    if (!reader.bounds(item["bounds"], where, result, result)) return false;
    out = result;
    return true;
}

} // namespace liberafx::gpu_payload::detail
