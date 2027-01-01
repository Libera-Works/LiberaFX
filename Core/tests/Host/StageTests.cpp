// The frame of a running game (#574, docs/design/playback-object.md): who advances, what the game is told and when, and what a
// handler may do. The Signals of effects are tested through the C interface (--playback-table).
#include "../CountingAllocator.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "../../Source/Host/LbTicks.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/engine/Host/LbStage.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace liberafx;
using namespace scope_life_packages;

constexpr auto kLbAll = ~0u;
constexpr auto kLbFrame = 0.25;

struct Game final {
    std::shared_ptr<StateSignals> signals;
    std::shared_ptr<Stage> stage;
    std::unique_ptr<EffectWorld> world;
    std::vector<std::unique_ptr<Player>> players; // "a", "b", ...
    std::function<void(const StageEvent&, const std::string&)> handler;
    struct Drawn final { std::uint64_t user, instance; std::uint32_t play; };
    std::map<std::uint32_t, Drawn> drawn; // the render scopes of an engine, by slot
    std::size_t scopeChanges = 0;

    explicit Game(std::size_t count, std::size_t maximumEffects = 16)
    {
        LIBERAFX_CHECK(StateSignals::create(signals) == Result::Ok);
        signals->setHeard(true);
        auto options = StageOptions{};
        options.signals = signals;
        LIBERAFX_CHECK(Stage::create(options, stage) == Result::Ok);
        world = makeWorld(maximumEffects);
        for (auto index = std::size_t{}; index < count; ++index)
        {
            players.push_back(std::make_unique<Player>(stage, 'a' + index));
            players.back()->setHeard(kLbAll);
        }
    }
    static auto makeWorld(std::size_t maximumEffects = 16) -> std::unique_ptr<EffectWorld>
    {
        auto options = EffectWorldOptions{};
        options.maximumEffects = maximumEffects;
        auto out = std::unique_ptr<EffectWorld>{};
        LIBERAFX_CHECK(EffectWorld::create(options, out) == Result::Ok);
        return out;
    }
    auto operator[](std::size_t index) -> Player& { return *players[index]; }

    auto start(std::size_t index, SpawnablePackage data = single(), std::size_t eventCapacity = 128) -> Result
    {
        auto needs = false;
        const auto result = players[index]->play(needs);
        if (result != Result::Ok || !needs) return result;
        auto options = SpawnableHostOptions{};
        options.eventCapacity = eventCapacity;
        auto host = std::unique_ptr<SpawnableHost>{};
        LIBERAFX_CHECK(SpawnableHost::create(std::move(data), options, host) == Result::Ok);
        return players[index]->begin(std::move(host));
    }
    void add(double delta = kLbFrame, EffectWorld* at = nullptr)
    {
        for (const auto& player : players)
            if (player) (void)stage->add(at ? *at : *world, *player, {delta, 1, 0, 0});
    }
    void advance()
    {
        LIBERAFX_CHECK(stage->advance() == Result::Ok);
        takeScopes();
    }
    void takeScopes(Player* only = nullptr)
    {
        const auto* changes = static_cast<const StageScopeChange*>(nullptr);
        auto count = std::size_t{};
        LIBERAFX_CHECK(stage->scopes(changes, count, only) == Result::Ok);
        for (auto item = drawn.begin(); item != drawn.end();) // a play that is over is over with all its scopes
        {
            const auto& player = players[item->second.user - 'a'];
            item = player && player->host() && player->playNumber() == item->second.play ? std::next(item) : drawn.erase(item);
        }
        for (auto index = std::size_t{}; index < count; ++index)
        {
            ++scopeChanges;
            const auto& change = changes[index];
            const auto place = change.slot + 1000000 * static_cast<std::uint32_t>(change.user);
            if (change.began) LIBERAFX_CHECK(drawn.emplace(place, Drawn{change.user, change.event.instanceId, change.play}).second);
            else
            {
                const auto found = drawn.find(place);
                LIBERAFX_CHECK(found != drawn.end() && found->second.instance == change.event.instanceId);
                drawn.erase(found);
            }
        }
    }
    auto text(const StageEvent& event) const -> std::string
    {
        auto out = event.player ? std::string(1, static_cast<char>(event.user)) : std::string("?");
        out += std::to_string(event.play) + ".";
        static constexpr const char* kLbStates[]{"gone", "hidden", "shown", "paused", "resumed"};
        static constexpr const char* kLbFinish[]{"ended", "stopped", "failed"};
        static constexpr const char* kLbLives[]{"", "spawn", "stop", "destroy", "signal", "force"};
        switch (event.kind)
        {
        case StageEventKind::State:
            return out + kLbStates[static_cast<int>(event.state)] + (event.gone == GoneReason::OwnerGone ? ":owner" : "") + (event.instance ? "*" : "");
        case StageEventKind::Instance: return out + kLbLives[static_cast<int>(event.lifecycle->kind)];
        case StageEventKind::Error: return out + "error";
        case StageEventKind::Finished: return out + kLbFinish[static_cast<int>(event.finish)] + (event.playsAgain ? "+" : "");
        default: return out + "signal";
        }
    }
    auto tell(int most = 100000) -> std::string
    {
        auto out = std::string{};
        auto event = StageEvent{};
        for (; most > 0 && stage->nextEvent(event); --most)
        {
            const auto name = text(event);
            out += (out.empty() ? "" : " ") + name;
            if (handler) handler(event, name);
        }
        return out;
    }
    auto frame(double delta = kLbFrame) -> std::string
    {
        add(delta);
        auto* items = static_cast<StageItem*>(nullptr);
        auto count = std::size_t{};
        LIBERAFX_CHECK(stage->beginFrame(*world, delta, items, count) == Result::Ok);
        advance();
        const auto out = tell();
        LIBERAFX_CHECK(stage->endFrame() == Result::Ok);
        return out;
    }
};

void same(const std::string& got, const std::string& expected, const char* what)
{
    if (got == expected) return;
    std::fprintf(stderr, "%s:\n  got      %s\n  expected %s\n", what, got.c_str(), expected.c_str());
    LIBERAFX_CHECK(false);
}

// The states, the plays and the time, without any engine.
void plays()
{
    auto game = Game{1};
    auto& a = game[0];
    LIBERAFX_CHECK(a.state() == PlayState::Idle && a.playNumber() == 0 && !a.host() && a.effectId() == 0);
    auto needs = false;
    LIBERAFX_CHECK(a.play(needs) == Result::Ok && needs && a.state() == PlayState::Loading);
    LIBERAFX_CHECK(a.play(needs) == Result::Ok && !needs && a.playNumber() == 1);
    LIBERAFX_CHECK(a.setPaused(true) == Result::Ok && a.paused());
    same(game.frame(), "", "nothing is told of a play that loads");
    LIBERAFX_CHECK(a.stop() == Result::Ok && a.state() == PlayState::Idle && !a.paused());
    same(game.frame(), "a1.stopped", "stopped while it loaded: it never had an ID");

    LIBERAFX_CHECK(game.start(0) == Result::Ok && a.state() == PlayState::Playing && a.playNumber() == 2);
    same(game.frame(), "a2.spawn", "the start step's instance comes with the first frame");
    LIBERAFX_CHECK(a.effectTime() == kLbFrame && a.realTime() == kLbFrame && game.drawn.size() == 1);
    LIBERAFX_CHECK(game.stage->find(a.effectId()) == &a && !game.stage->find(a.effectId() + 1000));
    LIBERAFX_CHECK(a.setPaused(true) == Result::Ok);
    same(game.frame(), "a2.paused", "paused");
    LIBERAFX_CHECK(a.effectTime() == kLbFrame);
    LIBERAFX_CHECK(a.setPaused(false) == Result::Ok);
    same(game.frame(), "a2.resumed", "resumed");
    LIBERAFX_CHECK(a.finish(0) == Result::Ok && a.state() == PlayState::Ending);
    same(game.frame(), "a2.stop a2.gone a2.ended", "finished at once");
    LIBERAFX_CHECK(a.state() == PlayState::Finished && !a.host() && a.valueHost() && a.effectTime() > 0 && game.drawn.empty());
    LIBERAFX_CHECK(!game.stage->find(a.effectId()));
    LIBERAFX_CHECK(a.stop("Any") == Result::Ok && a.state() == PlayState::Finished);
    LIBERAFX_CHECK(a.stop() == Result::Ok && a.state() == PlayState::Idle && a.effectTime() == 0);
    same(game.frame(), "", "the end is told once");

    LIBERAFX_CHECK(game.start(0) == Result::Ok);
    same(game.frame(), "a3.spawn", "again");
    LIBERAFX_CHECK(a.setPaused(true) == Result::Ok && a.finish(0) == Result::Ok);
    same(game.frame(), "a3.stop a3.gone a3.ended", "finished at once while it is paused");
}

// The same frame rate is the same time, whether the engine gives a float or a double (#623).
void frameLengths()
{
    for (const auto rate : {24, 25, 30, 50, 60, 90, 120, 144, 240})
    {
        auto single32 = Game{1}, single64 = Game{1};
        LIBERAFX_CHECK(single32.start(0) == Result::Ok && single64.start(0) == Result::Ok);
        const auto step = ticks::kLbTicksPerSecond / static_cast<std::uint64_t>(rate);
        LIBERAFX_CHECK(step * static_cast<std::uint64_t>(rate) == ticks::kLbTicksPerSecond);
        for (auto count = std::uint64_t{1}; count <= 12; ++count)
        {
            single32.frame(static_cast<double>(1.0f / static_cast<float>(rate)));
            single64.frame(1.0 / rate);
            const auto wanted = ticks::secondsFromTicks(step * count);
            LIBERAFX_CHECK(single32[0].realTime() == wanted && single64[0].realTime() == wanted);
        }
    }
    // What a game measures is uneven: no frame may change by more than a tick, and an hour of them stays an hour.
    auto length = ticks::FrameLength{};
    LIBERAFX_CHECK(length(0) == 0 && length(-1) == -1 && std::isnan(length(std::nan(""))) && length(0) == 0);
    auto random = std::uint32_t{1};
    auto given = 0.0, counted = 0.0;
    while (given < 3600)
    {
        random = random * 1664525u + 1013904223u;
        const auto seconds = static_cast<double>(0.004f + 0.027f * static_cast<float>(random >> 8) / 16777216.0f);
        const auto read = length(seconds);
        LIBERAFX_CHECK(std::abs(read - seconds) * static_cast<double>(ticks::kLbTicksPerSecond) <= 1.0 + 1e-6);
        given += seconds;
        counted = ticks::add(counted, read);
    }
    std::printf("stage: an hour of uneven frames is %.9f s off\n", counted - given);
    LIBERAFX_CHECK(std::abs(counted - given) < 1e-5);
}

// An error, from the engine and from the time of a frame.
void errors()
{
    auto game = Game{1};
    auto& a = game[0];
    LIBERAFX_CHECK(a.fail(Result::InvalidBinary, "x") == Result::InvalidArgument); // nothing plays
    auto needs = false;
    LIBERAFX_CHECK(a.play(needs) == Result::Ok);
    LIBERAFX_CHECK(a.fail(Result::InvalidBinary, "no package") == Result::InvalidBinary);
    LIBERAFX_CHECK(a.state() == PlayState::Failed && a.lastMessage() == "no package");
    auto message = std::string{};
    game.handler = [&](const StageEvent& event, const std::string&) { if (event.kind == StageEventKind::Error) message = event.message; };
    same(game.frame(), "a1.error a1.failed", "a start that fails");
    LIBERAFX_CHECK(message == "no package");

    LIBERAFX_CHECK(game.start(0) == Result::Ok);
    same(game.frame(), "a2.spawn", "it plays");
    LIBERAFX_CHECK(game.stage->add(*game.world, a, {-1, 1, 0, 0}) == Result::InvalidArgument);
    LIBERAFX_CHECK(a.state() == PlayState::Failed && a.effectTime() == kLbFrame && !a.lastMessage().empty());
    same(game.frame(), "a2.error a2.gone a2.failed", "a wrong delta");
    LIBERAFX_CHECK(game.start(0) == Result::Ok && a.lastResult() == Result::Ok && a.lastMessage().empty());
    LIBERAFX_CHECK(game.stage->add(*game.world, a, {kLbFrame, std::numeric_limits<double>::quiet_NaN(), 0, 0}) == Result::InvalidArgument);

    // An effect that fails at once and is started again by its handler costs one try a frame.
    auto tries = 0;
    game.handler = [&](const StageEvent& event, const std::string&) {
        if (event.kind != StageEventKind::Finished) return;
        auto again = false;
        LIBERAFX_CHECK(++tries < 100 && a.play(again) == Result::Ok && again);
        (void)a.fail(Result::InvalidBinary, nullptr);
    };
    same(game.frame(), "a3.error a3.gone a3.failed", "the first");
    same(game.frame(), "a4.error a4.failed", "one more");
    same(game.frame(), "a5.error a5.failed", "one more");
}

// The order: by the plays' beginning, ends last, and what was over before the frame first.
void order()
{
    auto game = Game{3};
    LIBERAFX_CHECK(game.start(2) == Result::Ok && game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    same(game.frame(), "c1.spawn a1.spawn b1.spawn", "in the order of the starts");
    LIBERAFX_CHECK(game[0].stop() == Result::Ok && game.start(0) == Result::Ok);
    LIBERAFX_CHECK(game[2].setPaused(true) == Result::Ok);
    LIBERAFX_CHECK(game[1].finish(0) == Result::Ok);
    same(game.frame(), "a1.gone a1.stopped+ c1.paused b1.stop a2.spawn b1.gone b1.ended", "the end of the old play comes first");
    // What a handler of an end ends comes in the next frame, with its Gone.
    game.handler = [&](const StageEvent&, const std::string& name) { if (name == "a2.stopped") LIBERAFX_CHECK(game[2].stop() == Result::Ok); };
    LIBERAFX_CHECK(game[0].stop() == Result::Ok);
    same(game.frame(), "a2.gone a2.stopped", "the first");
    same(game.frame(), "c1.gone c1.stopped", "the one that its handler stopped");
}

// Calls inside handlers.
void handlers()
{
    auto game = Game{2};
    LIBERAFX_CHECK(game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    game.handler = [&](const StageEvent&, const std::string& name) { if (name == "a1.spawn") LIBERAFX_CHECK(game[1].stop() == Result::Ok); };
    same(game.frame(), "a1.spawn b1.gone b1.stopped", "what waited of the second is dropped, its end is not");
    game.handler = [&](const StageEvent&, const std::string& name) {
        if (name == "b2.spawn") LIBERAFX_CHECK(game[0].stop() == Result::Ok && game.start(0) == Result::Ok);
    };
    LIBERAFX_CHECK(game.start(1) == Result::Ok);
    same(game.frame(), "b2.spawn a1.gone a1.stopped+", "a restart in a handler");
    LIBERAFX_CHECK(game[0].state() == PlayState::Playing && game[0].effectTime() == 0);
    game.handler = {};
    same(game.frame(), "a2.spawn", "the new play advances first in the next frame");
    // The object goes: only Gone is told of it, and nothing of what waited.
    game.handler = [&](const StageEvent&, const std::string& name) { if (name == "a3.spawn") game.players[1].reset(); };
    LIBERAFX_CHECK(game[0].stop() == Result::Ok && game[1].stop() == Result::Ok && game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    same(game.frame(), "b2.gone b2.stopped+ a2.gone a2.stopped+ a3.spawn ?3.gone:owner", "deleted by another one's handler");
    // Marked for deletion, and gone at the end of the frame.
    game.handler = [&](const StageEvent&, const std::string& name) { if (name == "a4.spawn") LIBERAFX_CHECK(game[0].dropEvents() == Result::Ok); };
    LIBERAFX_CHECK(game[0].stop() == Result::Ok && game.start(0) == Result::Ok && game[0].finish(0) == Result::Ok);
    same(game.frame(), "a3.gone a3.stopped+ a4.spawn a4.gone", "marked for deletion");
    game.players[0].reset();
    game.handler = {};
    same(game.frame(), "", "nothing comes after its Gone");
}

// A frame that a handler breaks.
void brokenFrames()
{
    auto game = Game{2};
    auto* items = static_cast<StageItem*>(nullptr);
    auto count = std::size_t{};
    LIBERAFX_CHECK(game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    game.add();
    LIBERAFX_CHECK(game.stage->beginFrame(*game.world, kLbFrame, items, count) == Result::Ok && count == 2);
    game.advance();
    LIBERAFX_CHECK(game.stage->advance() == Result::NotReady && game[0].effectTime() == kLbFrame); // once for each frame
    same(game.tell(1), "a1.spawn", "the loop broke, and endFrame never came");
    LIBERAFX_CHECK(game[0].stop() == Result::Ok);
    same(game.frame(), "b1.spawn a1.gone a1.stopped", "the rest comes first in the next frame");

    // The world goes in the middle of the events.
    auto other = Game::makeWorld();
    LIBERAFX_CHECK(game.start(0) == Result::Ok);
    game.add(kLbFrame, other.get());
    LIBERAFX_CHECK(game.stage->beginFrame(*other, kLbFrame, items, count) == Result::Ok && count == 2);
    game.advance();
    same(game.tell(1), "a2.spawn", "the first event");
    LIBERAFX_CHECK(game[1].stop() == Result::Ok);
    LIBERAFX_CHECK(game.stage->forgetWorld(*other) == Result::Ok);
    other.reset();
    same(game.tell(), "", "the loop ends");
    LIBERAFX_CHECK(game.stage->endFrame() == Result::NotReady);
    same(game.frame(), "b1.gone b1.stopped", "told in the next frame of another world, in which the first one goes on");
    LIBERAFX_CHECK(game[0].effectTime() == 2 * kLbFrame);

    // A step by hand inside a handler: its events come after the handler, at the end of the list.
    LIBERAFX_CHECK(game.start(1) == Result::Ok);
    auto stepped = false;
    game.handler = [&](const StageEvent&, const std::string& name) {
        if (name != "b2.spawn" || std::exchange(stepped, true)) return;
        auto* step = game.players[0].get();
        LIBERAFX_CHECK(game.stage->beginStep(*game.world, &step, 1, 2, 0, items, count) == Result::Ok && count == 1 && items->player == step);
        game.advance();
        same(game.tell(), "", "nothing is told inside the handler");
        LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
        LIBERAFX_CHECK(game.stage->advance() == Result::NotReady && step->effectTime() == 2 + 3 * kLbFrame);
    };
    same(game.frame(), "b2.spawn a2.destroy a2.stop", "the step's event comes behind");
    // And outside of one: a frame of its own, also for a paused effect.
    game.handler = {};
    LIBERAFX_CHECK(game[1].setPaused(true) == Result::Ok);
    auto* step = game.players[1].get();
    LIBERAFX_CHECK(game.stage->beginStep(*game.world, &step, 1, 2, 0, items, count) == Result::Ok);
    game.advance();
    same(game.tell(), "b2.paused b2.destroy b2.stop", "a step by hand");
    LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
}

// A world goes before the players that advanced in it: what they end later is freed with the next frame of another world.
void playerOutlivesItsWorld()
{
    auto game = Game{1};
    auto other = Game::makeWorld();
    auto needs = false;
    auto made = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(game[0].play(needs) == Result::Ok && needs && SpawnableHost::create(single(), SpawnableHostOptions{}, made) == Result::Ok);
    auto host = std::shared_ptr<SpawnableHost>(std::move(made));
    const auto alive = std::weak_ptr<SpawnableHost>(host);
    LIBERAFX_CHECK(game[0].begin(std::move(host)) == Result::Ok);
    auto* items = static_cast<StageItem*>(nullptr);
    auto count = std::size_t{};
    game.add(kLbFrame, other.get());
    LIBERAFX_CHECK(game.stage->beginFrame(*other, kLbFrame, items, count) == Result::Ok && count == 1);
    game.advance();
    same(game.tell(), "a1.spawn", "in the first world");
    LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok && game.stage->forgetWorld(*other) == Result::Ok);
    other.reset();
    LIBERAFX_CHECK(game[0].stop() == Result::Ok);
    same(game.frame(), "a1.gone a1.stopped", "in another world");
    LIBERAFX_CHECK(alive.expired());
}

// Drawing calls the game as well, for example when an object is made for a new scope. What it does must leave the items as they are.
void whileDrawing()
{
    auto game = Game{2};
    auto* items = static_cast<StageItem*>(nullptr);
    auto count = std::size_t{};
    LIBERAFX_CHECK(game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    auto* step = game.players[0].get();
    auto* other = static_cast<StageItem*>(nullptr);
    auto none = std::size_t{};
    const auto refused = [&] { return game.stage->beginStep(*game.world, &step, 1, 1, 0, other, none) == Result::Busy && !other && !none; };
    game.add();
    LIBERAFX_CHECK(game.stage->beginFrame(*game.world, kLbFrame, items, count) == Result::Ok && count == 2 && refused());
    LIBERAFX_CHECK(game.stage->advance() == Result::Ok && refused());
    game.players[1].reset();
    LIBERAFX_CHECK(items[0].player == step && !items[1].player && items[1].user == 'b' && items[1].host);
    auto stepped = false;
    game.handler = [&](const StageEvent&, const std::string& name) {
        if (name != "a1.spawn" || std::exchange(stepped, true)) return;
        LIBERAFX_CHECK(game.stage->beginStep(*game.world, &step, 1, 1, 0, items, count) == Result::Ok && refused());
        game.advance();
        LIBERAFX_CHECK(refused());
        same(game.tell(), "", "nothing is told inside the handler");
        LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
    };
    same(game.tell(), "a1.spawn ?1.gone:owner", "deleted while the frame was drawn");
    LIBERAFX_CHECK(stepped && game.stage->endFrame() == Result::Ok && step->effectTime() == 1 + kLbFrame);
}

// A debugger steps the host itself.
void held()
{
    auto game = Game{2};
    LIBERAFX_CHECK(game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    same(game.frame(), "a1.spawn b1.spawn", "both play");
    LIBERAFX_CHECK(game[0].hold(true) == Result::Ok);
    LIBERAFX_CHECK(game[0].host()->advance(4 * kLbFrame, 3 * kLbFrame) == Result::Ok);
    LIBERAFX_CHECK(game[0].hold(false) == Result::Ok && game[0].realTime() == 4 * kLbFrame);
    game.frame();
    LIBERAFX_CHECK(game[0].state() != PlayState::Failed && game[0].host()->timeSnapshot().realTime == 5 * kLbFrame);

    // What its steps bring is taken out and told with the next frame, and no world advances for it.
    LIBERAFX_CHECK(game.stage->gather(game[0]) == Result::NotReady);
    LIBERAFX_CHECK(game[0].stop() == Result::Ok && game[1].stop() == Result::Ok);
    same(game.frame(), "a1.gone a1.stopped b1.gone b1.stopped", "both stopped");
    LIBERAFX_CHECK(game[0].hold(true) == Result::Ok && game.stage->gather(game[0]) == Result::NotReady);
    LIBERAFX_CHECK(game.start(0) == Result::Ok && game.start(1) == Result::Ok);
    auto& host = *game[0].host();
    const auto step = [&](double seconds) { return host.advance(host.timeSnapshot().realTime + seconds, seconds); };
    LIBERAFX_CHECK(step(kLbFrame) == Result::Ok && game.stage->gather(game[0]) == Result::Ok && !host.deliveries());
    LIBERAFX_CHECK(game[0].realTime() == kLbFrame && game[1].realTime() == 0);
    game.takeScopes(&game[0]);
    LIBERAFX_CHECK(game.drawn.size() == 1);
    same(game.frame(), "a2.spawn b2.spawn", "with the next frame, first");
    LIBERAFX_CHECK(game[0].realTime() == kLbFrame && game[1].realTime() == kLbFrame);

    // Inside a handler, and the step ends the effect: all of it is told by the list that is told now.
    auto stepped = false;
    game.handler = [&](const StageEvent&, const std::string& name) {
        if (name != "b2.stop" || std::exchange(stepped, true)) return;
        LIBERAFX_CHECK(host.finish(0) == Result::Ok && step(kLbFrame) == Result::Ok && game.stage->gather(game[0]) == Result::Ok);
        LIBERAFX_CHECK(game[0].state() == PlayState::Ending);
    };
    LIBERAFX_CHECK(game[1].finish(0) == Result::Ok);
    same(game.frame(), "b2.stop a2.stop a2.gone a2.ended b2.gone b2.ended", "in a handler");
    LIBERAFX_CHECK(stepped && game[0].state() == PlayState::Finished && game[0].hold(false) == Result::Ok);
}

// Over as a whole between two frames, by a Force or by a Stop with a tag: stopped, whatever comes next, and never an error.
void killedBetweenFrames()
{
    const auto force = [](SpawnableHost& host) { return host.forceTerminate(SpawnableScope{}); };
    const auto stop = [](SpawnableHost& host) {
        auto outcome = StopOutcome{};
        return host.stopWithSignal(NameId{}, outcome);
    };
    for (const auto& kill : std::vector<std::function<Result(SpawnableHost&)>>{force, stop})
    {
        const auto run = [&](const char* what, std::size_t maximumEffects, const std::function<std::string(Game&, const std::function<void()>&)>& next) {
            auto game = Game{2, maximumEffects};
            LIBERAFX_CHECK(game.start(0) == Result::Ok && game.start(1) == Result::Ok);
            same(game.frame(), "a1.spawn b1.spawn", what);
            const auto told = next(game, [&] { LIBERAFX_CHECK(kill(*game[0].host()) == Result::Ok && game[0].state() == PlayState::Ending); });
            same(told, "a1.gone a1.stopped", what);
            LIBERAFX_CHECK(game[0].state() == PlayState::Finished && game[0].lastResult() == Result::Ok && game[1].state() == PlayState::Playing);
            game.takeScopes(); // by a handler: after the frame has been drawn
            LIBERAFX_CHECK(game.drawn.size() == 1 && game[0].stop() == Result::Ok && game.start(0) == Result::Ok);
            game[1].setPaused(false);
            same(game.frame(), "a2.spawn", what);
        };
        run("then a frame", 16, [&](Game& game, const auto& now) { now(); return game.frame(); });
        run("without time", 16, [&](Game& game, const auto& now) { now(); return game.frame(0); });
        run("more effects than the world takes", 1, [&](Game& game, const auto& now) { now(); return game.frame(); });
        run("it asked for the frame already", 16, [&](Game& game, const auto& now) {
            game.add();
            now();
            return game.frame();
        });
        run("with another time scale and all steps", 16, [&](Game& game, const auto& now) {
            now();
            LIBERAFX_CHECK(game.stage->add(*game.world, game[0], {kLbFrame, 0.5, kLbFrameAllSteps, 0}) == Result::Ok);
            return game.frame();
        });
        run("paused before", 16, [&](Game& game, const auto& now) {
            LIBERAFX_CHECK(game[0].setPaused(true) == Result::Ok);
            same(game.frame(), "a1.paused", "paused");
            now();
            return game.frame();
        });
        run("Finish and Stop after it", 16, [&](Game& game, const auto& now) {
            now();
            LIBERAFX_CHECK(game[0].finish(0) == Result::Ok && game[0].finish(-1) == Result::Ok && game[0].stop(sharedName("Other")) == Result::Ok);
            return game.frame();
        });
        run("a step by hand", 16, [&](Game& game, const auto& now) {
            now();
            auto* items = static_cast<StageItem*>(nullptr);
            auto count = std::size_t{};
            Player* one[]{&game[0]};
            LIBERAFX_CHECK(game.stage->beginStep(*game.world, one, 1, kLbFrame, 0, items, count) == Result::Ok);
            game.advance();
            const auto told = game.tell();
            LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
            return told;
        });
        run("on hold", 16, [&](Game& game, const auto& now) {
            LIBERAFX_CHECK(game[0].hold(true) == Result::Ok);
            now();
            LIBERAFX_CHECK(game.stage->gather(game[0]) == Result::Ok);
            LIBERAFX_CHECK(game[0].state() == PlayState::Finished && game[0].hold(false) == Result::Ok);
            return game.frame();
        });
        run("on hold for a moment", 16, [&](Game& game, const auto& now) {
            LIBERAFX_CHECK(game[0].hold(true) == Result::Ok);
            now();
            LIBERAFX_CHECK(game[0].hold(false) == Result::Ok);
            return game.frame();
        });
        run("in the handler of another one", 16, [&](Game& game, const auto& now) {
            game.handler = [&](const StageEvent&, const std::string& name) { if (name == "b1.paused") now(); };
            LIBERAFX_CHECK(game[1].setPaused(true) == Result::Ok);
            const auto told = game.frame();
            game.handler = nullptr;
            LIBERAFX_CHECK(told.rfind("b1.paused ", 0) == 0 && game[1].setPaused(false) == Result::Ok);
            same(game.frame(), "b1.resumed", "and on");
            return told.substr(10);
        });
        run("in its own handler", 16, [&](Game& game, const auto& now) {
            LIBERAFX_CHECK(game[0].setPaused(true) == Result::Ok);
            game.handler = [&](const StageEvent&, const std::string& name) { if (name == "a1.resumed") now(); };
            same(game.frame(), "a1.paused", "paused");
            LIBERAFX_CHECK(game[0].setPaused(false) == Result::Ok);
            const auto told = game.frame();
            game.handler = nullptr;
            LIBERAFX_CHECK(told.rfind("a1.resumed ", 0) == 0);
            return told.substr(11);
        });
        run("in its own handler, paused", 16, [&](Game& game, const auto& now) { // a paused effect is in no frame: with the next one
            LIBERAFX_CHECK(game[0].setPaused(true) == Result::Ok);
            game.handler = [&](const StageEvent&, const std::string& name) { if (name == "a1.paused") now(); };
            same(game.frame(), "a1.paused", "paused");
            game.handler = nullptr;
            return game.frame();
        });
        run("in the last handler of a frame that is not told to its end", 16, [&](Game& game, const auto& now) {
            LIBERAFX_CHECK(game[1].setPaused(true) == Result::Ok);
            game.add();
            auto* items = static_cast<StageItem*>(nullptr);
            auto count = std::size_t{};
            LIBERAFX_CHECK(game.stage->beginFrame(*game.world, kLbFrame, items, count) == Result::Ok);
            game.advance();
            same(game.tell(1), "b1.paused", "one event");
            now();
            LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
            LIBERAFX_CHECK(game.stage->beginFrame(*game.world, kLbFrame, items, count) == Result::Ok && count == 0);
            game.advance(); // nobody asked for this frame
            const auto told = game.tell();
            LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok && game[1].setPaused(false) == Result::Ok);
            same(game.frame(), "b1.resumed", "and on");
            return told;
        });
    }
}

// The render scopes: slots are used again, and what began and ended at once is not told.
void scopes()
{
    auto game = Game{1};
    LIBERAFX_CHECK(game.start(0, launch()) == Result::Ok);
    same(game.frame(), "a1.spawn", "the first stage");
    LIBERAFX_CHECK(game.drawn.size() == 1);
    for (auto index = 0; index < 7; ++index) (void)game.frame();
    LIBERAFX_CHECK(game.drawn.size() == 1 && game.drawn.count(0 + 1000000 * 'a') + game.drawn.count(1 + 1000000 * 'a') == 1);
    // A Force by the game: with the player, its scope goes at once.
    auto forced = SpawnableScope{};
    LIBERAFX_CHECK(game[0].stop() == Result::Ok);
    LIBERAFX_CHECK(game.start(0) == Result::Ok);
    auto instance = std::uint64_t{};
    game.handler = [&](const StageEvent& now, const std::string&) { if (now.lifecycle) instance = now.lifecycle->instanceId; };
    (void)game.frame();
    LIBERAFX_CHECK(game.drawn.size() == 1 && instance);
    forced.kind = SpawnableScopeKind::Instance;
    std::copy_n(id(42).begin(), 16, forced.containerId);
    forced.instanceId = instance;
    LIBERAFX_CHECK(game[0].host()->forceTerminate(forced) == Result::Ok);
    game.takeScopes(&game[0]);
    LIBERAFX_CHECK(game.drawn.empty());
    same(game.frame(), "a2.force", "and the game hears of it with the frame");
    // Longer than the instance lives in one step: nothing is drawn, and both are told.
    LIBERAFX_CHECK(game[0].stop() == Result::Ok && game.start(0) == Result::Ok);
    const auto before = game.scopeChanges;
    same(game.frame(5), "a2.gone a2.stopped+ a3.spawn a3.destroy a3.stop", "began and ended at once");
    LIBERAFX_CHECK(game.scopeChanges == before);
}

// More players than the world takes together, and a queue that is full.
void fullness()
{
    auto game = Game{4, 2};
    for (auto index = std::size_t{}; index < 4; ++index) LIBERAFX_CHECK(game.start(index) == Result::Ok);
    same(game.frame(), "a1.spawn b1.spawn c1.spawn d1.spawn", "the order does not change");
    for (auto index = std::size_t{}; index < 4; ++index) LIBERAFX_CHECK(game[index].effectTime() == kLbFrame);
    auto small = Game{1};
    LIBERAFX_CHECK(small.start(0, launch(), 1) == Result::Ok);
    same(small.frame(5), "a1.spawn a1.destroy a1.stop a1.spawn a1.destroy a1.stop a1.gone a1.ended", "nothing is lost with room for one event");
}

// Two games in one process, and the guard while one of them advances.
void twoGames()
{
    auto first = Game{1}, second = Game{1};
    LIBERAFX_CHECK(first.start(0) == Result::Ok && second.start(0) == Result::Ok);
    auto* items = static_cast<StageItem*>(nullptr);
    auto count = std::size_t{};
    first.add();
    second.add();
    LIBERAFX_CHECK(first.stage->beginFrame(*first.world, kLbFrame, items, count) == Result::Ok);
    LIBERAFX_CHECK(second.stage->beginFrame(*second.world, kLbFrame, items, count) == Result::Ok);
    const auto on = [](Game& game) {
        LIBERAFX_CHECK(game.world->claimOwnerThread() == Result::Ok && game.stage->advance() == Result::Ok);
    };
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__) // the build for the web cannot start a thread
    auto one = std::thread([&] { on(first); }), two = std::thread([&] { on(second); });
    one.join();
    two.join();
#else
    on(first);
    on(second);
#endif
    LIBERAFX_CHECK(first.world->claimOwnerThread() == Result::Ok && second.world->claimOwnerThread() == Result::Ok);
    first.takeScopes();
    second.takeScopes();
    same(second.tell(), "a1.spawn", "the second game");
    LIBERAFX_CHECK(second.stage->endFrame() == Result::Ok);
    LIBERAFX_CHECK(second[0].stop() == Result::Ok);
    same(first.tell(), "a1.spawn", "the first game hears nothing of it");
    LIBERAFX_CHECK(first.stage->endFrame() == Result::Ok);
    // A player belongs to one game.
    LIBERAFX_CHECK(second.start(0) == Result::Ok && first.stage->add(*first.world, second[0], {}) == Result::InvalidArgument);
}

// Once its lists have grown, a frame of playing effects takes no memory (#388).
void memory()
{
    auto game = Game{8};
    for (auto index = std::size_t{}; index < 8; ++index) LIBERAFX_CHECK(game.start(index, listening()) == Result::Ok);
    const auto frame = [&] {
        game.add(0.001);
        auto* items = static_cast<StageItem*>(nullptr);
        auto count = std::size_t{};
        LIBERAFX_CHECK(game.stage->beginFrame(*game.world, 0.001, items, count) == Result::Ok && count == 8);
        LIBERAFX_CHECK(game.stage->advance() == Result::Ok);
        const auto* changes = static_cast<const StageScopeChange*>(nullptr);
        LIBERAFX_CHECK(game.stage->scopes(changes, count) == Result::Ok);
        auto event = StageEvent{};
        while (game.stage->nextEvent(event)) {}
        LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
    };
    for (auto index = 0; index < 4; ++index) frame();
    const auto before = counting_allocator::allocations();
    for (auto index = 0; index < 100; ++index) frame();
    LIBERAFX_CHECK(counting_allocator::allocations() == before);
}

// A host of a pool goes back to it, and only starts anew there: it is neither freed nor made again.
void pooled()
{
    constexpr auto kLbCount = std::size_t{8};
    auto game = Game{kLbCount, 2 * kLbCount};
    auto options = SpawnableHostPoolOptions{};
    options.capacity = options.maximumCapacity = kLbCount;
    auto made = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(single(), options, made) == Result::Ok);
    const auto pool = std::shared_ptr<SpawnableHostPool>(std::move(made));
    for (auto round = 0; round < 3; ++round)
    {
        for (const auto& player : game.players)
        {
            auto needs = false;
            auto lease = SpawnableHostLease{};
            auto* source = static_cast<SpawnableHost*>(nullptr);
            LIBERAFX_CHECK(player->play(needs) == Result::Ok && needs && pool->acquire(lease, source) == Result::Ok);
            LIBERAFX_CHECK(player->begin(host::PlaybackHost(source, host::PreparedHostDeleter{pool, lease})) == Result::Ok);
        }
        (void)game.frame();
        for (const auto& player : game.players) LIBERAFX_CHECK(player->stop() == Result::Ok);
        auto* items = static_cast<StageItem*>(nullptr);
        auto count = std::size_t{};
        const auto before = counting_allocator::allocations();
        LIBERAFX_CHECK(game.stage->beginFrame(*game.world, kLbFrame, items, count) == Result::Ok);
        LIBERAFX_CHECK(pool->stats().active == 0 && pool->stats().available == kLbCount);
        if (round > 0) LIBERAFX_CHECK(counting_allocator::allocations() - before < kLbCount);
        game.advance();
        (void)game.tell();
        LIBERAFX_CHECK(game.stage->endFrame() == Result::Ok);
    }
}

// #647: far more events between two frames than the host keeps before it asks for a read (128). The stage reads them, also of an effect to
// which nobody listens: each is told once and in order, and no effect loses time.
void manyEvents()
{
    for (const auto flags : {0u, kLbFrameAllSteps})
    {
        auto game = Game(3);
        game[1].setHeard(0);
        for (auto index = std::size_t{}; index < 3; ++index) LIBERAFX_CHECK(game.start(index) == Result::Ok);
        (void)game.frame();
        auto before = std::array<double, 3>{};
        for (auto index = std::size_t{}; index < 3; ++index) before[index] = game[index].effectTime();
        auto born = std::vector<std::uint64_t>{};
        game.handler = [&](const StageEvent& event, const std::string& name) {
            LIBERAFX_CHECK(name == "a1.spawn");
            born.push_back(event.lifecycle->instanceId);
        };
        for (auto round = 0; round < 2; ++round)
        {
            for (auto index = 0; index < 1000; ++index)
                for (auto player = std::size_t{}; player < 2; ++player)
                    LIBERAFX_CHECK(game[player].host()->dispatchSignal(id(42).data()) == Result::Ok);
            for (auto index = std::size_t{}; index < 3; ++index)
                LIBERAFX_CHECK(game.stage->add(*game.world, game[index], {1.0 / 64, 1, flags, 0}) == Result::Ok);
            (void)game.frame(1.0 / 64);
            LIBERAFX_CHECK(born.size() == 1000u * (round + 1));
            for (auto index = std::size_t{}; index < 3; ++index)
            {
                const auto passed = game[index].effectTime() - before[index], wanted = (round + 1) / 64.0;
                if (passed != wanted) std::fprintf(stderr, "1000 events, flags %u: effect %zu went on by %g s, not %g s\n", flags, index, passed, wanted);
                LIBERAFX_CHECK(passed == wanted);
            }
        }
        LIBERAFX_CHECK(std::adjacent_find(born.begin(), born.end(), std::greater_equal<>{}) == born.end());
        LIBERAFX_CHECK(game[0].host()->activeCount() == 2001 && game[1].host()->activeCount() == 2001);
    }
}

// What a stage holds back goes, however the parts are destroyed.
void teardown()
{
    auto game = std::make_unique<Game>(2);
    LIBERAFX_CHECK(game->start(0) == Result::Ok && game->start(1) == Result::Ok);
    (void)game->frame();
    LIBERAFX_CHECK(game->world->instanceCount() == 2 && (*game)[0].stop() == Result::Ok);
    LIBERAFX_CHECK(game->world->instanceCount() == 1); // it has left the world, though its host waits for the next frame
    game->stage.reset();
    game->players.clear();
    game.reset();
}
} // namespace

int main()
{
    plays();
    frameLengths();
    errors();
    order();
    handlers();
    brokenFrames();
    playerOutlivesItsWorld();
    whileDrawing();
    held();
    killedBetweenFrames();
    scopes();
    fullness();
    twoGames();
    memory();
    pooled();
    manyEvents();
    teardown();
    std::puts("stage: ok");
    return 0;
}
