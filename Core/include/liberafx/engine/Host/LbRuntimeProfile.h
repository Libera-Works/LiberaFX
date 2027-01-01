#pragma once

// #109 platform profiles (docs/design/scalability.md): an INI-like text the game team writes per platform. Core
// parses it so Unreal, Unity and Godot share one format; the engines only choose the file. A profile sets limits
// (with optional per-tier caps) and the default quality tier. Missing keys keep the built-in defaults.

#include "liberafx/engine/Host/LbEffectBudget.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

class EffectWorld;
struct EffectWorldOptions;
struct SpawnableHostOptions;

namespace profile {

enum class Limit : std::uint8_t {
    MaxEffects,
    MaxActivePerTemplate,
    MemoryPerTemplateKiB,
    PreparedHostPool,
    MaxCpuParticles,
    MaxGpuParticles,
    FluidMemoryMiB,
    FieldMemoryMiB,
    ConstraintIterations,
    PreparedPoolMemoryMiB, // #153: one budget for all prepared hosts of an engine world's cache
    PreparedPoolIdleTrimSeconds, // #153: automatic shrinking of grown pools after this many idle seconds; unset = off
    BudgetEffects, // #233: live instances a world lets Run (Hidden / Stopped ones do not count)
    SignalValuesPerFrame, // #257: SpawnableHostOptions::valuedSignalFiringsPerFrame, 1 to 65536
    Count
};

inline constexpr std::size_t kLbLimitCount = static_cast<std::size_t>(Limit::Count);
inline constexpr std::size_t kLbTierCount = 5;
inline constexpr std::size_t kLbMaxProfileBytes = 64 * 1024;
inline constexpr std::size_t kLbMaxNameLength = 64;

using Limits = std::array<std::optional<std::uint64_t>, kLbLimitCount>;

/// The key spelling in the file, e.g. "maxCpuParticles".
LIBERA_RUNTIME_CORE_API std::string_view limitKey(Limit limit) noexcept;
/// "Low" … "Cinematic"; empty for an out-of-range tier.
LIBERA_RUNTIME_CORE_API std::string_view tierName(HostQualityTier tier) noexcept;

// #233 a budget group: [budget.<Name>] and [tier.<Tier>.budget.<Name>]; keys effects, cpuParticles, gpuParticles
// (BudgetLimits order). A value is a number (0 included) or "unlimited" (kLbBudgetUnlimited); unset = unlimited.
struct BudgetGroupProfile final {
    std::string name;
    std::array<std::optional<std::uint64_t>, kLbBudgetCostCount> limits{};
    std::array<std::array<std::optional<std::uint64_t>, kLbBudgetCostCount>, kLbTierCount> tiers{};
};

struct RuntimeProfile final {
    std::string name;
    std::optional<HostQualityTier> defaultTier;
    Limits limits{};                          // [limits]
    std::array<Limits, kLbTierCount> tiers{};   // [tier.<Name>] caps on top of [limits]
    std::vector<std::string> warnings;        // unknown sections and keys, with line numbers
    std::vector<BudgetGroupProfile> budgetGroups; // #233, in file order

    /// The limit for a tier: the tier's cap when it sets one, otherwise [limits]; nullopt = built-in default.
    [[nodiscard]] LIBERA_RUNTIME_CORE_API std::optional<std::uint64_t> limit(Limit key, HostQualityTier tier) const noexcept;
};

/// Parses a profile. On failure returns InvalidArgument and sets error to "line N: …". Comments start with ';' or '#'.
LIBERA_RUNTIME_CORE_API Result parse(std::string_view text, RuntimeProfile& out, std::string& error);

/// Writes the profile's limits for a tier into runtime options; keys the profile does not set are left unchanged.
LIBERA_RUNTIME_CORE_API void apply(const RuntimeProfile& profile, HostQualityTier tier, SpawnableHostOptions& options) noexcept;
LIBERA_RUNTIME_CORE_API void apply(const RuntimeProfile& profile, HostQualityTier tier, EffectWorldOptions& options) noexcept;
/// #233: the budget of a tier: world totals (budgetEffects, maxCpuParticles, maxGpuParticles) and the groups.
LIBERA_RUNTIME_CORE_API BudgetTable budget(const RuntimeProfile& profile, HostQualityTier tier);

// #647 the one profile of a running game, whoever brings it: the game itself, or an effect that has one in its settings. The first
// that brings one is its owner. Another text is refused while the owner lives, so the limits do not depend on which effect plays
// last. When the owner is gone its profile stays, until somebody brings another one. On the main thread.
class LIBERA_RUNTIME_CORE_API GameProfile final {
public:
    // by: the owner, a number of the engine; 0: the game itself, which always gets what it says. source: for the message, its file or asset.
    // An empty text takes the profile of this owner away. Ok: it is in force now. Busy: another one is; message says so, or is
    // empty when it has said so before. InvalidArgument: message has the line that is wrong, and nothing has changed.
    Result offer(std::string_view text, std::uint64_t by, std::string_view source, std::string& message);
    void gone(std::uint64_t by) noexcept;
    [[nodiscard]] const RuntimeProfile* get() const noexcept { return set_ ? &profile_ : nullptr; }
    /// Another number whenever get() says something else.
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
    /// known: the tier that the game or the effect has chosen; else the profile's default, else High.
    [[nodiscard]] HostQualityTier tier(std::optional<HostQualityTier> known) const noexcept;

private:
    RuntimeProfile profile_;
    std::string text_, source_;
    std::vector<std::string> told_; // texts that were refused
    std::uint64_t owner_ = 0, revision_ = 0;
    bool set_ = false, orphan_ = false;
};
/// The budget of every tier of the profile for a world, or none, and its maxEffects (of its default tier). False: the budget limits nothing.
LIBERA_RUNTIME_CORE_API bool setBudget(EffectWorld& world, const RuntimeProfile* profile) noexcept;

} // namespace profile
} // namespace liberafx
