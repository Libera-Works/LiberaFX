// #289 (docs/design/instance-tags-and-time.md): game tags, the world's game-tag operations and Stop with a Signal name.
// Arguments: a package with a Game I/O input Signal "trigger" (CpuPool-gameio.lfxp) and one without Game I/O
// (CpuFountain-aot-100.lfxp).
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::game_tag_tests
{
void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}
void check(Result result, const char *message = "call failed")
{
    if (result != Result::Ok) throw std::runtime_error(std::string(message) + " (result " +
                                                       std::to_string(static_cast<int>(result)) + ")");
}
SpawnablePackage load(const char *path, const char *gameTagsJson)
{
    auto stream = std::ifstream(path, std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    require(!bytes.empty(), "Fixture missing.");
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package), "load");
    if (gameTagsJson)
    {
        // The converter writes "gameTags" into the root render configuration; put it there the same way.
        auto &render = package.rootRenderConfiguration;
        auto text = std::string(render.begin(), render.end());
        const auto member = std::string("\"gameTags\":") + gameTagsJson;
        if (text.empty() || text == "{}") text = "{" + member + "}";
        else text.insert(text.find('{') + 1, member + ",");
        render.assign(text.begin(), text.end());
    }
    return package;
}
std::unique_ptr<SpawnableHost> host(const char *path, const char *gameTagsJson = nullptr)
{
    auto out = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(load(path, gameTagsJson), SpawnableHostOptions{}, out), "create");
    return out;
}
GameTagQuery query(const std::vector<const char *> &tags, bool all = false, const std::vector<const char *> &exclude = {})
{
    auto out = GameTagQuery{};
    out.tags = tags.data();
    out.tagCount = tags.size();
    out.matchAll = all;
    out.exclude = exclude.data();
    out.excludeCount = exclude.size();
    return out;
}
std::vector<SpawnableHost *> find(EffectWorld &world, const GameTagQuery &q)
{
    auto hosts = std::vector<SpawnableHost *>(8);
    auto count = std::size_t{};
    check(world.findByGameTags(q, hosts.data(), hosts.size(), count), "find");
    hosts.resize(count);
    return hosts;
}
bool contains(const std::vector<SpawnableHost *> &hosts, const SpawnableHost *host)
{
    return std::find(hosts.begin(), hosts.end(), host) != hosts.end();
}

void matching()
{
    const auto test = [](const char *tag, const char *queryTag) { return gameTagMatches(tag, std::strlen(tag), queryTag); };
    require(test("Battle", "Battle"), "Equal tags match.");
    require(test("Battle.Enemy", "Battle"), "A child matches its parent.");
    require(test("Battle.Enemy.Boss", "Battle.Enemy"), "A grandchild matches.");
    require(!test("Battle", "Battle.Enemy"), "A parent does not match its child.");
    require(!test("BattleField", "Battle"), "A longer name is not a child.");
    require(!test("Battle", ""), "An empty query tag matches nothing.");
}

void tags(const char *gameIo)
{
    auto effect = host(gameIo, "[\"Battle.Field\",\"Battle.Field\"]");
    require(effect->gameTagCount() == 1 && std::string(effect->gameTag(0)) == "Battle.Field",
            "The package's game tags load once each.");
    const char *creation[] = {"Player.Buff", "Battle.Field", "Player.Buff"};
    check(effect->setGameTags(creation, 3), "setGameTags");
    require(effect->gameTagCount() == 2 && std::string(effect->gameTag(1)) == "Player.Buff" && !effect->gameTag(2),
            "Creation tags join the package's, each once.");
    check(effect->setGameTags(nullptr, 0), "clear");
    require(effect->gameTagCount() == 1, "Replacing the creation tags keeps the package's.");
    const char *empty[] = {""};
    require(effect->setGameTags(empty, 1) == Result::InvalidArgument, "An empty tag is refused.");
    auto many = std::vector<std::string>(kLbMaxGameTags + 1);
    auto pointers = std::vector<const char *>{};
    for (auto index = std::size_t{}; index < many.size(); ++index)
    {
        many[index] = "Tag" + std::to_string(index);
        pointers.push_back(many[index].c_str());
    }
    require(effect->setGameTags(pointers.data(), pointers.size()) == Result::InvalidArgument, "Too many tags are refused.");
    require(effect->gameTagCount() == 1, "A refused call changes nothing.");
}

void operations(const char *gameIo, const char *fountain)
{
    auto enemy = host(gameIo, "[\"Battle.Enemy\"]");
    auto buff = host(fountain);
    auto plain = host(fountain);
    const char *buffTags[] = {"Player.Buff"};
    check(buff->setGameTags(buffTags, 1));
    auto world = std::unique_ptr<EffectWorld>{};
    check(EffectWorld::create(EffectWorldOptions{}, world), "world");
    auto frames = std::vector<EffectFrame>(3);
    frames[0].host = enemy.get();
    frames[1].host = buff.get();
    frames[2].host = plain.get();
    auto time = 0.0;
    const auto advance = [&](int count) {
        for (auto step = 0; step < count; ++step)
        {
            for (auto &frame : frames) { frame.time = time; frame.delta = time > 0 ? 1.0 / 60 : 0; }
            check(world->advance(frames.data(), frames.size(), 1 / 60.0), "advance");
            for (const auto &frame : frames) check(frame.result, "frame");
            time += 1.0 / 60;
        }
    };
    advance(10);
    require(world->instanceCount() == 3, "The world keeps every host it advanced.");
    require(enemy->linkedEffectWorld() == world.get(), "A host knows its world.");

    // Queries: any (default), all, exclude, empty.
    auto found = find(*world, query({"Battle"}));
    require(found.size() == 1 && found[0] == enemy.get(), "Any: a parent tag finds its children.");
    require(find(*world, query({"Battle", "Player"})).size() == 2, "Any of two tags.");
    require(find(*world, query({"Battle", "Player"}, true)).empty(), "All of two tags.");
    found = find(*world, query({}, false, {"Player"}));
    require(found.size() == 2 && !contains(found, buff.get()), "Empty tags match all; exclude removes.");
    auto count = std::size_t{};
    check(world->findByGameTags(query({}), nullptr, 0, count));
    require(count == 3, "Find counts past its capacity.");

    // Hide: no drawing, the simulation goes on.
    auto result = GameTagOperationResult{};
    check(world->applyGameTagOperation(query({"Player"}), GameTagOperation::Hide, nullptr, result));
    require(result.matched == 1 && buff->displayHidden() && buff->hidden() && !plain->displayHidden(), "Hide by tag.");
    const auto buffBefore = buff->timeSnapshot().effectTime;
    advance(5);
    require(buff->timeSnapshot().effectTime > buffBefore, "A hidden effect keeps simulating.");

    // Hide and freeze: effect time stands still; Show resumes without catching up.
    check(world->applyGameTagOperation(query({}, false, {"Player", "Battle"}), GameTagOperation::HideAndFreeze, nullptr,
                                       result));
    require(result.matched == 1 && plain->frozen() && plain->displayHidden(), "Hide and freeze by exclude.");
    const auto plainBefore = plain->timeSnapshot().effectTime;
    advance(30);
    require(plain->timeSnapshot().effectTime == plainBefore, "A frozen effect's time stands still.");
    check(world->applyGameTagOperation(query({}), GameTagOperation::Show, nullptr, result));
    require(result.matched == 3 && !plain->frozen() && !plain->displayHidden() && !buff->displayHidden(), "Show.");
    advance(1);
    const auto resumed = plain->timeSnapshot().effectTime - plainBefore;
    require(resumed > 0 && resumed < 2.0 / 60, "Unfreezing resumes by one frame, without catching up.");

    // Stop with a Signal name: the effect that listens gets it once, the others are killed.
    check(world->applyGameTagOperation(query({}), GameTagOperation::Stop, "trigger", result));
    require(result.matched == 3 && result.signalled == 1 && result.killed == 2, "Stop: one signalled, two killed.");
    require(!enemy->stopped() && buff->stopped() && plain->stopped(), "Who listens is not killed.");
    auto outcome = StopOutcome::Killed;
    check(enemy->stopWithSignal("trigger", outcome));
    require(outcome == StopOutcome::AlreadySignalled, "A second Stop sends nothing again.");
    check(world->applyGameTagOperation(query({"Battle"}), GameTagOperation::Stop, "trigger", result));
    require(result.signalled == 0 && result.killed == 0 && !enemy->stopped(), "Repeated Stop is harmless.");
    check(world->applyGameTagOperation(query({"Battle"}), GameTagOperation::Stop, "", result));
    require(result.killed == 1 && enemy->stopped(), "An empty Signal name kills.");
    check(world->applyGameTagOperation(query({}), GameTagOperation::Stop, nullptr, result));
    require(result.matched == 3 && result.killed == 0, "Stopped instances are left alone.");

    // A destroyed host leaves the world; a destroyed world unlinks its hosts.
    buff.reset();
    require(world->instanceCount() == 2, "A destroyed host leaves the world.");
    world.reset();
    require(!enemy->linkedEffectWorld() && !plain->linkedEffectWorld(), "A destroyed world unlinks its hosts.");
}

void stopWithoutWorld(const char *gameIo, const char *fountain)
{
    auto effect = host(fountain);
    check(effect->advance(0, 0));
    auto outcome = StopOutcome::Signalled;
    check(effect->stopWithSignal("trigger", outcome));
    require(outcome == StopOutcome::Killed && effect->stopped(), "No Signal input of that name: killed.");
    outcome = StopOutcome::Killed;
    require(effect->stopWithSignal("trigger", outcome) == Result::Ok && outcome == StopOutcome::AlreadySignalled &&
                effect->stop() == Result::Ok && effect->finish(-1) == Result::Ok,
            "Ending a stopped effect again does nothing.");
    auto listener = host(gameIo);
    check(listener->advance(0, 0));
    check(listener->stopWithSignal("missing", outcome));
    require(outcome == StopOutcome::Killed, "An unknown Signal name kills.");
    auto prepared = host(gameIo); // hears nothing before its start step
    check(prepared->stopWithSignal("trigger", outcome));
    require(outcome == StopOutcome::Killed && prepared->stopped(), "An effect that has not started is killed.");
}

void poolRelease(const char *gameIo)
{
    const auto package = load(gameIo, "[\"Battle\"]");
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 1;
    options.maximumCapacity = 1;
    check(SpawnableHostPool::create(package, options, pool), "pool");
    auto lease = SpawnableHostLease{};
    auto *effect = static_cast<SpawnableHost *>(nullptr);
    check(pool->acquire(lease, effect), "acquire");
    const char *creation[] = {"Player"};
    check(effect->setGameTags(creation, 1));
    check(effect->setHidden(true));
    check(effect->setFrozen(true));
    auto world = std::unique_ptr<EffectWorld>{};
    check(EffectWorld::create(EffectWorldOptions{}, world), "world");
    auto frame = EffectFrame{effect, 0, 0};
    check(world->advance(&frame, 1, 1 / 60.0));
    require(world->instanceCount() == 1, "Pooled host kept.");
    check(pool->release(lease), "release");
    require(world->instanceCount() == 0, "A released host leaves the world.");
    check(pool->acquire(lease, effect), "acquire again");
    require(effect->gameTagCount() == 1 && std::string(effect->gameTag(0)) == "Battle" && !effect->hidden() &&
                !effect->frozen(),
            "A reused host starts with the package's tags only, shown and running.");
    check(pool->release(lease), "release again");
}
} // namespace liberafx::game_tag_tests

int main(int argc, char **argv)
{
    using namespace liberafx::game_tag_tests;
    try
    {
        matching();
        if (argc < 3)
        {
            std::cout << "Game tag matching passed; fixture checks need <gameio.lfxp> <fountain.lfxp>.\n";
            return 0;
        }
        tags(argv[1]);
        operations(argv[1], argv[2]);
        stopWithoutWorld(argv[1], argv[2]);
        poolRelease(argv[1]);
        std::cout << "Game tags, queries, hide / freeze / show and Stop with a Signal name agree.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
