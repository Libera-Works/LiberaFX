// The State Signal and the ID of a Play (#352, docs/design/sound.md §2): whatever ends an effect or an instance, the game is
// told once, after everything else with that ID, and a state is told once per change.
#include "../../Source/Host/LbSpawnableHostInternal.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "../TestThreads.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace liberafx {
struct SpawnableHostTestAccess {
    static void fail(SpawnableHost& host) { host.impl_->failure = Result::NonFinite; }
    // As if every running instance had sent the game a Signal; gives their numbers.
    static auto sends(SpawnableHost& host) -> std::vector<std::uint64_t>
    {
        auto out = std::vector<std::uint64_t>{};
        for (const auto& state : host.impl_->templates)
            for (const auto& instance : state->instances) out.push_back(instance.scopeTag);
        for (const auto tag : out) LIBERAFX_CHECK(host.impl_->markSender(tag) == Result::Ok);
        return out;
    }
};
} // namespace liberafx

namespace {
using namespace liberafx;
using namespace scope_life_packages;
using HostPtr = std::unique_ptr<SpawnableHost>;
using StorePtr = std::shared_ptr<StateSignals>;

auto store(bool heard = true) -> StorePtr
{
    auto out = StorePtr{};
    LIBERAFX_CHECK(StateSignals::create(out) == Result::Ok);
    out->setHeard(heard);
    return out;
}
auto playing(const StorePtr& signals, SpawnablePackage data = single()) -> HostPtr
{
    auto host = HostPtr{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(data), {}, host) == Result::Ok);
    LIBERAFX_CHECK(host->setStateSignals(signals) == Result::Ok && signals->find(host->effectId()) == host.get());
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
    return host;
}
auto text(const StateSignal& signal, std::uint64_t first) -> std::string
{
    constexpr const char* kLbTypes[]{"gone", "hidden", "shown", "paused", "resumed"};
    constexpr const char* kLbReasons[]{"", " ended", " stopped", " owner", " failed", " off"};
    return std::to_string(signal.effect - first) + (signal.instance ? "." + std::to_string(signal.instance) : "") + " " +
        kLbTypes[static_cast<int>(signal.type)] + kLbReasons[static_cast<int>(signal.reason)] + "; ";
}
auto id42() -> Id { return scoped_package_fixture::id(42); }
// One frame of the game. Effects are numbered from `first`; "|" stands where the author's Signals come.
auto frame(StateSignals& signals, std::uint64_t first, const std::function<void(const StateSignal&)>& heard = {}) -> std::string
{
    LIBERAFX_CHECK(signals.collect() == Result::Ok);
    auto out = std::string{};
    auto signal = StateSignal{};
    const auto take = [&] {
        out += text(signal, first);
        if (heard) heard(signal);
    };
    while (signals.nextState(signal)) take();
    out += "| ";
    while (signals.nextGone(signal)) take();
    return out;
}
void same(const std::string& got, const std::string& expected, const char* what)
{
    if (got == expected) return;
    std::fprintf(stderr, "%s: got '%s', expected '%s'\n", what, got.c_str(), expected.c_str());
    LIBERAFX_CHECK(got == expected);
}

void everyEnd()
{
    struct End final { const char* name; std::function<void(HostPtr&)> act; const char* told; };
    auto outcome = StopOutcome{};
    const auto ends = std::vector<End>{
        {"Finish", [](HostPtr& host) { LIBERAFX_CHECK(host->finish(0) == Result::Ok && host->advance(0.25, 0.25) == Result::Ok && host->rootFinished()); }, "| 0 gone ended; "},
        {"Stop", [](HostPtr& host) { LIBERAFX_CHECK(host->stop() == Result::Ok); }, "| 0 gone stopped; "},
        {"Stop and destroy", [](HostPtr& host) { LIBERAFX_CHECK(host->stop() == Result::Ok); host.reset(); }, "| 0 gone stopped; "},
        {"Stop by game tag", [&](HostPtr& host) { LIBERAFX_CHECK(host->applyGameTagOperation(GameTagOperation::Stop, nullptr, outcome) == Result::Ok); }, "| 0 gone stopped; "},
        {"Force", [](HostPtr& host) { LIBERAFX_CHECK(host->forceTerminate({}) == Result::Ok); }, "| 0 gone stopped; "},
        {"failure", [](HostPtr& host) { SpawnableHostTestAccess::fail(*host); }, "| 0 gone failed; "},
        {"failure and destroy", [](HostPtr& host) { SpawnableHostTestAccess::fail(*host); host.reset(); }, "| 0 gone failed; "},
        {"destroy", [](HostPtr& host) { host.reset(); }, "| 0 gone owner; "},
        {"the engine's Stop", [](HostPtr& host) { host->endPlay(GoneReason::Stopped); host.reset(); }, "| 0 gone stopped; "},
    };
    for (const auto& end : ends)
    {
        const auto signals = store();
        auto host = playing(signals);
        const auto id = host->effectId();
        LIBERAFX_CHECK(!SpawnableHostTestAccess::sends(*host).empty()); // its instances go with it, without a word
        same(frame(*signals, id), "| ", end.name);
        host->setHidden(true); // in the frame of the end nobody can use it any more
        end.act(host);
        LIBERAFX_CHECK(!signals->find(id));
        same(frame(*signals, id), end.told, end.name);
        same(frame(*signals, id), "| ", end.name);
        host.reset();
        same(frame(*signals, id), "| ", end.name);
    }
    // By itself, seconds later.
    const auto signals = store();
    auto host = playing(signals, launch());
    const auto id = host->effectId();
    auto told = std::string{};
    for (auto time = 0.25; time < 20 && !host->rootFinished(); time += 0.25)
    {
        LIBERAFX_CHECK(host->advance(time, 0.25) == Result::Ok);
        told += frame(*signals, id);
    }
    const auto end = told.find("0 gone ended; ");
    LIBERAFX_CHECK(host->rootFinished() && end != std::string::npos && told.find("gone") == end + 2 && end + 14 == told.size());
}

void states()
{
    const auto signals = store();
    auto host = HostPtr{};
    LIBERAFX_CHECK(SpawnableHost::create(single(), {}, host) == Result::Ok);
    const auto id = host->effectId();
    LIBERAFX_CHECK(host->setStateSignals(signals) == Result::Ok && host->setHidden(true) == Result::Ok);
    host->setPaused(true);
    same(frame(*signals, id), "0 hidden; 0 paused; | ", "it starts so, before its first step");
    for (auto again = 0; again < 3; ++again) LIBERAFX_CHECK(host->setHidden(true) == Result::Ok);
    same(frame(*signals, id), "| ", "the same again");
    LIBERAFX_CHECK(host->setHidden(false) == Result::Ok && host->setHidden(true) == Result::Ok);
    same(frame(*signals, id), "| ", "there and back in one frame");
    host->setOwnerHidden(true);
    LIBERAFX_CHECK(host->setHidden(false) == Result::Ok);
    same(frame(*signals, id), "| ", "still hidden, by its object");
    host->setOwnerHidden(false);
    same(frame(*signals, id), "0 shown; | ", "shown");
    LIBERAFX_CHECK(host->setFrozen(true) == Result::Ok);
    host->setPaused(false);
    same(frame(*signals, id), "| ", "still paused, by its game tag");
    LIBERAFX_CHECK(host->setFrozen(false) == Result::Ok);
    same(frame(*signals, id), "0 resumed; | ", "resumed");
    for (const auto state : {BudgetState::Hidden, BudgetState::Stopped})
    {
        auto report = BudgetReport{};
        report.state = state;
        host->applyBudget(report);
        same(frame(*signals, id), "0 hidden; | ", "the budget");
        host->applyBudget({});
        same(frame(*signals, id), "0 shown; | ", "back from the budget");
    }
    // Nobody listens: nothing is made. Who comes later hears what holds.
    signals->setHeard(false);
    LIBERAFX_CHECK(host->setHidden(true) == Result::Ok);
    same(frame(*signals, id), "| ", "nobody listens");
    signals->setHeard(true);
    same(frame(*signals, id), "0 hidden; | ", "a late listener");
}

// Handlers may end any effect; what they do is told in the next frame.
void handlers()
{
    const auto signals = store();
    auto hosts = std::vector<HostPtr>{};
    for (auto index = 0; index < 4; ++index) hosts.push_back(playing(signals));
    const auto first = hosts[0]->effectId();
    for (auto& host : hosts) LIBERAFX_CHECK(host->setHidden(true) == Result::Ok);
    same(frame(*signals, first, [&](const StateSignal& signal) { if (signal.effect == first) hosts[1].reset(); }),
         "0 hidden; 2 hidden; 3 hidden; | ", "an effect that is gone is not hidden any more");
    same(frame(*signals, first, [&](const StateSignal&) { hosts[2].reset(); }), "| 1 gone owner; ", "one Gone, and no second in its frame");
    same(frame(*signals, first, [&](const StateSignal&) {
             auto brief = playing(signals); // an endless chain would hang here
             brief.reset();
         }), "| 2 gone owner; ", "a Play that begins and ends in a handler");
    same(frame(*signals, first), "| 4 gone owner; ", "is told in the next frame");
    LIBERAFX_CHECK(signals->find(first) == hosts[0].get() && signals->find(first + 3) == hosts[3].get() && !signals->find(first + 1) &&
                   !signals->find(first + 99) && !signals->find(0));
}

void instances()
{
    const auto numbers = [](const std::vector<std::uint64_t>& tags, const char* reason) {
        auto out = std::string("| ");
        for (const auto tag : tags) out += "0." + std::to_string(tag) + " gone " + reason + "; ";
        return out;
    };
    const auto force = [](SpawnableHost& host, GeneratorInstanceId id, std::uint8_t container) {
        auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, id};
        scope.containerId[15] = container;
        LIBERAFX_CHECK(host.forceTerminate(scope) == Result::Ok);
    };
    for (const auto way : {0, 1, 2, 3})
    {
        const auto signals = store();
        auto host = playing(signals);
        const auto id = host->effectId();
        const auto sent = SpawnableHostTestAccess::sends(*host);
        LIBERAFX_CHECK(sent.size() == 1 && sent[0] != 0);
        LIBERAFX_CHECK(host->dispatchSignal(id42().data()) == Result::Ok && host->activeCount() == 2); // this one sends nothing
        same(frame(*signals, id), "| ", "both run");
        auto budget = BudgetReport{};
        budget.state = BudgetState::Stopped;
        if (way == 0) LIBERAFX_CHECK(host->advance(3, 3) == Result::Ok);
        if (way == 1) { force(*host, 1, 42); force(*host, 2, 42); }
        if (way == 2) { host->applyBudget(budget); LIBERAFX_CHECK(host->advance(0.25, 0.25) == Result::Ok); host->applyBudget({}); }
        if (way == 3) signals->setHeard(false);
        if (way == 3) { force(*host, 1, 42); signals->setHeard(true); }
        same(frame(*signals, id), way == 3 ? "| " : numbers(sent, way == 0 ? "ended" : way == 1 ? "stopped" : "off"), "an instance is gone");
        same(frame(*signals, id), "| ", "once");
        LIBERAFX_CHECK(host->stop() == Result::Ok);
        same(frame(*signals, id), "| 0 gone stopped; ", "then the effect");
    }
    // One inside the other: each has its own number, and goes with the outer one.
    const auto signals = store();
    auto host = playing(signals, nested());
    const auto id = host->effectId();
    const auto sent = SpawnableHostTestAccess::sends(*host);
    LIBERAFX_CHECK(sent.size() == 2 && sent[0] != sent[1]);
    force(*host, 1, 42);
    const auto told = frame(*signals, id);
    LIBERAFX_CHECK(told == numbers(sent, "stopped") || told == numbers({sent[1], sent[0]}, "stopped"));
}

// A prepared host is another effect with each Play.
void prepared()
{
    const auto signals = store();
    auto settings = SpawnableHostPoolOptions{};
    settings.capacity = settings.maximumCapacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(single(), settings, pool) == Result::Ok);
    auto last = std::uint64_t{};
    for (auto play = 0; play < 3; ++play)
    {
        auto lease = SpawnableHostLease{};
        auto* host = static_cast<SpawnableHost*>(nullptr);
        LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok && host->setStateSignals(signals) == Result::Ok);
        const auto id = host->effectId();
        LIBERAFX_CHECK(id > last && !signals->find(last) && signals->find(id) == host);
        last = id;
        LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
        same(frame(*signals, id), "| ", "a new Play begins as shown and running");
        LIBERAFX_CHECK(host->setHidden(true) == Result::Ok);
        host->setPaused(true);
        SpawnableHostTestAccess::sends(*host);
        same(frame(*signals, id), "0 hidden; 0 paused; | ", "and a state is told again");
        if (play == 1) LIBERAFX_CHECK(host->stop() == Result::Ok);
        LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
        same(frame(*signals, id), play == 1 ? "| 0 gone stopped; " : "| 0 gone owner; ", "back to its pool");
    }
}

// With threads, and with many: every effect once, in the order of their IDs whatever thread ended them.
void many(const Threads& threads)
{
    constexpr auto kLbCount = 200;
    const auto signals = store();
    auto world = std::unique_ptr<EffectWorld>{};
    auto options = EffectWorldOptions{};
    options.threads = threads;
    LIBERAFX_CHECK(EffectWorld::create(options, world) == Result::Ok);
    auto hosts = std::vector<HostPtr>{};
    auto frames = std::vector<EffectFrame>(kLbCount);
    for (auto index = 0; index < kLbCount; ++index)
    {
        auto host = HostPtr{};
        LIBERAFX_CHECK(SpawnableHost::create(single(), {}, host) == Result::Ok && host->setStateSignals(signals) == Result::Ok);
        frames[static_cast<std::size_t>(index)].host = host.get();
        hosts.push_back(std::move(host));
    }
    const auto first = hosts[0]->effectId();
    LIBERAFX_CHECK(world->advance(frames.data(), frames.size(), 0) == Result::Ok);
    auto expected = std::string("| ");
    for (const auto& host : hosts)
        for (const auto tag : SpawnableHostTestAccess::sends(*host))
            expected += std::to_string(host->effectId() - first) + "." + std::to_string(tag) + " gone ended; ";
    same(frame(*signals, first), "| ", "all run");
    for (auto& item : frames) { item.time = 3; item.delta = 3; }
    LIBERAFX_CHECK(world->advance(frames.data(), frames.size(), 0) == Result::Ok);
    same(frame(*signals, first), expected, "the instances of many effects");
    for (auto index = 0; index < kLbCount; ++index) hosts[static_cast<std::size_t>(index * 7 % kLbCount)].reset();
    const auto told = frame(*signals, first);
    auto count = 0;
    for (auto at = told.find("gone owner"); at != std::string::npos; at = told.find("gone owner", at + 1)) ++count;
    LIBERAFX_CHECK(count == kLbCount);
}
} // namespace

int main()
{
    everyEnd();
    states();
    handlers();
    instances();
    prepared();
    many({});
    auto workers = test_threads::TestWorkerThreads(3);
    many(workers.threads());
    std::puts("State Signal tests passed");
    return 0;
}
