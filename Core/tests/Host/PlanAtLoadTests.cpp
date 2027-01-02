// #589: an engine loads the asset of an effect, and a thread of the game reads what the first start will ask for (EffectPlans::readAtLoad).
// Argument: a package with CPU particles.
#include "../CountingAllocator.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

using namespace liberafx;

namespace plan_at_load_tests
{
using Bytes = std::vector<std::uint8_t>;

// A game whose thread does its work when the test says so.
struct Worker final
{
    std::vector<std::pair<ParallelTask, void *>> jobs;
    bool takes = true;

    static bool take(void *user, ParallelTask task, void *context) noexcept
    {
        auto &self = *static_cast<Worker *>(user);
        if (self.takes) self.jobs.emplace_back(task, context);
        return self.takes;
    }
    auto threads() -> Threads
    {
        auto made = Threads{};
        made.background = &take;
        made.backgroundUser = this;
        return made;
    }
    void work()
    {
        for (const auto &[task, context] : std::exchange(jobs, {})) task(context, 0);
    }
};

auto found(const Bytes &bytes) -> std::shared_ptr<const host::EffectPlan>
{
    auto plan = std::shared_ptr<const host::EffectPlan>{};
    LIBERAFX_CHECK(host::processEffectPlans().getImported(bytes.data(), bytes.size(), plan) == Result::Ok);
    return plan;
}

// All that a start asks for is there: the package is not read again, and no answer takes memory.
void startReadsNothing(const Bytes &bytes, std::uint64_t readings)
{
    auto render = std::shared_ptr<const draw::RenderDescription>{};
    auto gpu = std::shared_ptr<const gpu_payload::ScopePayload>{};
    auto particles = std::shared_ptr<const CpuParticleProgram>{};
    const auto before = counting_allocator::allocations();
    const auto plan = found(bytes);
    for (auto scope = std::size_t{}; scope < plan->scopes(); ++scope)
    {
        LIBERAFX_CHECK(plan->render(scope, 0, render) == Result::Ok && plan->gpu(scope, 0, gpu) == Result::Ok);
        const auto &package = plan->package();
        if (!(scope ? package.templates[scope - 1].cpuPrograms : package.cpuPrograms).empty())
            LIBERAFX_CHECK(plan->particles(scope, nullptr, 0, true, particles) == Result::Ok);
    }
    (void)plan->gameIoPorts();
    LIBERAFX_CHECK(counting_allocator::allocations() == before);
    LIBERAFX_CHECK(particles && packageReadings() == readings);
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(plan, {}, nullptr, 0, host) == Result::Ok && packageReadings() == readings);
}

void beforeTheStart(const Bytes &bytes)
{
    auto &plans = host::processEffectPlans();
    auto worker = Worker{};
    auto before = packageReadings();
    {
        auto given = bytes; // the engine may move its own away
        auto asset = plans.readAtLoad(given.data(), given.size(), {"Loaded", true}, worker.threads());
        given.assign(given.size(), 0);
        LIBERAFX_CHECK(asset && worker.jobs.size() == 1 && packageReadings() == before && plans.size() == 0); // the caller read nothing
        worker.work();
        LIBERAFX_CHECK(packageReadings() == before + 1 && plans.size() == 1);
        startReadsNothing(bytes, before + 1);
        LIBERAFX_CHECK(plans.size() == 1); // the asset holds it, not the start
        asset.reset();
        LIBERAFX_CHECK(plans.size() == 0);
    }

    // The asset went before a thread came to it.
    before = packageReadings();
    LIBERAFX_CHECK(plans.readAtLoad(bytes.data(), bytes.size(), {"Gone", true}, worker.threads()) && worker.jobs.size() == 1);
    worker.work();
    LIBERAFX_CHECK(packageReadings() == before && plans.size() == 0);

    // Nobody takes the work: it is done at once. With threads that take it, a start may still come first: then the work finds its plan.
    worker.takes = false;
    {
        const auto asset = plans.readAtLoad(bytes.data(), bytes.size(), {"Alone", true}, worker.threads());
        startReadsNothing(bytes, before + 1);
    }
    worker.takes = true;
    {
        const auto asset = plans.readAtLoad(bytes.data(), bytes.size(), {"Early", true}, worker.threads());
        const auto early = found(bytes);
        worker.work();
        LIBERAFX_CHECK(packageReadings() == before + 2 && plans.size() == 1);
    }
    LIBERAFX_CHECK(plans.size() == 0);
}

void refused(const Bytes &bytes)
{
    auto &plans = host::processEffectPlans();
    auto damaged = bytes;
    damaged.resize(damaged.size() / 2);
    const auto asset = plans.readAtLoad(damaged.data(), damaged.size(), {"Damaged", true}, {});
    auto plan = std::shared_ptr<const host::EffectPlan>{};
    LIBERAFX_CHECK(asset && plans.size() == 0); // nothing stays, and the start has the reason
    LIBERAFX_CHECK(plans.get(damaged.data(), damaged.size(), plan) != Result::Ok && !plan);
    LIBERAFX_CHECK(!plans.readAtLoad(nullptr, 0, {}, {}) && !plans.readAtLoad(bytes.data(), 0, {}, {}));
}

// The start comes while a thread reads: it waits for the rest and does not read the same again. So also for a package that is refused: each is told.
void atTheSameTime(const Bytes &bytes, bool good)
{
    constexpr auto kLbRounds = 200;
    for (auto round = 0; round < kLbRounds; ++round)
    {
        const auto before = packageReadings();
        auto ready = std::atomic<int>{0};
        auto results = std::array<Result, 2>{};
        auto plans = std::array<std::shared_ptr<const host::EffectPlan>, 2>{};
        const auto ask = [&](std::size_t index) {
            ++ready;
            while (ready.load() < 2) std::this_thread::yield();
            results[index] = host::processEffectPlans().get(bytes.data(), bytes.size(), plans[index]);
        };
        auto other = std::thread(ask, std::size_t{1});
        ask(0);
        other.join();
        LIBERAFX_CHECK(results[0] == results[1] && (results[0] == Result::Ok) == good && plans[0] == plans[1] && static_cast<bool>(plans[0]) == good);
        if (good) LIBERAFX_CHECK(packageReadings() == before + 1);
    }
    LIBERAFX_CHECK(host::processEffectPlans().size() == 0);
}
} // namespace plan_at_load_tests

int main(int count, char **arguments)
{
    LIBERAFX_CHECK(count == 2);
    auto stream = std::ifstream(arguments[1], std::ios::binary);
    const auto bytes = plan_at_load_tests::Bytes(std::istreambuf_iterator<char>(stream), {});
    LIBERAFX_CHECK(!bytes.empty());
    plan_at_load_tests::beforeTheStart(bytes);
    plan_at_load_tests::refused(bytes);
    if (std::thread::hardware_concurrency() > 1) // the web build has no threads
    {
        plan_at_load_tests::atTheSameTime(bytes, true);
        plan_at_load_tests::atTheSameTime({bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(bytes.size() / 2)}, false);
    }
    std::puts("Plans at load passed.");
}
