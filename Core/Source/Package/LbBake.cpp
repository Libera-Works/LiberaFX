#include "LbBake.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::bake {
namespace bake_detail {

template <typename T> T load(const std::uint8_t* at) noexcept
{
    T value;
    std::memcpy(&value, at, sizeof(T));
    return value;
}
template <typename T> void store(std::vector<std::uint8_t>& out, T value)
{
    const auto at = out.size();
    out.resize(at + sizeof(T));
    std::memcpy(out.data() + at, &value, sizeof(T));
}

float halfToFloat(std::uint16_t h) noexcept
{
    const auto sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
    auto exponent = static_cast<std::int32_t>((h >> 10) & 0x1f);
    auto mantissa = static_cast<std::uint32_t>(h & 0x3ffu);
    std::uint32_t bits;
    if (exponent == 0)
    {
        if (mantissa == 0) bits = sign;
        else
        {
            exponent = 1;
            while ((mantissa & 0x400u) == 0) { mantissa <<= 1; --exponent; }
            mantissa &= 0x3ffu;
            bits = sign | static_cast<std::uint32_t>(exponent + 112) << 23 | mantissa << 13;
        }
    }
    else if (exponent == 31) bits = sign | 0x7f800000u | mantissa << 13;
    else bits = sign | static_cast<std::uint32_t>(exponent + 112) << 23 | mantissa << 13;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool validHeader(const Header& h) noexcept
{
    const auto kind = static_cast<std::uint32_t>(h.kind);
    if (kind < 1 || kind > 5 || static_cast<std::uint32_t>(h.format) > 2) return false;
    const auto animation = h.kind == Kind::VertexAnimation;
    if (animation != (h.format == ValueFormat::Unorm16)) return false;
    if (animation)
    {
        // Four numbers a texel, the texels of a frame along x (bake.md, section 2.2).
        if (h.channels != 4 || h.dims[1] != 1 || h.dims[2] != 1 || h.semantics != std::array<std::uint8_t, 4>{} || h.maxDistance != 0)
            return false;
    }
    else if (h.kind == Kind::PointSet)
    {
        // A fixed layout: semantics 0, one frame, the points along x.
        if (h.channels != kLbPointChannels || h.frames != 1 || h.dims[1] != 1 || h.dims[2] != 1 || h.semantics != std::array<std::uint8_t, 4>{})
            return false;
    }
    else if (h.channels < 1 || h.channels > 4) return false;
    for (auto axis : h.dims)
        if (axis < 1 || (h.kind != Kind::PointSet && !animation && axis > kLbMaxAxis)) return false;
    if (h.cellsPerFrame() > kLbMaxCells || h.frames < 1 || h.frames > kLbMaxFrames) return false;
    if (!std::isfinite(h.frameRate) || h.frameRate < 0 || (h.frames > 1 && h.frameRate <= 0)) return false;
    for (auto k = 0; k < 3; ++k)
        if (!std::isfinite(h.boxMin[k]) || !std::isfinite(h.boxSize[k]) || h.boxSize[k] < 0 || std::abs(h.boxMin[k]) > 1e7 ||
            h.boxSize[k] > 1e7) return false;
    if (!std::isfinite(h.maxDistance) || h.maxDistance < 0) return false;
    for (auto c = std::min(h.channels, 4u); c < 4; ++c)
        if (h.semantics[c] != 0) return false;
    for (auto c = 0u; c < std::min(h.channels, 4u); ++c)
        if (h.semantics[c] > 7) return false;
    return true;
}

// Letters, digits and _, not starting with a digit: the names of user columns (#107).
bool validColumnName(const std::string& name) noexcept
{
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    return !name.empty() && name.size() <= kLbMaxPointColumnName && letter(name[0]) &&
        std::all_of(name.begin(), name.end(), [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

bool knownColumn(const std::vector<PointColumn>& columns, const std::string& name) noexcept
{
    return std::any_of(columns.begin(), columns.end(), [&](const PointColumn& column) { return column.name == name; });
}

// u32 column count, then per column u32 name length, the name, u32 width, width floats a point. The block ends the file.
bool readColumns(const std::uint8_t* at, std::uint64_t left, std::uint32_t points, std::vector<PointColumn>& out)
{
    if (left < 4) return false;
    const auto count = load<std::uint32_t>(at);
    at += 4;
    left -= 4;
    if (count > kLbMaxPointColumns) return false;
    for (auto index = 0u; index < count; ++index)
    {
        if (left < 4) return false;
        const auto length = load<std::uint32_t>(at);
        if (length == 0 || length > kLbMaxPointColumnName || left < 8 + std::uint64_t{length}) return false;
        auto column = PointColumn{};
        column.name.assign(reinterpret_cast<const char*>(at + 4), length);
        column.width = load<std::uint32_t>(at + 4 + length);
        at += 8 + length;
        left -= 8 + length;
        if (!validColumnName(column.name) || knownColumn(out, column.name) || column.width < 1 || column.width > 4) return false;
        // Compared with what is there before anything of that size is allocated.
        const auto values = std::uint64_t{points} * column.width;
        if (left < values * 4) return false;
        column.values.resize(static_cast<std::size_t>(values));
        std::memcpy(column.values.data(), at, static_cast<std::size_t>(values * 4));
        if (!std::all_of(column.values.begin(), column.values.end(), [](float value) { return std::isfinite(value); })) return false;
        at += values * 4;
        left -= values * 4;
        out.push_back(std::move(column));
    }
    return left == 0;
}

void storeHeader(const Header& h, std::uint64_t payload, std::vector<std::uint8_t>& out)
{
    out.clear();
    out.reserve(kLbHeaderBytes + static_cast<std::size_t>(payload));
    out.insert(out.end(), {'L', 'F', 'B', 'K'});
    store(out, kLbVersion);
    store(out, static_cast<std::uint32_t>(h.kind));
    store(out, h.channels);
    store(out, static_cast<std::uint32_t>(h.format));
    for (auto axis : h.dims) store(out, axis);
    store(out, h.frames);
    store(out, h.frameRate);
    store(out, h.loop ? 1u : 0u);
    out.insert(out.end(), h.semantics.begin(), h.semantics.end());
    for (auto v : h.boxMin) store(out, v);
    for (auto v : h.boxSize) store(out, v);
    store(out, h.maxDistance);
    out.insert(out.end(), h.sourceHash.begin(), h.sourceHash.end());
    store(out, payload);
}

} // namespace bake_detail
using namespace bake_detail;

auto readHeader(const std::uint8_t* bytes, std::size_t count, Header& out, std::uint64_t& payload) -> Result
{
    if (!bytes || count < kLbHeaderBytes || std::memcmp(bytes, "LFBK", 4) != 0 || load<std::uint32_t>(bytes + 4) != kLbVersion)
        return Result::InvalidBinary;
    auto h = Header{};
    h.kind = static_cast<Kind>(load<std::uint32_t>(bytes + 8));
    h.channels = load<std::uint32_t>(bytes + 12);
    h.format = static_cast<ValueFormat>(load<std::uint32_t>(bytes + 16));
    for (auto k = 0; k < 3; ++k) h.dims[k] = load<std::uint32_t>(bytes + 20 + 4 * k);
    h.frames = load<std::uint32_t>(bytes + 32);
    h.frameRate = load<float>(bytes + 36);
    const auto flags = load<std::uint32_t>(bytes + 40);
    if ((flags & ~1u) != 0) return Result::InvalidBinary;
    h.loop = (flags & 1u) != 0;
    std::memcpy(h.semantics.data(), bytes + 44, 4);
    for (auto k = 0; k < 3; ++k)
    {
        h.boxMin[k] = load<double>(bytes + 48 + 8 * k);
        h.boxSize[k] = load<double>(bytes + 72 + 8 * k);
    }
    h.maxDistance = load<double>(bytes + 96);
    std::memcpy(h.sourceHash.data(), bytes + 104, 32);
    if (!validHeader(h)) return Result::InvalidBinary;
    payload = load<std::uint64_t>(bytes + 136);
    out = h;
    return Result::Ok;
}

auto writeHeader(const Header& header, std::uint64_t payload, std::vector<std::uint8_t>& out) -> Result
{
    if (!validHeader(header) || payload > kLbMaxPayload) return Result::InvalidArgument;
    storeHeader(header, payload, out);
    return Result::Ok;
}

auto read(const std::uint8_t* bytes, std::size_t count, Data& out) -> Result
{
    auto h = Header{};
    auto payload = std::uint64_t{};
    if (const auto result = readHeader(bytes, count, h, payload); result != Result::Ok) return result;
    if (h.kind == Kind::VertexAnimation) return Result::InvalidBinary; // LbVertexAnimation.h reads it
    const auto values = h.valuesPerFrame() * h.frames;
    const auto width = h.format == ValueFormat::Float32 ? 4u : 2u;
    if (payload > kLbMaxPayload || payload != values * width || count - kLbHeaderBytes < payload) return Result::InvalidBinary;
    auto tail = count - kLbHeaderBytes - payload;
    out.primitive = Primitive::Points;
    out.indices.clear();
    out.columns.clear();
    if (h.kind == Kind::PointSet)
    {
        // u32 primitive kind, u32 index count, the indices (each below the point count), then the named columns.
        if (tail < 8) return Result::InvalidBinary;
        const auto* at = bytes + kLbHeaderBytes + payload;
        const auto primitive = load<std::uint32_t>(at);
        const auto indexCount = load<std::uint32_t>(at + 4);
        if (primitive > 2 || tail < 8 + std::uint64_t{indexCount} * 4 || (primitive == 0 && indexCount != 0) ||
            (primitive == 1 && indexCount % 2 != 0) || (primitive == 2 && indexCount % 3 != 0) || indexCount > 3 * kLbMaxCells)
            return Result::InvalidBinary;
        out.primitive = static_cast<Primitive>(primitive);
        out.indices.resize(indexCount);
        for (std::uint32_t i = 0; i < indexCount; ++i)
        {
            out.indices[i] = load<std::uint32_t>(at + 8 + 4 * i);
            if (out.indices[i] >= h.dims[0]) return Result::InvalidBinary;
        }
        const auto used = 8 + std::uint64_t{indexCount} * 4;
        if (!readColumns(at + used, tail - used, h.dims[0], out.columns)) return Result::InvalidBinary;
        tail = 0;
    }
    if (tail != 0) return Result::InvalidBinary;
    out.header = h;
    out.values.resize(static_cast<std::size_t>(values));
    const auto* at = bytes + kLbHeaderBytes;
    for (std::size_t i = 0; i < out.values.size(); ++i)
    {
        const auto value = width == 4 ? load<float>(at + 4 * i) : halfToFloat(load<std::uint16_t>(at + 2 * i));
        if (!std::isfinite(value)) return Result::InvalidBinary;
        out.values[i] = value;
    }
    return Result::Ok;
}

auto write(const Header& header, const float* values, std::size_t count, std::vector<std::uint8_t>& out) -> Result
{
    auto h = header;
    h.format = ValueFormat::Float32;
    if (!validHeader(h) || h.kind == Kind::PointSet || h.kind == Kind::VertexAnimation || (count && !values) || count != h.valuesPerFrame() * h.frames ||
        count * 4 > kLbMaxPayload) return Result::InvalidArgument;
    for (std::size_t i = 0; i < count; ++i)
        if (!std::isfinite(values[i])) return Result::InvalidArgument;
    storeHeader(h, count * 4, out);
    const auto at = out.size();
    out.resize(at + count * 4);
    if (count) std::memcpy(out.data() + at, values, count * 4);
    return Result::Ok;
}

auto writePoints(const Header& header, const float* values, std::size_t count, Primitive primitive,
    const std::uint32_t* indices, std::size_t indexCount, std::vector<std::uint8_t>& out,
    const std::vector<PointColumn>& columns) -> Result
{
    auto h = header;
    h.kind = Kind::PointSet;
    h.format = ValueFormat::Float32;
    h.channels = kLbPointChannels;
    h.frames = 1;
    h.frameRate = 0;
    h.loop = false;
    h.semantics = {};
    h.dims = {static_cast<std::uint32_t>(count / kLbPointChannels), 1, 1};
    const auto p = static_cast<std::uint32_t>(primitive);
    if (count == 0 || count % kLbPointChannels != 0 || !validHeader(h) || count * 4 > kLbMaxPayload || p > 2 ||
        (indexCount && !indices) || (p == 0 && indexCount) || (p == 1 && indexCount % 2) || (p == 2 && indexCount % 3) ||
        indexCount > 3 * kLbMaxCells) return Result::InvalidArgument;
    for (std::size_t i = 0; i < indexCount; ++i)
        if (indices[i] >= h.dims[0]) return Result::InvalidArgument;
    if (columns.size() > kLbMaxPointColumns) return Result::InvalidArgument;
    for (const auto& column : columns)
        if (!validColumnName(column.name) || column.width < 1 || column.width > 4 ||
            column.values.size() != std::size_t{h.dims[0]} * column.width ||
            std::count_if(columns.begin(), columns.end(), [&](const PointColumn& other) { return other.name == column.name; }) != 1 ||
            !std::all_of(column.values.begin(), column.values.end(), [](float value) { return std::isfinite(value); }))
            return Result::InvalidArgument;
    for (std::size_t i = 0; i < count; ++i)
        if (!std::isfinite(values[i])) return Result::InvalidArgument;
    storeHeader(h, count * 4, out);
    const auto at = out.size();
    out.resize(at + count * 4);
    std::memcpy(out.data() + at, values, count * 4);
    store(out, p);
    store(out, static_cast<std::uint32_t>(indexCount));
    for (std::size_t i = 0; i < indexCount; ++i) store(out, indices[i]);
    store(out, static_cast<std::uint32_t>(columns.size()));
    for (const auto& column : columns)
    {
        store(out, static_cast<std::uint32_t>(column.name.size()));
        out.insert(out.end(), column.name.begin(), column.name.end());
        store(out, column.width);
        const auto start = out.size();
        out.resize(start + column.values.size() * 4);
        std::memcpy(out.data() + start, column.values.data(), column.values.size() * 4);
    }
    return Result::Ok;
}

void frameAt(const Header& header, double time, std::uint32_t& first, std::uint32_t& second, double& blend) noexcept
{
    first = second = 0;
    blend = 0;
    if (header.frames <= 1 || header.frameRate <= 0 || !std::isfinite(time) || time <= 0) return;
    auto position = time * header.frameRate;
    const auto frames = static_cast<double>(header.frames);
    if (header.loop) position = std::fmod(position, frames);
    else if (position >= frames - 1)
    {
        first = second = header.frames - 1;
        return;
    }
    first = static_cast<std::uint32_t>(std::floor(position));
    blend = position - std::floor(position);
    second = header.loop ? (first + 1) % header.frames : first + 1;
}

} // namespace liberafx::bake
