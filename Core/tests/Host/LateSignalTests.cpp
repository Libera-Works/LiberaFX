// #369 (docs/design/root-as-spawnable.md): Signals of an inner group that reach a group which is over but still waits for it.
// The owner acts on them as the effect's root does while it ends, and none of them stops the effect.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include <memory>

namespace {
using namespace liberafx;
using namespace scoped_package_fixture;
using namespace scope_life_packages;

struct Heard final { int signals = 0, inner = 0, late = 0, ended = 0; };

// Advances to each time in turn and counts what the outer group (42) and the groups in it (50, 51) report from `from` on.
auto play(SpawnablePackage data, double from, double to) -> Heard
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(data), {}, host) == Result::Ok);
    auto heard = Heard{};
    constexpr auto kLbStep = 0.25;
    for (auto time = 0.0; time <= to; time += kLbStep) {
        LIBERAFX_CHECK(host->advance(time, time == 0 ? 0 : kLbStep) == Result::Ok);
        auto event = SpawnableHostEvent{};
        while (host->popEvent(event)) {
            if (time < from) continue;
            const auto outer = event.containerId[15] == 42;
            heard.signals += outer && event.kind == SpawnableHostEventKind::Signal;
            heard.ended += outer && event.kind == SpawnableHostEventKind::Destroy;
            heard.inner += event.containerId[15] == 50 && event.kind == SpawnableHostEventKind::Destroy;
            heard.late += event.containerId[15] == 51 && event.kind == SpawnableHostEventKind::Spawn;
        }
    }
    LIBERAFX_CHECK(host->activeCount() == 0);
    return heard;
}
// The Signal 2 of the group 50 starts the node `target` of the outer group.
void route(SpawnablePackage& data, std::uint8_t target)
{
    auto item = SpawnablePackageSignalRoute{};
    item.sourceContainerId = id(50);
    item.sourceNodeId = id(2);
    item.targetNodeId = id(target);
    data.signalRoutes.push_back(item);
}
// The outer group is over at 2 s, its inner group at innerLife. Neither has particles.
auto held(double innerLife) -> SpawnablePackage
{
    auto data = nested();
    data.onDestroyNodeId.reset();
    data.cpuPrograms.clear();
    data.templates[0].cpuPrograms.clear();
    data.templates[0].lifecycle->ownerDestroyNodeId.reset();
    data.templates[1].cpuPrograms.clear();
    data.templates[1].bytecode = child(50, 79, innerLife).bytecode;
    return data;
}
void withLateGroup(SpawnablePackage& data)
{
    data.templates[0].bytecode = program({{1, 2}}, {{2, kLbSignalPassthroughTypeId}, {50, id(79)}, {51, id(80)}});
    auto late = child(51, 80, 1);
    late.parentContainerId = id(42);
    data.templates.push_back(std::move(late));
}

void ownerDestroyReachesTheOwner()
{
    auto data = held(3);
    route(data, 2);
    const auto heard = play(std::move(data), 2, 5);
    LIBERAFX_CHECK(heard.signals == 1 && heard.inner == 1 && heard.ended == 1);
}
// Two of them in one step, and the owner starts a group with each: its Destroy waits for both.
void ownerStartsAGroup()
{
    auto data = held(3);
    withLateGroup(data);
    route(data, 51);
    route(data, 2);
    route(data, 51);
    const auto heard = play(std::move(data), 2, 5);
    LIBERAFX_CHECK(heard.signals == 1 && heard.late == 2 && heard.ended == 1);
}
#ifndef LIBERAFX_BEFORE_SCOPES // On Destroy inside a group is new with #369
// On Destroy of the inner group comes a second after the owner's Life Time.
void onDestroyReachesTheOwner()
{
    auto data = held(3);
    data.templates[1].lifecycle->ownerDestroyNodeId.reset();
    data.templates[1].onDestroyNodeId = id(2);
    withLateGroup(data);
    route(data, 2);
    route(data, 51);
    const auto heard = play(std::move(data), 2.25, 6);
    LIBERAFX_CHECK(heard.signals == 1 && heard.late == 1 && heard.ended == 1);
}
// Both ways, a second apart: the owner runs on after the first Signal and hears the second.
void bothReachTheOwner()
{
    auto data = held(3);
    data.templates[1].onDestroyNodeId = id(2);
    route(data, 2);
    const auto heard = play(std::move(data), 2, 5);
    LIBERAFX_CHECK(heard.signals == 2 && heard.ended == 1);
}
// The owner's own On Destroy still comes once, after the late Signal.
void ownerHasOnDestroyToo()
{
    auto data = held(3);
    data.templates[0].onDestroyNodeId = id(2);
    route(data, 2);
    const auto heard = play(std::move(data), 2, 5);
    LIBERAFX_CHECK(heard.signals == 2 && heard.ended == 1);
}
// An Effect node in the group: it is idle from its first step, and over with its inner group, a second after its owner.
void effectNodeReachesTheOwner()
{
    auto data = held(3);
    data.templates[1].lifecycle->lifeNodeId.reset();
    data.templates[1].lifecycle->onStartNodeId = id(52);
    data.templates[1].endWhenIdle = true;
    data.templates[1].bytecode = program({{1, 1}}, {{2, kLbSignalPassthroughTypeId}, {52, id(83)}});
    data.templates[1].onDestroyNodeId = id(2);
    auto innermost = child(52, 83, 3);
    innermost.parentContainerId = id(50);
    data.templates.push_back(std::move(innermost));
    route(data, 2);
    const auto heard = play(std::move(data), 2, 6);
    LIBERAFX_CHECK(heard.signals == 1 && heard.inner == 1 && heard.ended == 1); // it was ending: no Owner Destroy
}
#endif
// Destroy of an inner group that starts another one, after the owner's Life Time.
void destroyStartsAGroup()
{
    auto data = held(3);
    withLateGroup(data);
    auto next = SpawnablePackageDestroyRoute{};
    next.sourceContainerId = id(50);
    next.targetContainerId = id(51);
    data.destroyRoutes.push_back(next);
    const auto heard = play(std::move(data), 2, 6);
    LIBERAFX_CHECK(heard.late == 1 && heard.ended == 1);
}
} // namespace

int main()
{
    destroyStartsAGroup();
    ownerDestroyReachesTheOwner();
    ownerStartsAGroup();
#ifndef LIBERAFX_BEFORE_SCOPES
    onDestroyReachesTheOwner();
    bothReachTheOwner();
    ownerHasOnDestroyToo();
    effectNodeReachesTheOwner();
#endif
    std::puts("late signals: ok");
    return 0;
}
