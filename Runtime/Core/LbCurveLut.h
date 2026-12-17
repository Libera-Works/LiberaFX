#pragma once

#include <cstdint>
#include <cstring>

// #270 F-Curve tables (LUT): the CLUT block (Runtime/BYTECODE.md). The editor bakes each F-Curve into 8, 16 or 24 bit
// levels (Gpu/LiberaGpu.Core/GpuCurveTable.cs); the interpreter, the CPU particle batch, the Render Graph batch and the GPU
// interpreter (GpuInterpreterCore.lsl LiberaGpuCurveLut) read them with the same operations, so the bits match on
// every platform: an integer interpolation in 256 steps, an integer round to float, an exact multiply by a power of
// two and one add.
namespace liberafx::vfx_runtime_detail
{
constexpr auto kLbCurveLutRecordSize = std::size_t{32};
constexpr auto kLbCurveLutSubSteps = std::uint32_t{256};
constexpr auto kLbCurveLutMinSamples = std::uint32_t{2};
constexpr auto kLbCurveLutMaxSamples = std::uint32_t{8192};
constexpr auto kLbCurveLutMaxTables = std::uint32_t{100000};
constexpr auto kLbCurveLutMaxWords = std::uint32_t{16u * 1024u * 1024u};
// The Curve instruction's table operand when it evaluates its keys instead.
constexpr auto kLbNoCurveLut = std::uint32_t{0xffffffffu};

// One CLUT record: f32 time min, f32 steps per second, f32 unit (a power of two), f32 bias, u32 samples, u32 bits
// (8, 16 or 24), u32 first pool word, u32 flags (1: one step marker bit per sample follows the levels; a marked sample
// holds its value up to the next sample, a snapped step).
struct CurveLut
{
    float timeMin = 0.0f;
    float stepsPerSecond = 0.0f;
    float unit = 0.0f;
    float bias = 0.0f;
    std::uint32_t samples = 0;
    std::uint32_t bits = 0;
    const std::uint32_t* words = nullptr;
    bool steps = false;
};

inline auto curveLutBitsValid(std::uint32_t bits) noexcept -> bool { return bits == 8 || bits == 16 || bits == 24; }

inline auto curveLutWordCount(std::uint32_t samples, std::uint32_t bits) noexcept -> std::uint32_t
{
    return static_cast<std::uint32_t>((std::uint64_t{samples} * bits + 31u) / 32u);
}

inline auto curveLutWordCount(std::uint32_t samples, std::uint32_t bits, bool steps) noexcept -> std::uint32_t
{
    return curveLutWordCount(samples, bits) + (steps ? (samples + 31u) / 32u : 0u);
}

inline auto curveLutBitsToFloat(std::uint32_t bits) noexcept -> float
{
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

inline auto curveLutFloatBits(float value) noexcept -> std::uint32_t
{
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

inline auto curveLutLevel(const CurveLut& lut, std::uint32_t index) noexcept -> std::uint32_t
{
    const auto bit = index * lut.bits;
    const auto offset = bit & 31u;
    auto value = lut.words[bit >> 5u] >> offset;
    if (offset + lut.bits > 32u) value |= lut.words[(bit >> 5u) + 1u] << (32u - offset);
    return value & ((1u << lut.bits) - 1u);
}

// value rounded to the nearest float, ties to even, with integer operations; exact below 2^24. The top bit comes from
// the converted float's exponent and is corrected by an integer check, so the conversion's own rounding never matters.
inline auto curveLutRoundToFloat(std::uint32_t value) noexcept -> float
{
    if (value < (1u << 24u)) return static_cast<float>(value);
    auto top = static_cast<int>(curveLutFloatBits(static_cast<float>(value)) >> 23u) - 127;
    top = top > 31 ? 31 : top;
    if ((value >> top) == 0u) --top;
    const auto shift = static_cast<std::uint32_t>(top - 23);
    auto mantissa = value >> shift;
    const auto rest = value - (mantissa << shift);
    const auto half = 1u << (shift - 1u);
    if (rest > half || (rest == half && (mantissa & 1u) != 0u)) ++mantissa;
    return static_cast<float>(mantissa) * curveLutBitsToFloat((127u + shift) << 23u);
}

// q = (t - timeMin) * stepsPerSecond clamped to [0, (samples - 1) * 256] (NaN reads 0) and truncated;
// i = min(q / 256, samples - 2); f = q - 256 i (0 when sample i holds and f < 256); bias + round(a (256 - f) + b f) * unit.
inline auto curveLutLookup(const CurveLut& lut, float time) noexcept -> float
{
    auto q = (time - lut.timeMin) * lut.stepsPerSecond;
    q = q >= 0.0f ? q : 0.0f;
    const auto last = static_cast<float>((lut.samples - 1u) * kLbCurveLutSubSteps);
    q = q < last ? q : last;
    const auto steps = static_cast<std::uint32_t>(q);
    auto index = steps / kLbCurveLutSubSteps;
    index = index < lut.samples - 2u ? index : lut.samples - 2u;
    auto fraction = steps - index * kLbCurveLutSubSteps;
    if (lut.steps && fraction < kLbCurveLutSubSteps &&
        ((lut.words[curveLutWordCount(lut.samples, lut.bits) + (index >> 5u)] >> (index & 31u)) & 1u) != 0u)
        fraction = 0u;
    const auto mixed = curveLutLevel(lut, index) * (kLbCurveLutSubSteps - fraction) + curveLutLevel(lut, index + 1u) * fraction;
    return lut.bias + curveLutRoundToFloat(mixed) * lut.unit;
}

// Reads record `index` of a validated CLUT payload (u32 table count, u32 pool words, records, pool).
inline auto readCurveLut(const std::uint8_t* payload, std::uint32_t index) noexcept -> CurveLut
{
    std::uint32_t count = 0;
    std::memcpy(&count, payload, 4);
    const auto* record = payload + 8 + std::size_t{index} * kLbCurveLutRecordSize;
    auto lut = CurveLut{};
    std::uint32_t words[8];
    std::memcpy(words, record, sizeof words);
    lut.timeMin = curveLutBitsToFloat(words[0]);
    lut.stepsPerSecond = curveLutBitsToFloat(words[1]);
    lut.unit = curveLutBitsToFloat(words[2]);
    lut.bias = curveLutBitsToFloat(words[3]);
    lut.samples = words[4];
    lut.bits = words[5];
    lut.steps = words[7] == 1u;
    lut.words = reinterpret_cast<const std::uint32_t*>(payload + 8 + std::size_t{count} * kLbCurveLutRecordSize) + words[6];
    return lut;
}
} // namespace liberafx::vfx_runtime_detail
