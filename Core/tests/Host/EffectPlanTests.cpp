// #394: what a start reads from a package is read once and shared (LbEffectPlan.h), and a host made of a plan is the host
// made of the package.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace liberafx;

namespace effect_plan_tests
{
auto package(const std::string &properties) -> SpawnablePackage
{
    auto data = scope_life_packages::listening();
    const auto render = "{\"type\":\"render_config\"," + properties + "}";
    data.rootRenderConfiguration.assign(render.begin(), render.end());
    return data;
}

void readings()
{
    const auto plan = host::EffectPlan(package(R"("renderView":"Mirror","cpuParticles":[],"featureLevels":{"wide":3},)"
        R"("simulationStops":[{"kind":"gpu","system":"01000000-0000-0000-0000-000000000000","tiers":0,"offAt":4}])"));
    LIBERAFX_CHECK(plan.scopes() == 1 + plan.package().templates.size());
    auto first = std::shared_ptr<const draw::RenderDescription>{}, second = first, other = first;
    LIBERAFX_CHECK(plan.render(0, 0, first) == Result::Ok && first && first->renderView == "Mirror");
    LIBERAFX_CHECK(plan.render(0, 0, second) == Result::Ok && second == first);      // read once
    LIBERAFX_CHECK(plan.render(0, 3, other) == Result::Ok && other && other != first); // each Feature Level its own
    LIBERAFX_CHECK(plan.render(0, 0, other, nullptr, false) == Result::Ok && other && other != first); // without the preview's draws
    LIBERAFX_CHECK(plan.render(plan.scopes(), 0, other) == Result::InvalidArgument && !other);
    auto gpu = std::shared_ptr<const gpu_payload::ScopePayload>{}, again = gpu;
    LIBERAFX_CHECK(plan.gpu(0, 0, gpu) == Result::Ok && gpu && gpu->empty());
    LIBERAFX_CHECK(plan.gpu(0, 0, again) == Result::Ok && again == gpu);
    LIBERAFX_CHECK(plan.featureLevel("wide") == 3 && plan.featureLevel("other") == 0 && plan.featureLevel("") == 0);
    LIBERAFX_CHECK(plan.systemsOff("gpu", 3).size() == 1 && plan.systemsOff("gpu", 1).empty() && plan.systemsOff("cpu", 3).empty());
}

void failures()
{
    const auto plan = std::make_shared<const host::EffectPlan>(package(R"("sortGroups":7,"budget":7)"));
    auto render = std::shared_ptr<const draw::RenderDescription>{};
    for (auto i = 0; i < 2; ++i) // told each time
    {
        auto error = draw::DescribeError{};
        LIBERAFX_CHECK(plan->render(0, 0, render, &error) == Result::InvalidBinary && !render && !error.message.empty());
        auto host = std::unique_ptr<SpawnableHost>{};
        LIBERAFX_CHECK(SpawnableHost::create(plan, {}, nullptr, 0, host) == Result::InvalidBinary && !host);
    }
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(std::shared_ptr<const host::EffectPlan>{}, {}, nullptr, 0, host) == Result::InvalidArgument);
}

void hosts()
{
    const auto text = std::string(R"("defaultQualityTier":1,"budget":{"group":"sparks","priority":5},"gameTags":["fire"])");
    const auto plan = std::make_shared<const host::EffectPlan>(package(text));
    auto shared = std::vector<std::unique_ptr<SpawnableHost>>(8);
    auto threads = std::vector<std::thread>{};
    auto results = std::vector<Result>(shared.size(), Result::NotReady);
    for (auto i = std::size_t{}; i < shared.size(); ++i)
    {
        const auto start = [&, i] { results[i] = SpawnableHost::create(plan, {}, nullptr, 0, shared[i]); };
        if (std::thread::hardware_concurrency() > 1) threads.emplace_back(start);
        else start(); // the web build has no threads
    }
    for (auto &thread : threads) thread.join();
    auto alone = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(package(text), {}, alone) == Result::Ok);
    for (auto i = std::size_t{}; i < shared.size(); ++i)
    {
        LIBERAFX_CHECK(results[i] == Result::Ok);
        LIBERAFX_CHECK(shared[i]->budgetSettings().group == "sparks" && shared[i]->budgetSettings().priority == 5);
        for (auto step = 0; step < 4; ++step)
        {
            LIBERAFX_CHECK(shared[i]->advance(step * 0.25, step ? 0.25 : 0) == Result::Ok);
            if (i == 0) LIBERAFX_CHECK(alone->advance(step * 0.25, step ? 0.25 : 0) == Result::Ok);
        }
        LIBERAFX_CHECK(shared[i]->activeCount() == alone->activeCount());
    }
}

// What a game prepares while it loads is what the first start finds.
void ahead()
{
    const auto plan = host::EffectPlan(package(R"("renderView":"Mirror","cpuParticles":[])"));
    plan.readAhead(3, false);
    auto render = std::shared_ptr<const draw::RenderDescription>{};
    auto gpu = std::shared_ptr<const gpu_payload::ScopePayload>{};
    LIBERAFX_CHECK(plan.render(0, 3, render, nullptr, false) == Result::Ok && render.use_count() == 2 && plan.gpu(0, 3, gpu) == Result::Ok);
    host::EffectPlan(package(R"("sortGroups":7)")).readAhead(0, true); // the start tells

    // The text is parsed once for all readings, and again for one that comes later: each says what the text itself says.
    const auto text = std::string(R"({"type":"render_config","renderView":"Mirror","sortGroups":[{"globalOrder":5}],"cpuParticles":[]})");
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(text.data());
    const auto grouped = host::EffectPlan(package(R"("renderView":"Mirror","sortGroups":[{"globalOrder":5}],"cpuParticles":[])"));
    auto plain = draw::RenderDescription{};
    LIBERAFX_CHECK(draw::describeRender(bytes, text.size(), plain) == Result::Ok && plain.sortGroups.size() == 1);
    grouped.readAhead(0, true);
    for (const auto preview : {true, false})
        for (const auto level : {0u, 2u})
            LIBERAFX_CHECK(grouped.render(0, level, render, nullptr, preview) == Result::Ok && render->renderView == plain.renderView &&
                render->sortGroups == plain.sortGroups && grouped.gpu(0, level, gpu) == Result::Ok && gpu->sortGroups == plain.sortGroups &&
                gpu->renderView == plain.renderView);

    const auto pooled = std::make_shared<const host::EffectPlan>(scope_life_packages::listening());
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 1;
    LIBERAFX_CHECK(SpawnableHostPool::create(pooled, options, pool) == Result::Ok && pooled.use_count() > 1);
    LIBERAFX_CHECK(SpawnableHostPool::create(std::shared_ptr<const host::EffectPlan>{}, options, pool) == Result::InvalidArgument && !pool);
}
} // namespace effect_plan_tests

int main()
{
    effect_plan_tests::readings();
    effect_plan_tests::failures();
    effect_plan_tests::hosts();
    effect_plan_tests::ahead();
    std::cout << "Effect plans passed.\n";
}
