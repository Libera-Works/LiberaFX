// JSON values, ids and packed words of the GPU manifest.
#include "LiberaFxGodotGpuManifestDetail.h"
#include "LiberaFxGodotCoordinates.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
using liberafx::gpu::Fluid2DSettings;

auto fail(String& error, const String& detail, Result result) -> Result
{
    error = detail;
    return result;
}

auto text(const Dictionary& dictionary, const char* key) -> String
{
    const auto value = dictionary.get(key, Variant{});
    if (value.get_type() != Variant::STRING) {
        return {};
    }
    return value.operator String();
}

auto number(const Variant& value) -> double
{
    if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return static_cast<double>(value);
}

auto number(const Dictionary& dictionary, const char* key) -> double
{
    return number(dictionary.get(key, Variant{}));
}

auto textKey(const String& name) -> std::string
{
    const auto utf8 = name.utf8();
    return {utf8.get_data(), static_cast<std::size_t>(utf8.length())};
}

auto noNul(const String& value) -> bool
{
    for (auto i = std::int64_t{}; i < value.length(); ++i) {
        if (value[i] == 0) {
            return false;
        }
    }
    return true;
}

auto token(const String& name) -> bool
{
    return !name.is_empty() && name.length() <= 128 && noNul(name);
}

auto object(const Variant& value, Dictionary& out) -> bool
{
    if (value.get_type() != Variant::DICTIONARY) {
        return false;
    }
    out = value;
    return true;
}

auto array(const Dictionary& dictionary, const char* key, Array& out) -> bool
{
    const auto value = dictionary.get(key, Variant{});
    if (value.get_type() != Variant::ARRAY) {
        return false;
    }
    out = value;
    return true;
}

auto parseJson(const Bytes& bytes) -> Variant
{
    return JSON::parse_string(String::utf8(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::int64_t>(bytes.size())));
}

auto hexDigit(char32_t c) -> int
{
    if (c >= '0' && c <= '9') {
        return static_cast<int>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<int>(c - 'a') + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return static_cast<int>(c - 'A') + 10;
    }
    return -1;
}

auto guid(const String& name, std::array<std::uint8_t, 16>& out) -> bool
{
    // Exported node UUIDs are canonical D strings. The kernel ID may also be
    // a .NET N GUID, or an arbitrary named ID (encoded as SHA-256 prefix).
    const auto dashed = name.length() == 36;
    if (!dashed && name.length() != 32) {
        return false;
    }
    auto index = 0;
    for (auto lane = 0; lane < 16; ++lane) {
        if (dashed && (lane == 4 || lane == 6 || lane == 8 || lane == 10)) {
            if (name[index++] != '-') {
                return false;
            }
        }
        const auto high = hexDigit(name[index++]);
        const auto low = hexDigit(name[index++]);
        if (high < 0 || low < 0) {
            return false;
        }
        out[lane] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return true;
}

auto nodeId(const String& value, std::array<std::uint8_t, 16>& out) -> bool
{
    return value.length() == 36 && guid(value, out) &&
        std::any_of(out.begin(), out.end(), [](auto byte) { return byte != 0; });
}

auto word(const std::uint8_t* bytes) -> std::uint32_t
{
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
        (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

auto floatWord(const std::uint8_t* bytes) -> float
{
    const auto bits = word(bytes);
    auto value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void putWord(std::uint8_t* bytes, std::uint32_t value)
{
    for (auto i = 0u; i < 4u; ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (i * 8));
    }
}

void putFloat(std::uint8_t* bytes, float value)
{
    auto bits = std::uint32_t{};
    std::memcpy(&bits, &value, sizeof(value));
    putWord(bytes, bits);
}

auto isFloat(std::uint32_t type) -> bool
{ return type == 0 || (type >= 4 && type <= 6); }

auto lanes(std::uint32_t type) -> std::uint32_t
{ return type >= 4 ? type - 2 : 1; }

} // namespace liberafx::godot_adapter::gpu_detail
