// #369 (docs/design/root-as-spawnable.md): a Signal of an owner's graph in the running instances of its groups.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbGeneratorPool.h"
#include <map>
#include <memory>
#include <vector>

namespace {
using namespace liberafx;
using namespace scoped_package_fixture;
using namespace scope_life_packages;
using HostPtr = std::unique_ptr<SpawnableHost>;

auto start(SpawnablePackage data) -> HostPtr
{
    auto host = HostPtr{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(data), {}, host) == Result::Ok && host->advance(0, 0) == Result::Ok);
    return host;
}
struct Spawned final { std::uint8_t container = 0; GeneratorInstanceId id = 0, parent = 0; };
auto spawns(SpawnableHost& host) -> std::vector<Spawned>
{
    auto out = std::vector<Spawned>{};
    auto event = SpawnableHostEvent{};
    while (host.popEvent(event))
        if (event.kind == SpawnableHostEventKind::Spawn)
            out.push_back({event.containerId[15], event.instanceId, event.parentInstanceId});
    return out;
}
auto input(std::uint8_t proxy, std::uint8_t node) -> SpawnablePackageSignalPort
{
    auto port = SpawnablePackageSignalPort{};
    port.portId = "input-" + std::to_string(proxy);
    port.proxyNodeId = id(proxy);
    port.templateNodeId = id(node);
    return port;
}
// The root's Signal 60 enters the group 42, whose graph spawns its inner group 50 with it.
auto spawnsInside() -> SpawnablePackage
{
    auto data = single();
    data.parentBytecode = program({}, {{42, id(77)}, {60, id(81)}});
    data.templates[0].bytecode = program({{1, 4}}, {{2, kLbSignalPassthroughTypeId}, {50, id(79)}});
    data.templates[0].signalInputs = std::vector<SpawnablePackageSignalPort>{input(60, 50)};
    auto inner = child(50, 79, 5);
    inner.parentContainerId = id(42);
    data.templates.push_back(std::move(inner));
    return data;
}

// What an instance starts belongs to it: with two running, each gets an inner instance of its own.
void spawnBelongsToTheInstance()
{
    auto host = start(spawnsInside());
    LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->dispatchSignal(id(42).data()) == Result::Ok);
    const auto outer = spawns(*host);
    LIBERAFX_CHECK(outer.size() == 2);
    LIBERAFX_CHECK(host->advance(2, 1) == Result::Ok && host->dispatchSignal(id(60).data()) == Result::Ok);
    const auto inner = spawns(*host);
    LIBERAFX_CHECK(inner.size() == 2 && inner[0].container == 50 && inner[1].container == 50);
    LIBERAFX_CHECK(inner[0].parent == outer[0].id && inner[1].parent == outer[1].id);
    // The Signal's owner is the root again: its next spawn is a group of the effect.
    LIBERAFX_CHECK(host->dispatchSignal(id(42).data()) == Result::Ok);
    const auto next = spawns(*host);
    LIBERAFX_CHECK(next.size() == 1 && next[0].container == 42 && next[0].parent == 0);
    // An end of the first group takes its inner instance with it, and only that one.
    LIBERAFX_CHECK(host->activeCount() == 5);
    auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, outer[0].id};
    scope.containerId[15] = 42;
    LIBERAFX_CHECK(host->forceTerminate(scope) == Result::Ok && host->activeCount() == 3);
}

// The Signal goes on: root 60 -> group 42 (its node 61) -> inner group 50, whose graph spawns the innermost 51.
void signalGoesOnInside()
{
    auto data = spawnsInside();
    data.templates[0].bytecode = program({{1, 4}}, {{2, kLbSignalPassthroughTypeId}, {50, id(79)}, {61, id(82)}});
    data.templates[0].signalInputs = std::vector<SpawnablePackageSignalPort>{input(60, 61)};
    data.templates[0].lifecycle->onStartNodeId = id(50);
    data.templates[1].bytecode = program({{1, 5}}, {{2, kLbSignalPassthroughTypeId}, {51, id(80)}});
    data.templates[1].signalInputs = std::vector<SpawnablePackageSignalPort>{input(61, 51)};
    auto innermost = child(51, 80, 5);
    innermost.parentContainerId = id(50);
    data.templates.push_back(std::move(innermost));
    auto host = start(std::move(data));
    LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->dispatchSignal(id(42).data()) == Result::Ok);
    auto parents = std::map<GeneratorInstanceId, int>{};
    for (const auto& item : spawns(*host))
        if (item.container == 50) parents[item.id] = 0;
    LIBERAFX_CHECK(parents.size() == 2);
    LIBERAFX_CHECK(host->advance(2, 1) == Result::Ok && host->dispatchSignal(id(60).data()) == Result::Ok);
    const auto innermostSpawns = spawns(*host);
    LIBERAFX_CHECK(innermostSpawns.size() == 2);
    for (const auto& item : innermostSpawns) LIBERAFX_CHECK(item.container == 51 && ++parents.at(item.parent) == 1);
}

// The value that came with a Signal: the graph reads it in that call, and an equal older value is applied again later.
void valueArrivesWithTheSignal()
{
    auto seen = std::vector<double>{};
    auto answer = CustomNodeDescriptor{};
    answer.typeId[15] = 77;
    answer.abiVersion = 1;
    answer.execution = CustomExecution::Signal;
    answer.inputCount = 1;
    answer.inputTypes[0] = 1;
    answer.branchCount = 1;
    answer.context = &seen;
    answer.function = [](CustomNodeInvocation& call) noexcept {
        static_cast<std::vector<double>*>(call.context)->push_back(call.inputs[0]);
        call.selectedBranch = 0;
        return Result::Ok;
    };
    auto simple = binary(2);
    constant(simple, 0, id(1), 5);
    signal(simple, 1, id(2), id(77));
    constexpr auto kLbSecond = std::size_t{16 + 256};
    simple[kLbSecond + 18] = 1;           // one input,
    write32(simple, kLbSecond + 48, 0);   // the first node's
    simple[kLbSecond + 52] = 1;           // Float
    const auto bytes = runtime_test_fixture::promoteSimpleProgram(simple, &answer, 1);
    auto bindings = std::array<CustomNodeBinding, 2>{};
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), &answer, 1, bindings.data(), bindings.size(), program) == Result::Ok);

    auto follows = false;
    const auto one = id(1), two = id(2), none = id(9);
    const auto raw = [](const Id& node) { return reinterpret_cast<const std::uint8_t(*)[16]>(&node); };
    LIBERAFX_CHECK(program.followsInCall(raw(one), 1, one.data(), follows) == Result::Ok && follows);
    LIBERAFX_CHECK(program.followsInCall(raw(one), 1, two.data(), follows) == Result::Ok && !follows);
    LIBERAFX_CHECK(program.followsInCall(raw(none), 1, one.data(), follows) == Result::NodeNotFound && !follows);

    auto pool = std::unique_ptr<GeneratorPool>{};
    LIBERAFX_CHECK(GeneratorPool::create(program, id(42).data(), 2, 65536, 8, pool) == Result::Ok);
    LIBERAFX_CHECK(pool->configureLifecycle({}) == Result::Ok);
    auto instance = GeneratorInstanceId{};
    LIBERAFX_CHECK(pool->spawn(0, nullptr, 0, instance) == Result::Ok);
    auto live = GeneratorCapture{};
    live.nodeId[15] = 1;
    live.value = 3;
    LIBERAFX_CHECK(pool->setLive(instance, &live, 1) == Result::Ok && pool->start(instance) == Result::Ok);
    auto fired = live;
    fired.value = 7;
    const auto dispatch = [&](const GeneratorSignalEntry& entry) { return pool->dispatchSignalOwned(two.data(), 0, 100, 0, entry); };
    LIBERAFX_CHECK(dispatch({}) == Result::Ok && dispatch({nullptr, nullptr, &fired, 1}) == Result::Ok && dispatch({}) == Result::Ok);
    LIBERAFX_CHECK(seen == (std::vector<double>{3, 7, 7}));
    LIBERAFX_CHECK(pool->setLive(instance, &live, 1) == Result::Ok && pool->evaluate(instance, 1) == Result::Ok);
    double value[4]{};
    auto width = std::uint8_t{};
    LIBERAFX_CHECK(pool->value(instance, one.data(), value, width) == Result::Ok && value[0] == 3);
}

// The root's node 70 has no wire; the group 42 gives it its age (its node 91).
auto givesItsAge() -> SpawnablePackage
{
    auto data = single();
    data.parentBytecode = program({{70, -1}}, {{42, id(77)}});
    auto route = SpawnablePackageValueRoute{};
    route.sourceContainerId = id(42);
    route.sourceNodeId = id(91);
    route.targetNodeId = id(70);
    route.width = 1;
    data.valueRoutes.push_back(route);
    return data;
}

// Without a Signal: the youngest running instance's value after each step; with none left the last value stays.
void youngestInstanceGivesItsValue()
{
    auto host = start(givesItsAge());
    const auto atRoot = [&] {
        double value[4]{};
        auto width = std::uint8_t{};
        LIBERAFX_CHECK(host->rootValue(id(70).data(), value, width) == Result::Ok && width == 1);
        return value[0];
    };
    LIBERAFX_CHECK(host->advance(0.5, 0.5) == Result::Ok && atRoot() == 0.5);
    LIBERAFX_CHECK(host->advance(1, 0.5) == Result::Ok && atRoot() == 1);
    LIBERAFX_CHECK(host->dispatchSignal(id(42).data()) == Result::Ok); // a second one, from t = 1
    LIBERAFX_CHECK(host->advance(1.5, 0.5) == Result::Ok && atRoot() == 0.5);
    LIBERAFX_CHECK(host->advance(2.5, 1) == Result::Ok && atRoot() == 1.5 && host->activeCount() == 1);
    LIBERAFX_CHECK(host->advance(3.5, 1) == Result::Ok && host->activeCount() == 0);
    const auto last = atRoot();
    LIBERAFX_CHECK(last >= 1.5 && host->advance(4, 0.5) == Result::Ok && atRoot() == last);
}

void badValueRoutesAreRefused()
{
    const auto refused = [](auto change) {
        auto data = givesItsAge();
        change(data.valueRoutes[0]);
        auto host = HostPtr{};
        const auto result = SpawnableHost::create(std::move(data), {}, host);
        return result == Result::InvalidBinary || (result == Result::Ok && host->advance(0, 0) == Result::InvalidBinary);
    };
    LIBERAFX_CHECK(refused([](auto& route) { route.sourceNodeId = id(9); }));
    LIBERAFX_CHECK(refused([](auto& route) { route.targetNodeId = id(9); }));
    LIBERAFX_CHECK(refused([](auto& route) { route.signalNodeId = id(3); })); // not a Signal that leaves the group
}

// A group's pool with one number (node 1) and one Signal (node 2) that leaves the group with that number.
struct SignalPool final {
    // The code reads these three as long as it lives.
    CustomNodeDescriptor pass{};
    std::vector<std::uint8_t> bytes;
    std::array<CustomNodeBinding, 2> bindings{};
    Program code;
    std::unique_ptr<GeneratorPool> pool; // goes before the code

    explicit SignalPool(bool origins)
    {
        pass.typeId[15] = 77;
        pass.abiVersion = 1;
        pass.execution = CustomExecution::Signal;
        pass.branchCount = 1;
        pass.function = [](CustomNodeInvocation& call) noexcept {
            call.selectedBranch = 0;
            return Result::Ok;
        };
        auto simple = binary(2);
        constant(simple, 0, id(1), 0);
        signal(simple, 1, id(2), id(77));
        bytes = runtime_test_fixture::promoteSimpleProgram(simple, &pass, 1);
        LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), &pass, 1, bindings.data(), bindings.size(), code) == Result::Ok);
        LIBERAFX_CHECK(GeneratorPool::create(code, id(42).data(), 4, 65536, 4, pool) == Result::Ok);
        LIBERAFX_CHECK(pool->configureLifecycle({}) == Result::Ok);
        LIBERAFX_CHECK(pool->setSignalOutputs(id(2).data(), 1) == Result::Ok);
        auto carried = GeneratorSignalValue{};
        carried.signalNodeId[15] = 2;
        carried.sourceNodeId[15] = 1;
        carried.width = 1;
        LIBERAFX_CHECK(pool->setSignalValues(&carried, 1, 0) == Result::InvalidArgument);
        LIBERAFX_CHECK(pool->setSignalValues(&carried, 1, 1, origins) == Result::Ok);
    }
};

// A queued Signal keeps the value it was fired with, also when the queue closes up behind an instance that is stopped.
void queuedSignalKeepsItsValue()
{
    auto made = SignalPool(false);
    auto& pool = made.pool;
    GeneratorInstanceId instances[2]{};
    auto live = GeneratorCapture{};
    live.nodeId[15] = 1;
    for (auto& instance : instances) {
        LIBERAFX_CHECK(pool->spawn(0, nullptr, 0, instance) == Result::Ok);
        live.value += 10;
        LIBERAFX_CHECK(pool->setLive(instance, &live, 1) == Result::Ok && pool->start(instance) == Result::Ok);
    }
    LIBERAFX_CHECK(pool->dispatchSignalOwned(id(2).data(), 0, 100, 0) == Result::Ok);
    live.value = 99;
    LIBERAFX_CHECK(pool->writeNow(instances[1], &live, 1) == Result::Ok);
    LIBERAFX_CHECK(pool->forceTerminate(instances[0]) == Result::Ok);
    auto event = GeneratorSignalEvent{};
    auto value = 0.0;
    LIBERAFX_CHECK(pool->popSignalEvent(event, &value) && event.instanceId == instances[1] && value == 20);
    LIBERAFX_CHECK(!pool->popSignalEvent(event, &value));
}

// A pool that was given back plays like a new one: the same ids, seeds, events and counts, whatever the play before left.
void reusedPoolIsLikeANewOne()
{
    const auto play = [](GeneratorPool& pool) {
        auto record = std::vector<double>{};
        for (auto spawn = 0; spawn < 5; ++spawn) {
            auto instance = GeneratorInstanceId{};
            LIBERAFX_CHECK(pool.spawn(spawn, nullptr, 0, instance) == Result::Ok);
            LIBERAFX_CHECK(!instance || pool.start(instance) == Result::Ok);
            record.push_back(static_cast<double>(instance));
        }
        LIBERAFX_CHECK(pool.enqueueSpawnTagged(5, nullptr, 0, 3) == Result::Ok);
        LIBERAFX_CHECK(pool.dispatchSignalOwned(id(2).data(), 4, 100, 0) == Result::Ok);
        record.insert(record.end(), {static_cast<double>(pool.pendingEventCount()), static_cast<double>(pool.pendingSignalEventCount()),
            static_cast<double>(pool.activeCount()), static_cast<double>(pool.leftOut(false)), static_cast<double>(pool.leftOut(true)),
            static_cast<double>(pool.hasPendingWork()), static_cast<double>(pool.hasDeferredSignals())});
        auto event = GeneratorEvent{};
        while (pool.popEvent(event)) record.insert(record.end(), {static_cast<double>(event.kind), static_cast<double>(event.instanceId),
            event.startTime, static_cast<double>(event.seed)});
        auto sent = GeneratorSignalEvent{};
        double lanes[2]{};
        while (pool.popSignalEvent(sent, lanes)) record.insert(record.end(), {static_cast<double>(sent.instanceId), sent.time,
            static_cast<double>(sent.sender), lanes[0], lanes[1]});
        return record;
    };
    auto fresh = SignalPool(true), used = SignalPool(true);
    LIBERAFX_CHECK(fresh.pool->leaveOutPastLimits() == Result::Ok && used.pool->leaveOutPastLimits() == Result::Ok);
    const auto wanted = play(*fresh.pool);
    for (auto round = 0; round < 3; ++round) {
        LIBERAFX_CHECK(play(*used.pool) == wanted);
        // What a play can leave: a sender, an origin, a value, waiting spawns and events, one that ends.
        used.pool->setSignalSender(7);
        used.pool->setSignalOrigin(5);
        auto left = GeneratorCapture{};
        left.nodeId[15] = 1;
        left.value = 30;
        LIBERAFX_CHECK(used.pool->setLive(2, &left, 1) == Result::Ok);
        LIBERAFX_CHECK(used.pool->dispatchSignalOwned(id(2).data(), 4, 100, 0) == Result::Ok);
        LIBERAFX_CHECK(used.pool->closeSignals(1) == Result::Ok && used.pool->stop(3) == Result::Ok);
        LIBERAFX_CHECK(used.pool->resetForPoolReuse() == Result::Ok);
    }
}
} // namespace

int main()
{
    youngestInstanceGivesItsValue();
    badValueRoutesAreRefused();
    queuedSignalKeepsItsValue();
    reusedPoolIsLikeANewOne();
    valueArrivesWithTheSignal();
    spawnBelongsToTheInstance();
    signalGoesOnInside();
    return 0;
}
