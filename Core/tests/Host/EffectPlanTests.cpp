// #394: what a start reads from a package is read once and shared (LbEffectPlan.h), and a host made of a plan is the host
// made of the package.
#include "../Gpu/GpuPayloadFixture.h"
#include "../Package/PackageBlockEncoder.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbEffectPrograms.h"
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
    data.rootRenderConfiguration = blocks::test::drawBlock("{\"type\":\"render_config\"," + properties + "}");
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

// The CPU particles of a scope are loaded once for all effects, and anew for another list of the project's nodes.
void particles()
{
    const auto plan = host::EffectPlan(scope_life_packages::listening());
    const auto &templates = plan.package().templates;
    auto scope = std::size_t{};
    while (scope < templates.size() && templates[scope].cpuPrograms.empty()) ++scope;
    LIBERAFX_CHECK(scope++ < templates.size());
    auto first = std::shared_ptr<const CpuParticleProgram>{}, second = first;
    LIBERAFX_CHECK(plan.particles(scope, nullptr, 0, true, first) == Result::Ok && first);
    LIBERAFX_CHECK(plan.particles(scope, nullptr, 0, true, second) == Result::Ok && second == first);
    LIBERAFX_CHECK(plan.particles(scope, nullptr, 0, false, second) == Result::Ok && second && second != first);
    auto node = CustomNodeDescriptor{};
    node.typeId[0] = 200;
    node.abiVersion = 1;
    node.outputCount = 1;
    node.outputTypes[0] = 1;
    node.function = [](CustomNodeInvocation &) noexcept { return Result::Ok; };
    LIBERAFX_CHECK(plan.particles(scope, &node, 1, true, second) == Result::Ok && second && second != first);
    auto again = second;
    LIBERAFX_CHECK(plan.particles(scope, &node, 1, true, again) == Result::Ok && again == second);
    node.context = &node; // what a node gets is a part of it
    LIBERAFX_CHECK(plan.particles(scope, &node, 1, true, again) == Result::Ok && again && again != second);
    LIBERAFX_CHECK(plan.particles(plan.scopes(), nullptr, 0, true, again) == Result::InvalidArgument && !again);
    LIBERAFX_CHECK(plan.particles(scope, nullptr, 1, true, again) == Result::InvalidArgument && !again);
}

void failures()
{
    const auto plan = std::make_shared<const host::EffectPlan>(package(R"("sortGroups":[{"globalOrder":999}],"budget":{"priority":2000000})"));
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
    host::EffectPlan(package(R"("sortGroups":[{"globalOrder":999}])")).readAhead(0, true); // the start tells

    // The block is checked once for all readings, and each says what the block itself says.
    const auto block = blocks::test::drawBlock(R"({"type":"render_config","renderView":"Mirror","sortGroups":[{"globalOrder":5}],"cpuParticles":[]})");
    const auto grouped = host::EffectPlan(package(R"("renderView":"Mirror","sortGroups":[{"globalOrder":5}],"cpuParticles":[])"));
    auto plain = draw::RenderDescription{};
    LIBERAFX_CHECK(draw::describeRender(block.data(), block.size(), plain) == Result::Ok && plain.sortGroups.size() == 1);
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

// #647: the Draw Stack is one list: each scope's draws come after those of the scopes before it, and scopes with one body have one place.
void places()
{
    const auto drawn = [](int order, const char *target) {
        return std::string(R"("cpuParticles":[{"kind":"ribbon","nodeId":"11111111-1111-1111-1111-111111111111","assetPath":"builtin:engine-material",)"
            R"("materials":[{"slot":0,"path":"/Game/M"}],"textures":[],"inputs":[{"id":"width","width":1,"sourceNodeId":null,"sourceComponent":0,"defaults":[1],"materialParameter":null},)"
            R"({"id":"tint","width":4,"sourceNodeId":null,"sourceComponent":0,"defaults":[1,1,1,1],"materialParameter":null},)"
            R"({"id":"position0","width":3,"sourceNodeId":null,"sourceComponent":0,"defaults":[0,0,0],"materialParameter":null},)"
            R"({"id":"position1","width":3,"sourceNodeId":null,"sourceComponent":0,"defaults":[1,0,0],"materialParameter":null}],)"
            R"("ribbon":{"version":1,"sourceKind":"list","sourceNodeId":"11111111-1111-1111-1111-111111111111","capacity":0,"maxAge":0,"facing":"camera","uvMode":"stretch",)"
            R"("up":[0,1,0],"repeatLength":1,"headLength":0,"tailLength":0,"headRatio":0,"tailRatio":0,"headU":0,"tailU":0,)"
            R"("points":[{"position":[0,0,0],"width":1,"color":[1,1,1,1]},{"position":[1,0,0],"width":1,"color":[1,1,1,1]}]},"target":{)") +
            target + R"(,"order":)" + std::to_string(order) + "}}]";
    };
    const auto frame = R"("kind":"framebuffer")", slot = R"("kind":"renderTexture","slot":"Glow")";
    auto data = package(drawn(2, frame));
    while (data.templates.size() < 4) data.templates.push_back(data.templates[0]);
    const auto scope = [&](std::size_t index, const std::string &text) {
        data.templates[index].renderConfiguration = blocks::test::drawBlock(R"({"type":"render_config",)" + text + "}");
    };
    scope(0, drawn(1, frame));
    scope(1, drawn(0, slot));
    scope(2, drawn(1, frame)); // the body of the first
    scope(3, drawn(0, frame));
    const auto plan = host::EffectPlan(std::move(data));
    auto render = std::shared_ptr<const draw::RenderDescription>{};
    const auto expected = std::vector<std::uint32_t>{2, 3 + 1, 5, 3 + 1, 6};
    for (auto index = plan.scopes(); index-- > 0;) // whichever is read first
        LIBERAFX_CHECK(plan.render(index, 0, render) == Result::Ok && render->draws.size() == 1 && render->draws[0].target.order == expected[index]);
}

// #579: the compute programs of an effect, for an engine that makes them while the game loads.
void programs()
{
    using gpu_work::Module;
    namespace fixture = liberafx_gpu_payload_fixture;
    const auto none = host::effectPrograms(host::EffectPlan(package(R"("cpuParticles":[])")), {});
    LIBERAFX_CHECK(none.kernels == decltype(none.kernels){});

    // A sprite with a trail that is the source of a Field, and a fluid.
    const auto scope = fixture::scope();
    auto data = scope_life_packages::listening();
    data.rootGpuBlock = blocks::test::gpuBlock(scope.containers, scope.programs);
    data.rootRenderConfiguration = blocks::test::drawBlock(scope.render);
    const auto check = [](const host::EffectPrograms& list, bool blends) {
        for (const auto module : {Module::RenderGraph, Module::SpriteInstances, Module::LiveInstances, Module::TopologySurface, Module::FieldReduce, Module::Fluid2D})
            LIBERAFX_CHECK(list.has(module));
        for (const auto module : {Module::ModelInstances, Module::MirroredModels, Module::ParticleSort, Module::InstanceParameters, Module::RenderGraphBatch, Module::Reach, Module::Metaball,
                 Module::Constraint, Module::FieldGather, Module::PointSetInstall, Module::TopologyInterpolate, Module::Fluid3D, Module::Procedural, Module::DrawBox})
            LIBERAFX_CHECK(!list.has(module));
        LIBERAFX_CHECK(list.of(Module::Particles) == 1u && list.of(Module::Topology) == (1u | 1u << 4 | 1u << 5 | 1u << 6)); // Simulate; Trail, Count, Build and Args
        LIBERAFX_CHECK(!list.has(Module::TopologyJoined) && list.has(Module::ParticleBlend) == blends);
    };
    check(host::effectPrograms(host::EffectPlan(data), {}), false);
    auto strips = host::EffectProgramOptions{};
    strips.stripPixels = true; // #647: for a Procedural Material; this ribbon has an Engine Material, which needs the surface everywhere
    check(host::effectPrograms(host::EffectPlan(data), strips), false);
    // #489: metaballs need the kernels of balls or those of shapes, never both.
    for (const auto shapes : {false, true})
    {
        const auto melted = shapes ? fixture::metaballScope(fixture::metaballOutputs + fixture::metaballShapeOutputs, 23) : fixture::metaballScope(fixture::metaballOutputs, 9);
        auto metaballs = data;
        metaballs.rootGpuBlock = blocks::test::gpuBlock(melted.containers, melted.programs);
        const auto list = host::effectPrograms(host::EffectPlan(metaballs), {});
        LIBERAFX_CHECK(list.of(Module::Metaball) == (shapes ? 0b111101101u : 0b001111111u) && !list.has(Module::SpriteInstances));
    }
    // #528: a smoke that a Field fills needs the kernel for it, and one without such a Field does not.
    const auto smoke = [&](const char* entry) {
        const auto filled = fixture::fluid3DScope("Smoke", "", entry);
        auto own = data;
        own.rootGpuBlock = blocks::test::gpuBlock(filled.containers, filled.programs);
        return host::effectPrograms(host::EffectPlan(own), {}).of(Module::Fluid3D);
    };
    constexpr auto kLbFill = 1u << 17; // Fill in Fluid3D.shader.json
    const auto empty = smoke(""), filled = smoke(R"(,"filledBy":4)");
    LIBERAFX_CHECK(empty != 0 && (empty & kLbFill) == 0 && filled == (empty | kLbFill));
    data.fixedStepRate = 30;
    check(host::effectPrograms(host::EffectPlan(data), {}), true);
    data.templates.front().gpuBlock = data.rootGpuBlock; // what only a child has counts too
    data.templates.front().renderConfiguration = data.rootRenderConfiguration;
    data.rootGpuBlock.clear();
    check(host::effectPrograms(host::EffectPlan(data), {}), true);

    // #524: a neighbour rule takes its kernels from the joined module when it has a Min Distance or a Join Group, and from the plain one else.
    const auto neighbours = [&](const std::string& distance) {
        auto programs = scope.programs;
        const auto replace = [&](const std::string& from, const std::string& to) {
            const auto at = programs.find(from);
            LIBERAFX_CHECK(at != std::string::npos);
            programs.replace(at, from.size(), to);
        };
        replace(R"("rule":"trail","trailPoints":8,"maxAge":1)", R"("rule":"spatial","trailPoints":0,"maxAge":0)");
        replace(R"("minDistance":0)", R"("minDistance":)" + distance);
        replace(R"("radius":0,"maxNeighbors":0)", R"("radius":1,"maxNeighbors":4)");
        auto own = scope_life_packages::listening();
        own.rootGpuBlock = blocks::test::gpuBlock(scope.containers, programs);
        own.rootRenderConfiguration = blocks::test::drawBlock(scope.render);
        return host::effectPrograms(host::EffectPlan(own), {});
    };
    const auto plain = neighbours("0"), joined = neighbours("0.5");
    LIBERAFX_CHECK(!plain.has(Module::TopologyJoined) && plain.of(Module::Topology) == (1u << 1 | 1u << 4 | 1u << 5 | 1u << 6)); // Neighbors, Count, Build, Args
    LIBERAFX_CHECK(joined.of(Module::TopologyJoined) == (1u | 1u << 2 | 1u << 3) && joined.of(Module::Topology) == 1u << 6); // only Args is the plain one
}
} // namespace effect_plan_tests

int main()
{
    effect_plan_tests::readings();
    effect_plan_tests::particles();
    effect_plan_tests::failures();
    effect_plan_tests::hosts();
    effect_plan_tests::ahead();
    effect_plan_tests::places();
    effect_plan_tests::programs();
    std::cout << "Effect plans passed.\n";
}
