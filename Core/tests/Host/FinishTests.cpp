// #290 (docs/design/game-api.md §6): Finish, its time, and what it does that Stop does not.
#include "../Package/PackageBlockEncoder.h"
#include "../Package/ScopedPackageFixture.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

namespace {
using namespace liberafx;
using namespace scoped_package_fixture;
using Kind = SpawnableHostEventKind;
using HostPtr = std::unique_ptr<SpawnableHost>;

// The child (Life Time 2 s) answers Owner Destroy with its output Signal; On Destroy of the root spawns another child.
auto signalling(bool delayedRoute = false) -> SpawnablePackage {
  auto data = package(delayedRoute);
  data.templates[0].lifecycle->ownerDestroyNodeId = id(2);
  data.onDestroyNodeId = id(42);
  return data;
}
auto start(SpawnablePackage data) -> HostPtr {
  auto host = HostPtr{};
  LIBERAFX_CHECK(SpawnableHost::create(std::move(data), {}, host) == Result::Ok);
  return host;
}
struct Seen {
  int spawns = 0, signals = 0, destroys = 0, stops = 0;
  double lastTime = -1;
};
auto drain(SpawnableHost &host) -> Seen {
  auto seen = Seen{};
  auto event = SpawnableHostEvent{};
  while (host.popEvent(event)) {
    seen.spawns += event.kind == Kind::Spawn;
    seen.signals += event.kind == Kind::Signal;
    seen.destroys += event.kind == Kind::Destroy;
    seen.stops += event.kind == Kind::Stop;
    seen.lastTime = event.time;
  }
  return seen;
}
auto near(double a, double b) -> bool { return std::abs(a - b) < 1e-9; }

void zeroSecondsAgainstStop() {
  auto finished = start(signalling());
  LIBERAFX_CHECK(finished->advance(0.5, 0.5) == Result::Ok && drain(*finished).spawns == 1);
  LIBERAFX_CHECK(finished->finish(0) == Result::Ok);
  auto seen = drain(*finished);
  // Owner Destroy reached the child and the one On Destroy spawned (one Signal each); both were cut off.
  LIBERAFX_CHECK(seen.signals == 2 && seen.spawns == 1 && seen.destroys == 0 && seen.stops == 2 && seen.lastTime == 0.5);
  LIBERAFX_CHECK(finished->rootFinished() && finished->activeCount() == 0);
  LIBERAFX_CHECK(finished->finish(0) == Result::Ok && drain(*finished).spawns == 0); // once
  LIBERAFX_CHECK(finished->advance(1, 0.5) == Result::Ok && drain(*finished).spawns == 0);

  auto stopped = start(signalling());
  LIBERAFX_CHECK(stopped->advance(0.5, 0.5) == Result::Ok && drain(*stopped).spawns == 1);
  LIBERAFX_CHECK(stopped->stop() == Result::Ok);
  seen = drain(*stopped);
  LIBERAFX_CHECK(seen.signals == 0 && seen.spawns == 0 && seen.destroys == 0);
  LIBERAFX_CHECK(stopped->activeCount() == 0 && !stopped->finishState().active);
}

void timeRunsOutWithWorkLeft() {
  auto host = start(signalling());
  LIBERAFX_CHECK(host->advance(0.25, 0.25) == Result::Ok && host->finish(1) == Result::Ok);
  auto seen = drain(*host);
  LIBERAFX_CHECK(seen.signals == 1 && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(1, 0.75) == Result::Ok && !host->rootFinished() && host->activeCount() == 1);
  // One long frame across the deadline: the end happens at 1.25, not at 5.
  LIBERAFX_CHECK(host->advance(5, 4) == Result::Ok && host->rootFinished() && host->activeCount() == 0);
  seen = drain(*host);
  LIBERAFX_CHECK(seen.destroys == 0 && seen.spawns == 1 && seen.stops == 2 && near(seen.lastTime, 1.25));
}

void waitingRouteIsDropped() {
  // The child's Destroy at 2 s waits in a Delay of 10 s.
  auto host = start(signalling(true));
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->finish(3) == Result::Ok);
  LIBERAFX_CHECK(host->advance(2.5, 2.5) == Result::Ok && !host->rootFinished() && host->activeCount() == 0);
  drain(*host);
  LIBERAFX_CHECK(host->advance(3, 0.5) == Result::Ok && host->rootFinished());
  const auto seen = drain(*host);
  LIBERAFX_CHECK(seen.spawns == 1 && seen.stops == 1 && seen.lastTime == 3);
  LIBERAFX_CHECK(host->advance(20, 17) == Result::Ok && drain(*host).spawns == 0);
}

void withoutTimeWaitsForTheChild() {
  auto data = signalling();
  data.onDestroyNodeId.reset();
  auto host = start(std::move(data));
  LIBERAFX_CHECK(host->advance(0.5, 0.5) == Result::Ok && host->finish() == Result::Ok);
  LIBERAFX_CHECK(host->advance(1.9, 1.4) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(3, 1.1) == Result::Ok && host->rootFinished());
  const auto seen = drain(*host);
  LIBERAFX_CHECK(seen.destroys == 1 && seen.stops == 1 && seen.lastTime == 2);
  // Ends earlier than its time when nothing is left.
  auto early = start(package());
  LIBERAFX_CHECK(early->advance(0, 0) == Result::Ok && early->finish(50) == Result::Ok &&
      early->advance(2, 2) == Result::Ok && early->rootFinished());
}

void stopDuringFinish() {
  auto host = start(signalling());
  LIBERAFX_CHECK(host->advance(0.5, 0.5) == Result::Ok && host->finish(1) == Result::Ok);
  LIBERAFX_CHECK(drain(*host).signals == 1);
  LIBERAFX_CHECK(host->advance(1, 0.5) == Result::Ok && host->stop() == Result::Ok);
  const auto seen = drain(*host);
  LIBERAFX_CHECK(seen.spawns == 0 && seen.destroys == 0 && host->activeCount() == 0); // no On Destroy
}

void laterCallOnlyShortens() {
  auto data = package();
  data.rootGpuLifetime = data.rootGpuFinishLifetime = 100;
  data.rootGpu = data.rootGpuLifetimeKnown = data.rootGpuFinishLifetimeKnown = true;
  auto host = start(std::move(data));
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish(8) == Result::Ok);
  LIBERAFX_CHECK(host->advance(3, 2) == Result::Ok && near(host->finishState().time, 2) &&
      near(host->finishState().progress, 0.25));
  LIBERAFX_CHECK(host->finish(50) == Result::Ok && host->finish() == Result::Ok &&
      near(host->finishState().progress, 0.25));
  LIBERAFX_CHECK(host->finish(2) == Result::Ok && near(host->finishState().progress, 0.5)); // ends at 5: 2 of 4 s
  LIBERAFX_CHECK(host->advance(4.9, 1.9) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(5, 0.1) == Result::Ok && host->rootFinished() && host->finishState().progress == 1);
}

// GPU particles of 1 s whose events make children of 1 s: 2.1 s when the effect ends by itself, 1 s after Finish.
void childrenOfGpuEvents(SpawnablePackage data) {
  data.rootGpuLifetime = 2.1;
  data.rootGpuFinishLifetime = 1;
  auto host = start(data);
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish() == Result::Ok && host->finishState().requested);
  LIBERAFX_CHECK(host->advance(1.9, 0.9) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(2, 0.1) == Result::Ok && host->rootFinished());

  data.autoDestroyWhenIdle = true;
  host = start(data);
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(0.5, 0.5) == Result::Ok);
  LIBERAFX_CHECK(host->finishState().active && !host->finishState().requested); // children are still born
  LIBERAFX_CHECK(host->advance(2.5, 2) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(2.6, 0.1) == Result::Ok && host->rootFinished());

  // Finish while it already ends by itself: from there only what lives is waited for, and Progress never goes back.
  host = start(data);
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(0.5, 0.5) == Result::Ok);
  LIBERAFX_CHECK(host->advance(1, 0.5) == Result::Ok && near(host->finishState().progress, 0.5 / 2.1));
  LIBERAFX_CHECK(host->finish() == Result::Ok && host->finishState().requested && near(host->finishState().time, 0.5) &&
      near(host->finishState().progress, 0.5 / 1.5));
  LIBERAFX_CHECK(host->advance(1.9, 0.9) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(2, 0.1) == Result::Ok && host->rootFinished());
  host = start(data); // late: the automatic end comes first
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(0.5, 0.5) == Result::Ok);
  LIBERAFX_CHECK(host->advance(2.5, 2) == Result::Ok && host->finish() == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(2.6, 0.1) == Result::Ok && host->rootFinished());

  // Children without a known end (or children of children): Finish knows enough, the automatic end does not.
  data.autoDestroyWhenIdle = data.rootGpuLifetimeKnown = false;
  host = start(std::move(data));
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish() == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(2, 1) == Result::Ok && host->rootFinished());
}

void rootGpuLifetime() {
  auto data = SpawnablePackage{};
  data.packageVersion = formatVersions::kLbSpawnablePackage;
  data.parentBytecode = runtime_test_fixture::promoteSimpleProgram(binary(0));
  data.autoDestroyWhenIdle = false;
  data.rootGpuBlock = {1};
  data.rootGpuLifetime = data.rootGpuFinishLifetime = 3;
  data.rootGpu = data.rootGpuLifetimeKnown = data.rootGpuFinishLifetimeKnown = true;
  auto host = start(data);
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish() == Result::Ok && !host->rootFinished());
  auto end = 0.0;
  LIBERAFX_CHECK(host->scopeEmissionEnd(SpawnableScope{}, end) == Result::Ok && end == 1); // no births from here
  LIBERAFX_CHECK(host->advance(2.5, 1.5) == Result::Ok && near(host->finishState().progress, 0.5));
  LIBERAFX_CHECK(host->advance(3.9, 1.4) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(4, 0.1) == Result::Ok && host->rootFinished());

  auto automatic = data;
  automatic.autoDestroyWhenIdle = true;
  host = start(std::move(automatic));
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && !host->finishState().active);
  LIBERAFX_CHECK(host->advance(0.5, 0.5) == Result::Ok && host->finishState().active && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(3.4, 2.9) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(4, 0.6) == Result::Ok && host->rootFinished());

  childrenOfGpuEvents(data);

  data.rootGpuLifetime = data.rootGpuFinishLifetime = 0; // no known bound: the end is at once, unless a time is given
  data.rootGpuLifetimeKnown = data.rootGpuFinishLifetimeKnown = false;
  host = start(data);
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish() == Result::Ok && host->rootFinished());
  host = start(std::move(data));
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish(2) == Result::Ok);
  // Nothing the CPU knows of is left, so the time is what keeps the GPU particles.
  LIBERAFX_CHECK(!host->rootFinished() && host->advance(2, 1) == Result::Ok && !host->rootFinished() &&
      near(host->finishState().progress, 0.5));
  LIBERAFX_CHECK(host->advance(3, 1) == Result::Ok && host->rootFinished());
}

// #369: the effect's own Life Time ends it as Finish without a time does, whichever way the switch stands.
void rootLifeTime() {
  const auto lives = [](double seconds, bool automatic) {
    auto data = SpawnablePackage{};
    data.packageVersion = formatVersions::kLbSpawnablePackage;
    auto bytes = binary(1);
    constant(bytes, 0, id(1), seconds);
    data.parentBytecode = runtime_test_fixture::promoteSimpleProgram(bytes);
    data.autoDestroyWhenIdle = automatic;
    data.rootLifeNodeId = id(1);
    return data;
  };
  for (const auto automatic : {false, true}) {
    auto host = start(lives(1.25, automatic)); // nothing to do, and it stays until then: a frame is cut there
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(1, 1) == Result::Ok && !host->finishState().active);
    LIBERAFX_CHECK(host->advance(2, 1) == Result::Ok && host->rootFinished());
    auto end = 0.0;
    LIBERAFX_CHECK(host->scopeEmissionEnd(SpawnableScope{}, end) == Result::Ok && end == 1.25);

    host = start(lives(0, automatic));
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->rootFinished());

    host = start(lives(5, automatic)); // Finish comes first
    LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finish() == Result::Ok && host->rootFinished());
  }
  auto bad = start(lives(-1, true));
  LIBERAFX_CHECK(bad->advance(0, 0) == Result::Ok && bad->rootFinished()); // #581: a Life Time below 0 is 0

  // What lives is waited for: GPU particles of at most 3 s, and a group of 2 s that starts at 0.
  auto data = lives(1, false);
  data.rootGpuBlock = {1};
  data.rootGpuLifetime = data.rootGpuFinishLifetime = 3;
  data.rootGpu = data.rootGpuLifetimeKnown = data.rootGpuFinishLifetimeKnown = true;
  auto host = start(std::move(data));
  LIBERAFX_CHECK(host->advance(3.9, 3.9) == Result::Ok && host->finishState().active && !host->finishState().requested && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(4, 0.1) == Result::Ok && host->rootFinished());

  data = package();
  auto bytes = binary(2);
  signal(bytes, 0, id(42), id(77));
  constant(bytes, 1, id(1), 0.5);
  data.parentBytecode = runtime_test_fixture::promoteSimpleProgram(bytes);
  data.rootLifeNodeId = id(1);
  host = start(std::move(data));
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok && host->finishState().active && host->activeCount() == 1);
  LIBERAFX_CHECK(host->dispatchSignal(id(42).data()) != Result::Ok && host->activeCount() == 1); // it hears no Signals any more
  LIBERAFX_CHECK(host->advance(2, 1) == Result::Ok && host->rootFinished());
}

// #369: an effect with only Signals and values lasts a step; GPU work without a known end or the switch keeps it.
void onlySignalsAndValues() {
  auto data = SpawnablePackage{};
  data.packageVersion = formatVersions::kLbSpawnablePackage;
  data.parentBytecode = runtime_test_fixture::promoteSimpleProgram(binary(0));
  data.autoDestroyWhenIdle = true;
  const auto ends = [&] {
    auto host = start(data);
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && !host->rootFinished());
    LIBERAFX_CHECK(host->advance(0.5, 0.5) == Result::Ok);
    return host->rootFinished();
  };
  LIBERAFX_CHECK(ends());
  data.rootGpuBlock = {1};
  LIBERAFX_CHECK(!ends());
  data.rootGpuBlock.clear();
  // A Direct Ribbon of a Point Set has no particle program.
  data.rootRenderConfiguration = blocks::test::drawBlock(R"({"cpuParticles":[{"nodeId":"11111111-1111-1111-1111-111111111111"}]})");
  LIBERAFX_CHECK(!ends());
  data.rootRenderConfiguration.clear();
  LIBERAFX_CHECK(ends());
  data.autoDestroyWhenIdle = false;
  LIBERAFX_CHECK(!ends());
}

// A launch of 2 s whose natural Destroy starts a second stage (a child of 1 s), End automatically when idle on.
auto launched() -> SpawnablePackage {
  auto data = package();
  data.autoDestroyWhenIdle = true;
  auto stage = data.templates[0];
  stage.containerId = id(43);
  stage.signalTypeId = id(78);
  auto bytes = binary(2);
  constant(bytes, 0, id(1), 1);
  signal(bytes, 1, id(2), kLbSignalPassthroughTypeId);
  stage.bytecode = runtime_test_fixture::promoteSimpleProgram(bytes);
  auto route = SpawnablePackageDestroyRoute{};
  route.sourceContainerId = id(42);
  route.targetContainerId = id(43);
  data.parentBytecode = binary(2);
  signal(data.parentBytecode, 0, id(42), id(77));
  signal(data.parentBytecode, 1, id(43), id(78));
  data.parentBytecode = runtime_test_fixture::promoteSimpleProgram(data.parentBytecode);
  data.templates.push_back(std::move(stage));
  data.destroyRoutes.push_back(route);
  return data;
}

// What an instance still has to start belongs to the effect: it does not end by itself before, and takes Signals.
void automaticEndWaitsForWhatComesNext() {
  auto host = start(launched());
  for (auto frame = 0; frame <= 10; ++frame)
    LIBERAFX_CHECK(host->advance(frame * 0.1, frame ? 0.1 : 0) == Result::Ok && !host->finishState().active);
  // The second stage leads nowhere, so from its start on the effect is ending, and over with it.
  LIBERAFX_CHECK(host->advance(2, 1) == Result::Ok && host->finishState().active && host->activeCount() == 1);
  LIBERAFX_CHECK(host->advance(2.9, 0.9) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(3, 0.1) == Result::Ok && host->rootFinished());

  // A Signal of the game while the launch flies: another launch from 1 s on. It was refused (NotReady).
  host = start(launched());
  const auto again = id(42);
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(1, 1) == Result::Ok);
  LIBERAFX_CHECK(host->dispatchSignal(again.data()) == Result::Ok && host->activeCount() == 2);
  LIBERAFX_CHECK(host->advance(2.5, 1.5) == Result::Ok && !host->finishState().active);
  LIBERAFX_CHECK(host->advance(3.9, 1.4) == Result::Ok && !host->rootFinished() && host->advance(4, 0.1) == Result::Ok && host->rootFinished());

  // The second stage emits without an end: the effect stays until a Signal ends it.
  auto endless = launched();
  endless.templates[1].dynamicEmissionKeepAlive = true;
  endless.templates[1].lifecycle->lifeNodeId.reset();
  host = start(std::move(endless));
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(60, 60) == Result::Ok && !host->finishState().active &&
      host->dispatchSignal(again.data()) == Result::Ok);

  // GPU particles at the root of 2.5 s live from the start on, not from when the launch is over.
  auto gpu = launched();
  gpu.rootGpuLifetime = gpu.rootGpuFinishLifetime = 2.5;
  gpu.rootGpu = gpu.rootGpuLifetimeKnown = gpu.rootGpuFinishLifetimeKnown = true;
  host = start(gpu);
  for (auto frame = 0; frame < 30; ++frame) LIBERAFX_CHECK(host->advance(frame * 0.1, frame ? 0.1 : 0) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(3, 0.1) == Result::Ok && host->rootFinished());
  gpu.rootGpuLifetime = gpu.rootGpuFinishLifetime = 3.5;
  host = start(std::move(gpu));
  for (auto frame = 0; frame < 36; ++frame) LIBERAFX_CHECK(host->advance(frame * 0.1, frame ? 0.1 : 0) == Result::Ok && !host->rootFinished());
  LIBERAFX_CHECK(host->advance(3.7, 0.2) == Result::Ok && host->rootFinished());

  // An instance that listens to Owner Destroy is not waited for: it hears it at once, as before.
  auto owned = launched();
  owned.templates[0].lifecycle->ownerDestroyNodeId = id(2);
  host = start(std::move(owned));
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->finishState().active && drain(*host).signals == 1);
}

void effectTimeRules() {
  auto host = start(signalling());
  LIBERAFX_CHECK(host->finish(1) == Result::NotReady);
  LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
  LIBERAFX_CHECK(host->finish(std::numeric_limits<double>::quiet_NaN()) == Result::InvalidArgument);
  LIBERAFX_CHECK(host->setTimeScale(0.5) == Result::Ok && host->finish(1) == Result::Ok);
  LIBERAFX_CHECK(host->advance(1.5, 1.5) == Result::Ok && !host->rootFinished() &&
      near(host->finishState().time, 0.75));
  LIBERAFX_CHECK(host->setTimeScale(0) == Result::Ok && host->advance(50, 48.5) == Result::Ok &&
      !host->rootFinished() && near(host->finishState().time, 0.75));
  LIBERAFX_CHECK(host->setTimeScale(1) == Result::Ok && host->advance(50.25, 0.25) == Result::Ok && host->rootFinished());
}

void engineQualityAndReuse() {
  auto host = start(signalling());
  LIBERAFX_CHECK(host->advance(0.5, 0.5) == Result::Ok && host->finish(1) == Result::Ok);
  // Quality set by the engine every frame must not clear the host's own finish values.
  LIBERAFX_CHECK(host->setHostQuality({}) == Result::Ok && host->finishState().active);

  auto options = SpawnableHostPoolOptions{};
  options.capacity = options.maximumCapacity = 1;
  auto pool = std::unique_ptr<SpawnableHostPool>{};
  LIBERAFX_CHECK(SpawnableHostPool::create(signalling(), options, pool) == Result::Ok);
  for (auto round = 0; round < 2; ++round) { // the second round plays the host the first one finished
    auto lease = SpawnableHostLease{};
    auto *pooled = static_cast<SpawnableHost *>(nullptr);
    LIBERAFX_CHECK(pool->acquire(lease, pooled) == Result::Ok && !pooled->finishState().active && !pooled->finishState().requested);
    LIBERAFX_CHECK(pooled->advance(5, 0) == Result::Ok && !pooled->rootFinished());
    LIBERAFX_CHECK(pooled->finish(1) == Result::Ok && !pooled->rootFinished());
    LIBERAFX_CHECK(pooled->advance(6, 1) == Result::Ok && pooled->rootFinished());
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
  }
}

void unusedCostsNothing() {
  auto host = start(signalling());
  LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok);
  const auto state = host->finishState();
  LIBERAFX_CHECK(!state.active && state.time == 0 && state.progress == 0);
}
} // namespace

auto main() -> int {
  zeroSecondsAgainstStop();
  timeRunsOutWithWorkLeft();
  waitingRouteIsDropped();
  withoutTimeWaitsForTheChild();
  stopDuringFinish();
  laterCallOnlyShortens();
  rootLifeTime();
  onlySignalsAndValues();
  rootGpuLifetime();
  automaticEndWaitsForWhatComesNext();
  effectTimeRules();
  engineQualityAndReuse();
  unusedCostsNothing();
  std::puts("Finish tests passed.");
  return 0;
}
