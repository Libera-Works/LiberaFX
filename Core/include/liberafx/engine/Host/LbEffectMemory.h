#pragma once

// The graphics memory of one effect (docs/design/limits-and-costs.md, limit effect-gpu-memory): one number for everything that its
// live scopes hold, the same in every engine. The size of a texture is the author's choice and does not count (LbDrawDescription.h).

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace liberafx {

inline constexpr std::uint64_t kLbEffectMemoryBytes = 512ull * 1024 * 1024;

inline auto fitsEffectMemory(std::uint64_t held, std::uint64_t wanted) noexcept -> bool
{
    return held <= kLbEffectMemoryBytes && wanted <= kLbEffectMemoryBytes - held;
}

// What an engine writes into its log when something does not fit. effect: its name; empty when nobody gave one.
inline auto effectMemoryRefusal(std::string_view effect, std::uint64_t held, std::uint64_t wanted) -> std::string
{
    const auto mebibytes = [](std::uint64_t bytes) { return std::to_string(bytes / (1024 * 1024) + (bytes % (1024 * 1024) != 0 ? 1 : 0)); };
    return (effect.empty() ? std::string("The effect") : "The effect '" + std::string(effect) + "'") + " needs " + mebibytes(wanted) + " MiB more graphics memory. It holds " + mebibytes(held) +
        " MiB, and one effect may hold " + mebibytes(kLbEffectMemoryBytes) +
        " MiB. Use smaller grids, lower capacities or fewer instances at once.";
}

// What the live scopes of one effect hold. Owner thread.
class EffectMemory final {
public:
    explicit EffectMemory(std::string effect = {}) : effect_(std::move(effect)) {}
    [[nodiscard]] auto held() const noexcept -> std::uint64_t { return held_; }
    // Empty: there is room for bytes. Otherwise the text for the log.
    [[nodiscard]] auto refusal(std::uint64_t bytes) const -> std::string
    {
        return fitsEffectMemory(held_, bytes) ? std::string{} : effectMemoryRefusal(effect_, held_, bytes);
    }
    void add(std::uint64_t bytes) noexcept { held_ += bytes; }
    void release(std::uint64_t bytes) noexcept { held_ -= std::min(bytes, held_); }

private:
    std::string effect_;
    std::uint64_t held_ = 0;
};

}
