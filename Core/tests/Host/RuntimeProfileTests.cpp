#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "../TestCheck.h"
#include <cstring>
#include <memory>
#include <string>

using namespace liberafx;
using namespace liberafx::profile;

int main()
{
    // #109: a handheld profile with a tier cap, comments, a BOM, CRLF and unknown keys (warned, not fatal).
    const std::string text = "\xEF\xBB\xBF; handheld\r\n[profile]\r\nname = Handheld\r\ndefaultTier = Medium ; start here\r\n"
                             "[limits]\r\nmaxEffects = 256\r\nmaxActivePerTemplate = 16\r\nmemoryPerTemplateKiB = 2048\r\n"
                             "maxCpuParticles = 20000\r\nfutureKey = 3\r\n[tier.Low]\r\nmaxCpuParticles = 8000\r\n[future]\r\nx = y\r\n";
    RuntimeProfile profile;
    std::string error;
    LIBERAFX_CHECK(parse(text, profile, error) == Result::Ok && error.empty());
    LIBERAFX_CHECK(profile.name == "Handheld" && profile.defaultTier == HostQualityTier::Medium);
    LIBERAFX_CHECK(profile.limit(Limit::MaxCpuParticles, HostQualityTier::Low) == 8000u);
    LIBERAFX_CHECK(profile.limit(Limit::MaxCpuParticles, HostQualityTier::High) == 20000u);
    LIBERAFX_CHECK(!profile.limit(Limit::FluidMemoryMiB, HostQualityTier::High));
    LIBERAFX_CHECK(profile.warnings.size() == 2); // futureKey and [future]

    SpawnableHostOptions host;
    const auto defaultEvents = host.eventCapacity;
    apply(profile, HostQualityTier::High, host);
    LIBERAFX_CHECK(host.maxActivePerTemplate == 16 && host.memoryBudgetBytesPerTemplate == 2048u * 1024u && host.eventCapacity == defaultEvents);
    EffectWorldOptions world;
    apply(profile, HostQualityTier::High, world);
    LIBERAFX_CHECK(world.maximumEffects == 256);

    // #647: a number over what Core takes means as many as Core can, in every engine; it does not stop every effect.
    RuntimeProfile large;
    LIBERAFX_CHECK(parse("[limits]\nmaxEffects = 1000000\nmaxActivePerTemplate = 1000000\npreparedHostPool = 1000000\n", large, error) == Result::Ok);
    LIBERAFX_CHECK(large.warnings.size() == 3 && large.warnings[0] == "line 2: maxEffects is at most 65536, which is used");
    apply(large, HostQualityTier::High, world);
    std::unique_ptr<EffectWorld> made;
    LIBERAFX_CHECK(EffectWorld::create(world, made) == Result::Ok && made->stats().maximumEffects == kLbMaxWorldEffects);
    SpawnableHostOptions many;
    apply(large, HostQualityTier::High, many);
    LIBERAFX_CHECK(many.maxActivePerTemplate == kLbMaxInstancesPerGroup);

    // #257: the valued signal firings an effect accepts per frame; 1 to 65536, default 256 when left out.
    RuntimeProfile signals;
    LIBERAFX_CHECK(parse("[limits]\nsignalValuesPerFrame = 2048\n", signals, error) == Result::Ok && signals.warnings.empty());
    LIBERAFX_CHECK(limitKey(Limit::SignalValuesPerFrame) == "signalValuesPerFrame");
    SpawnableHostOptions launcher;
    LIBERAFX_CHECK(launcher.valuedSignalFiringsPerFrame == 256);
    apply(signals, HostQualityTier::High, launcher);
    LIBERAFX_CHECK(launcher.valuedSignalFiringsPerFrame == 2048);
    RuntimeProfile badSignals;
    LIBERAFX_CHECK(parse("[limits]\nsignalValuesPerFrame = 0\n", badSignals, error) != Result::Ok);
    LIBERAFX_CHECK(parse("[limits]\nsignalValuesPerFrame = 65537\n", badSignals, error) != Result::Ok);

    // #233: the budget keys, world and per group; a tier section replaces a group's number at that tier.
    RuntimeProfile budgets;
    LIBERAFX_CHECK(parse("[limits]\nbudgetEffects = 40\nmaxGpuParticles = 0\n[budget.Ambient]\neffects = 8\ncpuParticles = 5000\n"
                         "[tier.Low.budget.Ambient]\neffects = 2\n[budget.Combat Hits]\ngpuParticles = 0\n",
                         budgets, error) == Result::Ok && budgets.warnings.empty());
    LIBERAFX_CHECK(limitKey(Limit::BudgetEffects) == "budgetEffects");
    const auto low = budget(budgets, HostQualityTier::Low);
    const auto high = budget(budgets, HostQualityTier::High);
    // Left out = unlimited (the default: no budget); 0 is a real limit.
    LIBERAFX_CHECK(low.world[0] == 40 && low.world[1] == kLbBudgetUnlimited && low.world[2] == 0);
    LIBERAFX_CHECK(low.groups.size() == 2 && low.groups[0].name == "Ambient" && low.groups[1].name == "Combat Hits");
    LIBERAFX_CHECK(low.groups[0].limits[0] == 2 && low.groups[0].limits[1] == 5000 && high.groups[0].limits[0] == 8);
    LIBERAFX_CHECK(low.groups[0].limits[2] == kLbBudgetUnlimited && low.groups[1].limits[0] == kLbBudgetUnlimited);
    // "unlimited" is explicit, also to lift a number at one tier.
    LIBERAFX_CHECK(parse("[limits]\nbudgetEffects = 40\n[tier.Cinematic]\nbudgetEffects = unlimited\n[budget.A]\neffects = 3\n"
                         "[tier.Ultra.budget.A]\neffects = unlimited\n", budgets, error) == Result::Ok);
    LIBERAFX_CHECK(budget(budgets, HostQualityTier::Cinematic).world[0] == kLbBudgetUnlimited &&
                   budget(budgets, HostQualityTier::High).world[0] == 40);
    LIBERAFX_CHECK(budget(budgets, HostQualityTier::Ultra).groups[0].limits[0] == kLbBudgetUnlimited &&
                   budget(budgets, HostQualityTier::Low).groups[0].limits[0] == 3);
    LIBERAFX_CHECK(budget(RuntimeProfile{}, HostQualityTier::High).world == kLbBudgetNoLimits); // no profile: no budget
    LIBERAFX_CHECK(parse("[limits]\nmaxEffects = unlimited\n", budgets, error) == Result::InvalidArgument); // budget keys only
    LIBERAFX_CHECK(parse("[budget.Bad/Name]\neffects = 1\n", budgets, error) == Result::InvalidArgument);
    LIBERAFX_CHECK(parse("[tier.Huge.budget.A]\neffects = 1\n", budgets, error) == Result::InvalidArgument);
    LIBERAFX_CHECK(parse("[budget.A]\neffects = -1\n", budgets, error) == Result::InvalidArgument);
    LIBERAFX_CHECK(parse("[limits]\nbudgetEffects = 0\n", budgets, error) == Result::Ok); // 0: only Never effects run

    // #153: the prepared pool budget key.
    RuntimeProfile pools;
    LIBERAFX_CHECK(parse("[limits]\npreparedHostPool = 64\npreparedPoolMemoryMiB = 96\n[tier.Low]\npreparedPoolMemoryMiB = 32\n",
                         pools, error) == Result::Ok && pools.warnings.empty());
    LIBERAFX_CHECK(limitKey(Limit::PreparedPoolMemoryMiB) == "preparedPoolMemoryMiB");
    LIBERAFX_CHECK(pools.limit(Limit::PreparedPoolMemoryMiB, HostQualityTier::Low) == 32u);
    LIBERAFX_CHECK(pools.limit(Limit::PreparedPoolMemoryMiB, HostQualityTier::High) == 96u);

    // No profile text = today's behaviour.
    RuntimeProfile empty;
    LIBERAFX_CHECK(parse("", empty, error) == Result::Ok && !empty.defaultTier && !empty.limit(Limit::MaxEffects, HostQualityTier::Low));
    SpawnableHostOptions untouched;
    apply(empty, HostQualityTier::Low, untouched);
    LIBERAFX_CHECK(untouched.maxActivePerTemplate == SpawnableHostOptions{}.maxActivePerTemplate);

    // Errors name the line.
    const char* bad[] = {
        "maxEffects = 1\n",                                // before any section
        "[limits]\nmaxEffects = many\n",                   // not a number
        "[limits]\nmaxEffects = 0\n",                      // must be at least 1
        "[profile]\ndefaultTier = Epic\n",                 // unknown tier
        "[tier.Huge]\nmaxEffects = 4\n",                   // unknown tier section
        "[limits]\nconstraintIterations = 40\n",           // out of range
        "[limits\n",                                       // broken header
        "[limits]\njust words\n"};                         // no '='
    for (const auto* item : bad)
    {
        RuntimeProfile failed;
        LIBERAFX_CHECK(parse(item, failed, error) == Result::InvalidArgument && error.rfind("line ", 0) == 0 && failed.name.empty());
    }
    LIBERAFX_CHECK(parse("[limits]\nmaxEffects = many\n", profile, error) == Result::InvalidArgument && error.rfind("line 2:", 0) == 0);
    // #647: one profile for the game, whoever brings it.
    {
        auto game = GameProfile{};
        const auto one = std::string{"[limits]\nbudgetEffects = 1\n"}, two = std::string{"[profile]\ndefaultTier = Low\n[limits]\nbudgetEffects = 2\n"};
        const auto effects = [&] { return game.get()->limit(Limit::BudgetEffects, HostQualityTier::High).value_or(0); };
        LIBERAFX_CHECK(!game.get() && game.offer("", 7, "none", error) == Result::Ok && !game.get());
        LIBERAFX_CHECK(game.offer(one, 7, "a", error) == Result::Ok && effects() == 1 && error.empty());
        const auto first = game.revision();
        LIBERAFX_CHECK(game.offer(one, 8, "b", error) == Result::Ok && game.revision() == first);
        LIBERAFX_CHECK(game.offer(two, 8, "b", error) == Result::Busy && effects() == 1 && game.revision() == first);
        LIBERAFX_CHECK(error.rfind("LIBERA FX: the platform profile b is not used", 0) == 0 && error.find("plays with a.") != std::string::npos);
        LIBERAFX_CHECK(game.offer(two, 9, "c", error) == Result::Busy && error.empty()); // said once
        LIBERAFX_CHECK(game.offer("", 8, "b", error) == Result::Ok && effects() == 1);   // not its profile
        LIBERAFX_CHECK(game.offer("[limits", 7, "a", error) == Result::InvalidArgument && effects() == 1 && error.rfind("LIBERA FX profile a: line 1", 0) == 0);
        LIBERAFX_CHECK(game.offer(two, 7, "a", error) == Result::Ok && effects() == 2 && game.revision() != first); // its owner changes it
        LIBERAFX_CHECK(game.tier({}) == HostQualityTier::Low && game.tier(HostQualityTier::Ultra) == HostQualityTier::Ultra);
        game.gone(8);
        LIBERAFX_CHECK(game.offer(one, 8, "b", error) == Result::Busy);
        game.gone(7); // it stays until somebody brings another
        LIBERAFX_CHECK(effects() == 2 && game.offer(one, 8, "b", error) == Result::Ok && effects() == 1);
        LIBERAFX_CHECK(game.offer(two, 0, "the game", error) == Result::Ok && effects() == 2 && game.offer(one, 8, "b", error) == Result::Busy);
        LIBERAFX_CHECK(game.offer("", 0, "", error) == Result::Ok && !game.get() && game.tier({}) == HostQualityTier::High);
        auto budgeted = std::unique_ptr<EffectWorld>{};
        LIBERAFX_CHECK(EffectWorld::create({}, budgeted) == Result::Ok && !setBudget(*budgeted, nullptr));
        LIBERAFX_CHECK(game.offer("[limits]\nbudgetEffects = unlimited\n", 0, "", error) == Result::Ok && !setBudget(*budgeted, game.get()));
        LIBERAFX_CHECK(game.offer(one, 0, "", error) == Result::Ok && setBudget(*budgeted, game.get()));
        // #647: how many effects step together comes with the same call, also when the world is there already.
        const auto together = [&](const char* text) {
            LIBERAFX_CHECK(game.offer(text, 0, "", error) == Result::Ok);
            (void)setBudget(*budgeted, game.get());
            return budgeted->stats().maximumEffects;
        };
        LIBERAFX_CHECK(together("[limits]\nmaxEffects = 2\n") == 2 && together("[limits]\nmaxEffects = 5000\n") == 5000);
        LIBERAFX_CHECK(together("[profile]\ndefaultTier = Low\n[limits]\nmaxEffects = 9\n[tier.Low]\nmaxEffects = 3\n") == 3);
        LIBERAFX_CHECK(together("[limits]\nbudgetEffects = 1\n") == 1024 && together("") == 1024);
    }
    LIBERAFX_CHECK(limitKey(Limit::MaxGpuParticles) == "maxGpuParticles" && tierName(HostQualityTier::Cinematic) == "Cinematic");

    // #109 Scalability (…0x50) picks the value for the live tier; Quality Tier (…0x51) reports it. High when not provided.
    std::size_t count = 0;
    const auto* nodes = builtinNodes(count);
    const CustomNodeDescriptor* scalability = nullptr;
    const CustomNodeDescriptor* tierNode = nullptr;
    const std::uint8_t prefix[15] = {0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb, 0x92, 0xc7, 0x18, 0, 0, 0, 0};
    for (std::size_t i = 0; i < count; ++i)
        if (std::memcmp(nodes[i].typeId, prefix, 15) == 0)
        {
            if (nodes[i].typeId[15] == 0x50) scalability = &nodes[i];
            if (nodes[i].typeId[15] == 0x51) tierNode = &nodes[i];
        }
    LIBERAFX_CHECK(scalability && tierNode && scalability->inputCount == 2 && scalability->inputTypes[0] == 4 && scalability->inputTypes[1] == 1);
    alignas(16) float inputs[8] = {10, 20, 30, 40, 50, 0, 0, 0};
    alignas(16) float output[4] = {};
    auto evaluate = [&](const CustomNodeDescriptor& node, const HostQualitySnapshot* quality) {
        CustomNodeInvocation call{};
        call.inputs = inputs;
        call.outputs = output;
        call.quality = quality;
        LIBERAFX_CHECK(node.function(call) == Result::Ok);
        return output[0];
    };
    LIBERAFX_CHECK(evaluate(*scalability, nullptr) == 30 && evaluate(*tierNode, nullptr) == 2);
    HostQualitySnapshot quality{};
    LIBERAFX_CHECK(evaluate(*scalability, &quality) == 30); // Unprovided
    quality.availability = HostQualityAvailability::Known;
    const double expected[5] = {10, 20, 30, 40, 50};
    for (unsigned tier = 0; tier < 5; ++tier)
    {
        quality.tier = static_cast<HostQualityTier>(tier);
        LIBERAFX_CHECK(evaluate(*scalability, &quality) == expected[tier] && evaluate(*tierNode, &quality) == tier);
    }
    return 0;
}
