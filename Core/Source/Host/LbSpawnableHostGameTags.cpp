// #289 (docs/design/instance-tags-and-time.md): game tags, hide / freeze, and Stop with an optional Signal name.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>

namespace liberafx
{
bool gameTagMatches(const char *tag, std::size_t tagLength, const char *queryTag) noexcept
{
    if (!tag || !queryTag) return false;
    const auto queryLength = std::strlen(queryTag);
    if (queryLength == 0 || queryLength > tagLength) return false;
    if (std::memcmp(tag, queryTag, queryLength) != 0) return false;
    return queryLength == tagLength || tag[queryLength] == '.';
}

namespace spawnable_host_game_tags
{
inline bool validTag(std::string_view tag) noexcept
{
    return !tag.empty() && tag.size() <= kLbMaxGameTagLength;
}
inline bool anyMatches(const std::vector<std::string> &have, const char *queryTag) noexcept
{
    return std::any_of(have.begin(), have.end(), [&](const std::string &tag) {
        return gameTagMatches(tag.data(), tag.size(), queryTag);
    });
}
} // namespace spawnable_host_game_tags

// The game tags of the effect, in the root's render configuration.
auto SpawnableHost::Impl::readGameTags(const blocks::Block &draws, std::vector<std::string> &out) -> Result
{
    for (const auto &entry : draws.rows(draws.table<blocks::DrawScopeRecord>()[0].gameTags))
    {
        const auto tag = draws.text(entry.tag);
        if (!spawnable_host_game_tags::validTag(tag)) return Result::InvalidBinary;
        if (std::find(out.begin(), out.end(), tag) == out.end()) out.emplace_back(tag);
    }
    return Result::Ok;
}

void SpawnableHost::Impl::resetGameState() noexcept
{
    gameTags.resize(packageGameTags.size()); // the package's tags come first and are never changed
    gameHidden = false;
    gameFrozen = false;
    stopSignalSent = {};
}

auto SpawnableHost::setGameTags(const char *const *tags, std::size_t count) noexcept -> Result
{
    auto &host = *impl_;
    if (host.operationActive) return Result::Busy;
    if (count && !tags) return Result::InvalidArgument;
    for (auto index = std::size_t{}; index < count; ++index)
        if (!tags[index] || !spawnable_host_game_tags::validTag(tags[index])) return Result::InvalidArgument;
    try
    {
        auto next = host.packageGameTags;
        for (auto index = std::size_t{}; index < count; ++index)
            if (std::find(next.begin(), next.end(), tags[index]) == next.end()) next.emplace_back(tags[index]);
        if (next.size() > kLbMaxGameTags) return Result::InvalidArgument;
        host.gameTags.assign(next.begin(), next.end());
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto SpawnableHost::gameTagCount() const noexcept -> std::size_t { return impl_->gameTags.size(); }

auto SpawnableHost::gameTag(std::size_t index) const noexcept -> const char *
{
    return index < impl_->gameTags.size() ? impl_->gameTags[index].c_str() : nullptr;
}

auto SpawnableHost::matchesGameTags(const GameTagQuery &query) const noexcept -> bool
{
    if (impl_->options.rehearsal) return false;
    const auto &have = impl_->gameTags;
    if ((query.tagCount && !query.tags) || (query.excludeCount && !query.exclude)) return false;
    for (auto index = std::size_t{}; index < query.excludeCount; ++index)
        if (spawnable_host_game_tags::anyMatches(have, query.exclude[index])) return false;
    if (query.tagCount == 0) return true;
    for (auto index = std::size_t{}; index < query.tagCount; ++index)
    {
        const auto found = spawnable_host_game_tags::anyMatches(have, query.tags[index]);
        if (query.matchAll && !found) return false;
        if (!query.matchAll && found) return true;
    }
    return query.matchAll;
}

auto SpawnableHost::setHidden(bool hidden) noexcept -> Result
{
    impl_->gameHidden = hidden;
    return Result::Ok;
}
auto SpawnableHost::hidden() const noexcept -> bool { return impl_->gameHidden; }
auto SpawnableHost::displayHidden() const noexcept -> bool { return impl_->gameHidden || budgetHidden() || impl_->warmupHides; }

auto SpawnableHost::setFrozen(bool frozen) noexcept -> Result
{
    if (impl_->operationActive) return Result::Busy;
    impl_->gameFrozen = frozen;
    return Result::Ok;
}
auto SpawnableHost::frozen() const noexcept -> bool { return impl_->gameFrozen; }

auto SpawnableHost::stopped() const noexcept -> bool { return impl_->rootScope.stopped; }

auto SpawnableHost::stopWithSignal(NameId signal, StopOutcome &outcome) noexcept -> Result
{
    auto &host = *impl_;
    outcome = StopOutcome::Killed;
    if (host.rootScope.ended()) // #290: already over, nothing to do
    {
        outcome = StopOutcome::AlreadySignalled;
        return Result::Ok;
    }
    // Only a Signal input without a value can be sent by name alone; any other answer means the effect has no way to
    // hear it, so it is killed.
    const auto listens = signal && host.gameIo && host.gameIo->checkSignal(signal, nullptr, 0) == Result::Ok;
    if (!listens) return stop();
    if (host.stopSignalSent == signal)
    {
        outcome = StopOutcome::AlreadySignalled;
        return Result::Ok;
    }
    if (host.rootScope.ending)
    {
        // Already ending on its own: nothing to send, it finishes as it is.
        outcome = StopOutcome::AlreadySignalled;
        return Result::Ok;
    }
    const auto result = fireGameSignal(signal);
    // #290: with the event queue full the Signal was heard; the next advance finishes its work.
    // An effect that cannot take it (not started, or failed) cannot decide its own end either: it is killed.
    if (result != Result::Ok && result != Result::QueueRejected) return stop();
    host.stopSignalSent = signal;
    outcome = StopOutcome::Signalled;
    return Result::Ok;
}

void SpawnableHost::linkEffectWorld(EffectWorld *world) noexcept { impl_->effectWorld = world; }
auto SpawnableHost::linkedEffectWorld() const noexcept -> EffectWorld * { return impl_->effectWorld; }
Result SpawnableHost::applyGameTagOperation(GameTagOperation operation, NameId signal,
                                           StopOutcome& outcome) noexcept
{
    outcome = StopOutcome::AlreadySignalled;
    switch (operation)
    {
    case GameTagOperation::Hide:
        return setHidden(true);
    case GameTagOperation::HideAndFreeze:
    {
        const auto result = setHidden(true);
        return result == Result::Ok ? setFrozen(true) : result;
    }
    case GameTagOperation::Show:
    {
        const auto result = setHidden(false);
        return result == Result::Ok ? setFrozen(false) : result;
    }
    case GameTagOperation::Stop:
        if (stopped() || rootFinished()) return Result::Ok; // already over: nothing to do
        return stopWithSignal(signal, outcome);
    }
    return Result::InvalidArgument;
}

} // namespace liberafx
