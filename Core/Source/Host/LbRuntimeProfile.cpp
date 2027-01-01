#include "liberafx/engine/Host/LbRuntimeProfile.h"

#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"

#include <algorithm>
#include <charconv>
#include <limits>

namespace liberafx::profile {
namespace runtime_profile_detail {

constexpr std::array<std::string_view, kLbLimitCount> kKeys{
    "maxEffects", "maxActivePerTemplate", "memoryPerTemplateKiB", "preparedHostPool", "maxCpuParticles",
    "maxGpuParticles", "fluidMemoryMiB", "fieldMemoryMiB", "constraintIterations", "preparedPoolMemoryMiB",
    "preparedPoolIdleTrimSeconds", "budgetEffects", "signalValuesPerFrame"};
constexpr std::array<std::string_view, kLbBudgetCostCount> kBudgetKeys{"effects", "cpuParticles", "gpuParticles"};
constexpr std::array<std::string_view, kLbTierCount> kTiers{"Low", "Medium", "High", "Ultra", "Cinematic"};

std::string_view trim(std::string_view text) noexcept
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
    return text;
}

// A value ends at an inline comment (" ;" or " #").
std::string_view stripComment(std::string_view text) noexcept
{
    for (std::size_t i = 0; i < text.size(); ++i)
        if ((text[i] == ';' || text[i] == '#') && (i == 0 || text[i - 1] == ' ' || text[i - 1] == '\t'))
            return text.substr(0, i);
    return text;
}

std::optional<std::size_t> tierIndex(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < kLbTierCount; ++i)
        if (kTiers[i] == name) return i;
    return std::nullopt;
}

std::optional<std::size_t> limitIndex(std::string_view key) noexcept
{
    for (std::size_t i = 0; i < kLbLimitCount; ++i)
        if (kKeys[i] == key) return i;
    return std::nullopt;
}

bool validName(std::string_view name) noexcept
{
    if (name.empty() || name.size() > kLbMaxNameLength) return false;
    for (const auto c : name)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ' || c == '.'))
            return false;
    return true;
}

// The most that Core takes for a key. A larger number means this one (#647): no engine has to know it, and no effect stops for it.
std::uint64_t largest(Limit limit) noexcept
{
    switch (limit)
    {
    case Limit::MaxEffects: return kLbMaxWorldEffects;
    case Limit::MaxActivePerTemplate: return kLbMaxInstancesPerGroup;
    case Limit::PreparedHostPool: return kLbMaxPreparedHosts;
    default: return std::numeric_limits<std::uint64_t>::max();
    }
}

std::size_t clampSize(std::uint64_t value) noexcept
{
    return value > std::numeric_limits<std::size_t>::max() ? std::numeric_limits<std::size_t>::max() : static_cast<std::size_t>(value);
}

} // namespace runtime_profile_detail
using namespace runtime_profile_detail;

std::string_view limitKey(Limit limit) noexcept
{
    const auto index = static_cast<std::size_t>(limit);
    return index < kLbLimitCount ? kKeys[index] : std::string_view{};
}

std::string_view tierName(HostQualityTier tier) noexcept
{
    const auto index = static_cast<std::size_t>(tier);
    return index < kLbTierCount ? kTiers[index] : std::string_view{};
}

std::optional<std::uint64_t> RuntimeProfile::limit(Limit key, HostQualityTier tier) const noexcept
{
    const auto k = static_cast<std::size_t>(key);
    const auto t = static_cast<std::size_t>(tier);
    if (k >= kLbLimitCount) return std::nullopt;
    if (t < kLbTierCount && tiers[t][k]) return tiers[t][k];
    return limits[k];
}

Result parse(std::string_view text, RuntimeProfile& out, std::string& error)
{
    out = RuntimeProfile{};
    error.clear();
    if (text.size() > kLbMaxProfileBytes)
    {
        error = "line 0: a profile is at most 64 KiB";
        return Result::InvalidArgument;
    }
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.remove_prefix(3);
    enum class Section { None, Profile, Limits, Tier, Budget, Unknown } section = Section::None;
    std::size_t tier = 0;
    std::size_t group = 0;
    bool groupTier = false; // [tier.X.budget.Name]
    std::size_t lineNumber = 0;
    auto fail = [&](std::string_view message) {
        error = "line " + std::to_string(lineNumber) + ": " + std::string(message);
        out = RuntimeProfile{};
        return Result::InvalidArgument;
    };
    while (!text.empty())
    {
        ++lineNumber;
        const auto end = text.find('\n');
        auto line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[')
        {
            const auto close = line.find(']');
            if (close == std::string_view::npos || !trim(stripComment(line.substr(close + 1))).empty())
                return fail("a section header is [name]");
            const auto name = trim(line.substr(1, close - 1));
            if (name == "profile") section = Section::Profile;
            else if (name == "limits") section = Section::Limits;
            else if (name.substr(0, 7) == "budget." ||
                     (name.substr(0, 5) == "tier." && name.find(".budget.") != std::string_view::npos))
            {
                // #233: [budget.<Name>] or [tier.<Tier>.budget.<Name>].
                auto rest = name;
                groupTier = rest.substr(0, 5) == "tier.";
                if (groupTier)
                {
                    const auto dot = rest.find(".budget.");
                    const auto index = tierIndex(rest.substr(5, dot - 5));
                    if (!index) return fail("budget tier sections are [tier.<Low|Medium|High|Ultra|Cinematic>.budget.<Name>]");
                    tier = *index;
                    rest = rest.substr(dot + 1);
                }
                const auto groupName = rest.substr(7);
                if (!validName(groupName)) return fail("a budget group name uses letters, digits, space, '_', '-' or '.' (up to 64)");
                auto found = std::find_if(out.budgetGroups.begin(), out.budgetGroups.end(),
                                          [&](const BudgetGroupProfile& item) { return item.name == groupName; });
                if (found == out.budgetGroups.end())
                {
                    if (out.budgetGroups.size() >= kLbMaxBudgetGroups) return fail("at most 64 budget groups");
                    out.budgetGroups.push_back({std::string(groupName)});
                    found = std::prev(out.budgetGroups.end());
                }
                group = static_cast<std::size_t>(found - out.budgetGroups.begin());
                section = Section::Budget;
            }
            else if (name.substr(0, 5) == "tier.")
            {
                const auto index = tierIndex(name.substr(5));
                if (!index) return fail("tier sections are [tier.Low], [tier.Medium], [tier.High], [tier.Ultra] or [tier.Cinematic]");
                section = Section::Tier;
                tier = *index;
            }
            else
            {
                section = Section::Unknown;
                out.warnings.push_back("line " + std::to_string(lineNumber) + ": unknown section [" + std::string(name) + "] ignored");
            }
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) return fail("expected key = value");
        const auto key = trim(line.substr(0, equals));
        const auto value = trim(stripComment(line.substr(equals + 1)));
        if (key.empty()) return fail("expected key = value");
        switch (section)
        {
        case Section::None:
            return fail("a key must follow a section such as [profile] or [limits]");
        case Section::Unknown:
            continue;
        case Section::Profile:
            if (key == "name")
            {
                if (!validName(value)) return fail("name uses letters, digits, space, '_', '-' or '.' (up to 64)");
                out.name = std::string(value);
            }
            else if (key == "defaultTier")
            {
                const auto index = tierIndex(value);
                if (!index) return fail("defaultTier is Low, Medium, High, Ultra or Cinematic");
                out.defaultTier = static_cast<HostQualityTier>(*index);
            }
            else
                out.warnings.push_back("line " + std::to_string(lineNumber) + ": unknown key '" + std::string(key) + "' ignored");
            continue;
        case Section::Budget:
        {
            auto index = kBudgetKeys.size();
            for (auto k = std::size_t{}; k < kBudgetKeys.size(); ++k)
                if (kBudgetKeys[k] == key) index = k;
            if (index == kBudgetKeys.size())
            {
                out.warnings.push_back("line " + std::to_string(lineNumber) + ": unknown key '" + std::string(key) + "' ignored");
                continue;
            }
            std::uint64_t number = kLbBudgetUnlimited;
            if (value != "unlimited")
            {
                const auto* last = value.data() + value.size();
                const auto [ptr, ec] = std::from_chars(value.data(), last, number);
                if (value.empty() || ec != std::errc{} || ptr != last || number == kLbBudgetUnlimited)
                    return fail(std::string(key) + " is a whole number or unlimited");
            }
            auto& entry = out.budgetGroups[group];
            (groupTier ? entry.tiers[tier] : entry.limits)[index] = number;
            continue;
        }
        case Section::Limits:
        case Section::Tier:
        {
            const auto index = limitIndex(key);
            if (!index)
            {
                out.warnings.push_back("line " + std::to_string(lineNumber) + ": unknown key '" + std::string(key) + "' ignored");
                continue;
            }
            // #233: the budget keys take "unlimited" (the default when left out) and 0 (a real limit).
            const auto limit = static_cast<Limit>(*index);
            const auto budgetKey = limit == Limit::BudgetEffects || limit == Limit::MaxCpuParticles || limit == Limit::MaxGpuParticles;
            std::uint64_t number = kLbBudgetUnlimited;
            if (!(budgetKey && value == "unlimited"))
            {
                const auto* first = value.data();
                const auto* last = value.data() + value.size();
                const auto [ptr, ec] = std::from_chars(first, last, number);
                if (value.empty() || ec != std::errc{} || ptr != last || (budgetKey && number == kLbBudgetUnlimited))
                    return fail(std::string(key) + (budgetKey ? " is a whole number or unlimited" : " is a whole number"));
            }
            if (static_cast<Limit>(*index) == Limit::SignalValuesPerFrame && (number < 1 || number > kLbMaxValuedSignalFiringsPerFrame))
                return fail("signalValuesPerFrame is 1 to 65536");
            if (static_cast<Limit>(*index) == Limit::ConstraintIterations && (number < 1 || number > 32))
                return fail("constraintIterations is 1 to 32");
            if (number == 0 && !budgetKey)
                return fail(std::string(key) + " must be at least 1");
            if (const auto most = largest(limit); number > most && !budgetKey)
            {
                out.warnings.push_back("line " + std::to_string(lineNumber) + ": " + std::string(key) + " is at most " + std::to_string(most) + ", which is used");
                number = most;
            }
            (section == Section::Limits ? out.limits : out.tiers[tier])[*index] = number;
            continue;
        }
        }
    }
    return Result::Ok;
}

void apply(const RuntimeProfile& profile, HostQualityTier tier, SpawnableHostOptions& options) noexcept
{
    if (const auto value = profile.limit(Limit::MaxActivePerTemplate, tier)) options.maxActivePerTemplate = clampSize(*value);
    if (const auto value = profile.limit(Limit::MemoryPerTemplateKiB, tier))
        options.memoryBudgetBytesPerTemplate = clampSize(*value > std::numeric_limits<std::uint64_t>::max() / 1024 ? std::numeric_limits<std::uint64_t>::max() : *value * 1024);
    if (const auto value = profile.limit(Limit::SignalValuesPerFrame, tier))
        options.valuedSignalFiringsPerFrame = static_cast<std::uint32_t>(*value); // #257, parsed as 1 to 65536
}

void apply(const RuntimeProfile& profile, HostQualityTier tier, EffectWorldOptions& options) noexcept
{
    if (const auto value = profile.limit(Limit::MaxEffects, tier)) options.maximumEffects = clampSize(*value);
}

BudgetTable budget(const RuntimeProfile& profile, HostQualityTier tier)
{
    auto table = BudgetTable{};
    const auto value = [&](Limit key) { return profile.limit(key, tier).value_or(kLbBudgetUnlimited); };
    table.world = {value(Limit::BudgetEffects), value(Limit::MaxCpuParticles), value(Limit::MaxGpuParticles)};
    const auto t = static_cast<std::size_t>(tier);
    for (const auto& group : profile.budgetGroups)
    {
        auto limits = BudgetLimits{};
        for (auto k = std::size_t{}; k < kLbBudgetCostCount; ++k)
        {
            const auto& capped = t < kLbTierCount ? group.tiers[t][k] : std::optional<std::uint64_t>{};
            limits[k] = capped ? *capped : group.limits[k].value_or(kLbBudgetUnlimited);
        }
        table.groups.push_back({group.name, limits});
    }
    return table;
}

Result GameProfile::offer(std::string_view text, std::uint64_t by, std::string_view source, std::string& message)
{
    message.clear();
    const auto mine = by == 0 || owner_ == by || orphan_ || !set_;
    if (text.empty())
    {
        if (!set_ || (by != 0 && owner_ != by)) return Result::Ok;
        profile_ = {};
        text_.clear();
        set_ = orphan_ = false;
        ++revision_;
        return Result::Ok;
    }
    if (set_ && text == text_)
    {
        if (orphan_ || by == 0)
        {
            owner_ = by;
            orphan_ = false;
        }
        return Result::Ok;
    }
    if (!mine)
    {
        if (std::find(told_.begin(), told_.end(), text) != told_.end()) return Result::Busy;
        told_.emplace_back(text);
        message = "LIBERA FX: the platform profile " + std::string(source) + " is not used, because the game plays with " + source_ +
            ". A game has one profile, for all effects: give them all the same one.";
        return Result::Busy;
    }
    auto parsed = RuntimeProfile{};
    if (const auto result = parse(text, parsed, message); result != Result::Ok)
    {
        message = "LIBERA FX profile " + std::string(source) + ": " + message;
        return result;
    }
    profile_ = std::move(parsed);
    text_ = text;
    source_ = source;
    owner_ = by;
    set_ = true;
    orphan_ = false;
    told_.clear();
    ++revision_;
    return Result::Ok;
}

void GameProfile::gone(std::uint64_t by) noexcept { orphan_ = orphan_ || (set_ && by != 0 && owner_ == by); }

HostQualityTier GameProfile::tier(std::optional<HostQualityTier> known) const noexcept
{
    return known ? *known : set_ ? profile_.defaultTier.value_or(HostQualityTier::High) : HostQualityTier::High;
}

bool setBudget(EffectWorld& world, const RuntimeProfile* profile) noexcept
{
    try
    {
        auto tables = std::array<BudgetTable, kLbTierCount>{};
        auto limited = false;
        for (auto tier = std::size_t{}; profile && tier < tables.size(); ++tier)
        {
            tables[tier] = budget(*profile, static_cast<HostQualityTier>(tier));
            const auto limits = [](const BudgetLimits& values) {
                return std::any_of(values.begin(), values.end(), [](auto value) { return value != kLbBudgetUnlimited; });
            };
            limited = limited || limits(tables[tier].world) ||
                std::any_of(tables[tier].groups.begin(), tables[tier].groups.end(), [&](const auto& group) { return limits(group.limits); });
        }
        const auto effects = profile ? profile->limit(Limit::MaxEffects, profile->defaultTier.value_or(HostQualityTier::High)) : std::nullopt;
        (void)world.setMaximumEffects(effects ? clampSize(*effects) : 0);
        return world.setBudget(profile ? tables.data() : nullptr, profile ? tables.size() : 0) == Result::Ok && limited;
    }
    catch (...) { return false; }
}

} // namespace liberafx::profile
