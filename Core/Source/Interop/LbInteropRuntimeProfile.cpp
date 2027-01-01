#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <new>
#include <unordered_map>

static_assert(LIBERA_PROFILE_LIMIT_COUNT == liberafx::profile::kLbLimitCount, "C profile keys follow Core's");

// #109: profile handles. Profiles are small and created once at startup, so a locked map is enough.
namespace interop_runtime_profile_detail {

std::mutex& profileMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<LiberaRuntimeProfileHandle, liberafx::profile::RuntimeProfile>& profiles()
{
    static std::unordered_map<LiberaRuntimeProfileHandle, liberafx::profile::RuntimeProfile> map;
    return map;
}

LiberaRuntimeProfileHandle nextHandle = 0;

// #647 the profile of the game, and its handle among the others.
struct Game final
{
    liberafx::profile::GameProfile profile;
    std::uint64_t revision = 0;
    LiberaRuntimeProfileHandle handle = 0;
};
Game& game()
{
    static auto one = Game{};
    return one;
}

void say(const std::string& text, char* buffer, uint32_t capacity)
{
    if (!buffer || capacity == 0) return;
    const auto count = std::min<std::size_t>(text.size(), capacity - 1);
    std::memcpy(buffer, text.data(), count);
    buffer[count] = '\0';
}

LiberaResult copyText(const std::string& text, char* buffer, uint32_t capacity, uint32_t* bytes)
{
    if (!bytes || text.size() >= UINT32_MAX) return LIBERA_INVALID_ARGUMENT;
    *bytes = static_cast<uint32_t>(text.size());
    if (!buffer || capacity < text.size() + 1) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(buffer, text.data(), text.size());
    buffer[text.size()] = '\0';
    return LIBERA_OK;
}

} // namespace interop_runtime_profile_detail
using namespace interop_runtime_profile_detail;

// #233 (LbInteropBudget.cpp): the budget of every tier of a profile.
auto useRuntimeProfile(liberafx::EffectWorld& world, LiberaRuntimeProfileHandle profile) -> LiberaResult
{
    if (const auto taken = world.setBudget(nullptr, 0); taken != liberafx::Result::Ok || !profile) // Busy: nothing has changed
    {
        if (taken == liberafx::Result::Ok) (void)liberafx::profile::setBudget(world, nullptr);
        return liberafx::interop_detail::toLiberaResult(taken);
    }
    const std::lock_guard lock(profileMutex());
    const auto found = profiles().find(profile);
    if (found == profiles().end()) return LIBERA_INVALID_HANDLE;
    (void)liberafx::profile::setBudget(world, &found->second);
    return LIBERA_OK;
}

// #647 (LbInteropPlayback.cpp): how far the prepared pools grow.
auto useRuntimeProfile(liberafx::host::PreparedPlaybackCache& cache, LiberaRuntimeProfileHandle profile, std::uint8_t tier) -> LiberaResult
{
    if (tier >= liberafx::profile::kLbTierCount) return LIBERA_INVALID_ARGUMENT;
    const auto at = static_cast<liberafx::HostQualityTier>(tier);
    if (!profile)
    {
        cache.applyProfile({}, at);
        return LIBERA_OK;
    }
    const std::lock_guard lock(profileMutex());
    const auto found = profiles().find(profile);
    if (found == profiles().end()) return LIBERA_INVALID_HANDLE;
    cache.applyProfile(found->second, at);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_parse(
    const char* text, uint32_t length, LiberaRuntimeProfileHandle* outProfile, char* error, uint32_t errorCapacity)
{
    if (!outProfile || (!text && length != 0)) return LIBERA_INVALID_ARGUMENT;
    *outProfile = 0;
    if (error && errorCapacity) error[0] = '\0';
    try
    {
        liberafx::profile::RuntimeProfile parsed;
        std::string message;
        if (liberafx::profile::parse(std::string_view(text ? text : "", length), parsed, message) != liberafx::Result::Ok)
        {
            say(message, error, errorCapacity);
            return LIBERA_INVALID_ARGUMENT;
        }
        const std::lock_guard lock(profileMutex());
        if (nextHandle == UINT64_MAX) return LIBERA_INVALID_ARGUMENT;
        const auto handle = ++nextHandle;
        profiles().emplace(handle, std::move(parsed));
        *outProfile = handle;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_release(LiberaRuntimeProfileHandle profile)
{
    const std::lock_guard lock(profileMutex());
    return profiles().erase(profile) ? LIBERA_OK : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_game_profile_offer(const char* text, uint32_t length, uint64_t by, const char* source,
    LiberaRuntimeProfileHandle* outProfile, char* message, uint32_t messageCapacity)
{
    if (!outProfile || (!text && length != 0)) return LIBERA_INVALID_ARGUMENT;
    if (message && messageCapacity) message[0] = '\0';
    try
    {
        const std::lock_guard lock(profileMutex());
        auto& one = game();
        auto said = std::string{};
        const auto result = one.profile.offer(std::string_view(text ? text : "", length), by, source ? source : "", said);
        if (one.revision != one.profile.revision())
        {
            profiles().erase(one.handle);
            one.handle = 0;
            if (one.profile.get()) profiles().emplace(one.handle = ++nextHandle, *one.profile.get());
            one.revision = one.profile.revision();
        }
        *outProfile = one.handle;
        say(said, message, messageCapacity);
        return liberafx::interop_detail::toLiberaResult(result);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

LiberaResult LIBERA_INTEROP_CALL libera_game_profile_gone(uint64_t by)
{
    const std::lock_guard lock(profileMutex());
    game().profile.gone(by);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_limit(
    LiberaRuntimeProfileHandle profile, uint32_t limit, uint8_t tier, uint64_t* value, uint8_t* found)
{
    if (!value || !found || limit >= LIBERA_PROFILE_LIMIT_COUNT || tier >= liberafx::profile::kLbTierCount) return LIBERA_INVALID_ARGUMENT;
    const std::lock_guard lock(profileMutex());
    const auto it = profiles().find(profile);
    if (it == profiles().end()) return LIBERA_INVALID_HANDLE;
    const auto result = it->second.limit(static_cast<liberafx::profile::Limit>(limit), static_cast<liberafx::HostQualityTier>(tier));
    *found = result ? 1 : 0;
    *value = result.value_or(0);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_apply_host(LiberaRuntimeProfileHandle profile, uint8_t tier,
    LiberaSpawnableHostOptions* options)
{
    if (!options || tier >= liberafx::profile::kLbTierCount) return LIBERA_INVALID_ARGUMENT;
    auto native = liberafx::SpawnableHostOptions{};
    const auto converted = liberafx::interop_detail::toHostOptions(options, native);
    if (converted != LIBERA_OK) return converted;
    const auto before = native;
    {
        const std::lock_guard lock(profileMutex());
        const auto it = profiles().find(profile);
        if (it == profiles().end()) return LIBERA_INVALID_HANDLE;
        liberafx::profile::apply(it->second, static_cast<liberafx::HostQualityTier>(tier), native);
    }
    // Only what the profile changed is written back, so unset options keep meaning "default".
    if (native.maxActivePerTemplate != before.maxActivePerTemplate)
        options->maxActivePerTemplate = static_cast<uint32_t>(std::min<std::size_t>(native.maxActivePerTemplate, UINT32_MAX));
    if (native.memoryBudgetBytesPerTemplate != before.memoryBudgetBytesPerTemplate)
        options->memoryBudgetBytesPerTemplate = native.memoryBudgetBytesPerTemplate;
    if (native.eventCapacity != before.eventCapacity)
        options->eventCapacity = static_cast<uint32_t>(std::min<std::size_t>(native.eventCapacity, UINT32_MAX));
    if (native.instructionBudget != before.instructionBudget)
        options->instructionBudget = static_cast<uint32_t>(std::min<std::size_t>(native.instructionBudget, UINT32_MAX));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_apply_world(LiberaRuntimeProfileHandle profile, uint8_t tier,
    LiberaEffectWorldOptions* options)
{
    if (!options || options->structSize < sizeof(LiberaEffectWorldOptions) || tier >= liberafx::profile::kLbTierCount)
        return LIBERA_INVALID_ARGUMENT;
    auto native = liberafx::EffectWorldOptions{};
    if (options->maximumEffects) native.maximumEffects = options->maximumEffects;
    const auto before = native;
    {
        const std::lock_guard lock(profileMutex());
        const auto it = profiles().find(profile);
        if (it == profiles().end()) return LIBERA_INVALID_HANDLE;
        liberafx::profile::apply(it->second, static_cast<liberafx::HostQualityTier>(tier), native);
    }
    if (native.maximumEffects != before.maximumEffects)
        options->maximumEffects = static_cast<uint32_t>(std::min<std::size_t>(native.maximumEffects, UINT32_MAX));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_default_tier(LiberaRuntimeProfileHandle profile, uint8_t* tier, uint8_t* found)
{
    if (!tier || !found) return LIBERA_INVALID_ARGUMENT;
    const std::lock_guard lock(profileMutex());
    const auto it = profiles().find(profile);
    if (it == profiles().end()) return LIBERA_INVALID_HANDLE;
    *found = it->second.defaultTier ? 1 : 0;
    *tier = static_cast<uint8_t>(it->second.defaultTier.value_or(liberafx::HostQualityTier::High));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_name(LiberaRuntimeProfileHandle profile, char* buffer, uint32_t capacity, uint32_t* bytes)
{
    try
    {
        const std::lock_guard lock(profileMutex());
        const auto it = profiles().find(profile);
        if (it == profiles().end()) return LIBERA_INVALID_HANDLE;
        return copyText(it->second.name, buffer, capacity, bytes);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_warnings(LiberaRuntimeProfileHandle profile, char* buffer, uint32_t capacity, uint32_t* bytes)
{
    try
    {
        const std::lock_guard lock(profileMutex());
        const auto it = profiles().find(profile);
        if (it == profiles().end()) return LIBERA_INVALID_HANDLE;
        std::string joined;
        for (const auto& warning : it->second.warnings) { if (!joined.empty()) joined += '\n'; joined += warning; }
        return copyText(joined, buffer, capacity, bytes);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}
