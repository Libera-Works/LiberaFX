#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../../Source/Host/LbSpawnableHostInternal.h"
#include "SystemTestSupport.h"
#include "../TestThreads.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace liberafx {
// What the particles of a scope sent to the graph around them in the last step, before the graph hears it in the next.
struct SpawnableHostTestAccess {
    static auto sent(SpawnableHost& host, const SpawnableScope& scope) -> std::vector<const cpu_particle_detail::EventQueues*>
    {
        auto out = std::vector<const cpu_particle_detail::EventQueues*>{};
        const auto add = [&](const CpuParticleWorld* world) {
            if (!world) return;
            for (const auto& system : world->impl_->systems) out.push_back(system->queues.get());
        };
        auto& impl = *host.impl_;
        if (scope.kind == SpawnableScopeKind::Effect) add(impl.cpuParticles.get());
        else if (auto* state = impl.findTemplate(scope.containerId))
            if (auto* instance = impl.findInstance(*state, scope.instanceId)) add(instance->cpuParticles.get());
        return out;
    }
};
}
namespace liberafx::cpu_particle_batch_tests {
inline std::uint32_t lanes = 1;
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void require(bool condition, const std::string& message) { require(condition, message.c_str()); }
void check(Result result)
{
    if (result != Result::Ok)
    {
        throw std::runtime_error("Unexpected native result: " + std::to_string(static_cast<int>(result)));
    }
}
// --moving: the owner (and so the Emitter Matrix every Spawn graph reads) moves every frame. Bound inputs are per-step
// constant columns of the batch plan; the batch must still give the interpreter's bits.
bool movingOwner = false;
// --phases: the game signals "loop" and "end" enter the effect's phases; each phase has plans of its own.
bool playPhases = false;
// --batched (#359): no block may fail and run again on the interpreter, which would hide a wrong block path.
bool onlyBatched = false, seldomLooks = false;
// --own (#500): the stages read and write the particles' own attributes, each as a column.
bool ownAttributes = false;
void requireOwnColumns(const cpu_particle_detail::ParticleBatchPlan& plan)
{
    using cpu_particle_detail::BatchStepKind;
    for (const auto& step : plan.values)
        require(step.kind != BatchStepKind::Call || step.op != 0x19, "An own attribute is read by one call per particle.");
    require(std::any_of(plan.commands.begin(), plan.commands.end(), [](const auto& command) { return command.operation == 0x27; }) &&
        std::none_of(plan.commands.begin(), plan.commands.end(), [](const auto& command) {
            return command.operation == 0x27 && command.attribute == cpu_particle_detail::kLbNoOwnAttribute; }),
        "An own attribute is written by one call per particle.");
}
void moveOwner(SpawnableHost& host, int frame)
{
    const auto angle = frame * 0.037;
    const auto c = std::cos(angle), s = std::sin(angle), scale = 1.0 + 0.25 * std::sin(frame * 0.11);
    const double matrix[16] = {c * scale, 0, s * scale, 0.5 * frame, 0, scale, 0, -0.125 * frame, -s * scale, 0, c * scale, 3.0 - 0.01 * frame,
        0, 0, 0, 1};
    check(host.setOwnerMatrix(matrix, 16));
}
// The Signals and output Properties that the particles sent in the last step: the same in the same order. Returns how many.
std::size_t compareSent(SpawnableHost& automatic, SpawnableHost& reference, const SpawnableScope& inFirst = {}, const SpawnableScope& inSecond = {},
    std::vector<cpu_particle_detail::SentSignals::Signal>* signals = nullptr)
{
    const auto first = SpawnableHostTestAccess::sent(automatic, inFirst), second = SpawnableHostTestAccess::sent(reference, inSecond);
    require(first.size() == second.size(), "The hosts have other systems.");
    auto count = std::size_t{};
    for (auto system = std::size_t{}; system < first.size(); ++system) {
        require(!first[system] == !second[system], "Batch changed which systems send.");
        if (!first[system]) continue;
        const auto &a = *first[system], &b = *second[system];
        require(a.pending.list.size() == b.pending.list.size(), "Batch changed how many Signals the particles sent.");
        require(std::equal(a.pending.list.begin(), a.pending.list.end(), b.pending.list.begin(), [](const auto& left, const auto& right) {
            return left.particleId == right.particleId && left.io->node == right.io->node && left.io->stage == right.io->stage; }),
            "Batch changed the order of the Signals.");
        require(a.pending.rows == b.pending.rows, "Batch changed the values that go with a Signal.");
        for (auto pin = std::size_t{}; pin < a.pins.size(); ++pin) {
            require(a.pins[pin].particleId == b.pins[pin].particleId &&
                (a.pins[pin].particleId == 0 || a.pins[pin].values == b.pins[pin].values), "Batch changed an output Property.");
            count += a.pins[pin].particleId != 0 ? 1 : 0;
        }
        count += a.pending.list.size();
        if (signals) signals->insert(signals->end(), a.pending.list.begin(), a.pending.list.end());
    }
    return count;
}
// #402: the same for what the graph sent to the game.
void compareHeard(SpawnableHost& automatic, SpawnableHost& reference)
{
    auto a = NamedIoEvent{}, b = NamedIoEvent{};
    for (;;) {
        const auto hasA=automatic.popGameIoEvent(a), hasB=reference.popGameIoEvent(b);
        require(hasA==hasB, "Batch changed how many Signals the graph sent.");
        if (!hasA) return;
        require(a.portIndex==b.portIndex && a.width==b.width && std::equal(std::begin(a.values),std::end(a.values),std::begin(b.values)) &&
            std::equal(std::begin(a.position),std::end(a.position),std::begin(b.position)), "Batch changed a Signal of the graph, its value or its place.");
    }
}
// #395: an instruction belongs to one node. Every node of a batched stage that calculates a value has a step of its own: one, or one more after each Signal
// that changes a gate's number it depends on. A node in a branch has none where that branch is closed.
void requireStepForEachNode(const cpu_particle_detail::System& system, const char* path)
{
    for (const auto stage : {0u, 1u}) {
        if (!system.stages[stage].batched) continue;
        const auto& bytes = *system.program->stages[stage].bytes;
        const auto word = [&](std::size_t at) { auto value = std::uint32_t{}; std::memcpy(&value, bytes.data() + at, 4); return value; };
        const auto count = word(8);
        // Header, NODE (16 bytes a node), SMAP (16 bytes a node: the place of its instruction, and its kind at byte 9).
        const auto map = std::size_t{32} + 8 + word(32 + 4) + 8;
        auto steps = std::vector<int>(count, 0);
        for (const auto& step : system.plan(stage).values) ++steps.at(step.node);
        for (auto node = 0u; node < count; ++node) {
            const auto kind = bytes[map + node * 16 + 9];
            const auto inBranch = (word(map + node * 16 + 12) & 0xffffu) != 0xffffu;
            if (word(map + node * 16) == 0xffffffffu || (kind != 0 && kind != 2 && kind != 5)) continue;
            if (inBranch ? steps[node] > 1 : system.plan(stage).gates.empty() ? steps[node] != 1 : steps[node] < 1) throw std::runtime_error(std::string(path) + ": stage " + std::to_string(stage) + ", node " + std::to_string(node) +
                " has " + std::to_string(steps[node]) + " steps.");
        }
    }
}
// #395: the number of the operation that five nodes were joined into stays unused.
void requireNoLifetimeColor(const char* path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Could not read the fixture of the unused operation.");
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package));
    // The read of Age (0x15), as a program names it.
    constexpr std::uint8_t kLbAge[16] = {0x7c, 0x7e, 0x10, 0x00, 0x25, 0x21, 0x4b, 0xdb, 0xb8, 0xa0, 0x21, 0, 0, 0, 0, 0x15};
    auto& programs = package.cpuPrograms;
    auto found = 0;
    for (auto at = programs.begin(); (at = std::search(at, programs.end(), std::begin(kLbAge), std::end(kLbAge))) != programs.end(); ++found) at[15] = 0x49;
    require(found != 0, "The fixture reads no Age.");
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), {}, host) == Result::UnknownCustomNode, "A package with operation 0x49 was not refused.");
}
void compare(const char* path, bool expectBatch, const char* expectedNote = nullptr,
    int noteFrame = 1, bool expectSpawn = true, const char* referencePath = nullptr, bool automaticBatching = true,
    bool anySelection = false)
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Could not read compiled CPU fixture.");
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(),bytes.size(),package));
    auto referencePackage=SpawnablePackage{};
    if (!referencePath) check(loadSpawnablePackage(bytes.data(), bytes.size(), referencePackage)); // with notes of its own
    if (referencePath) {
        auto referenceStream=std::ifstream(referencePath,std::ios::binary);
        require(referenceStream.good(),"Could not read the unoptimized reference package.");
        const auto original=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(referenceStream),{});
        check(loadSpawnablePackage(original.data(),original.size(),referencePackage));
        require(package.cpuPrograms.size()<=referencePackage.cpuPrograms.size(),
            "The passes of the converter made the CPU binary larger.");
    }
    std::vector<std::unique_ptr<cpu_particle_detail::SystemProgram>> programs;
    check(cpu_particle_detail::parse(package.cpuPrograms.data(), package.cpuPrograms.size(),programs));
    require(!programs.empty(), "No CPU systems in the fixture.");
    std::vector<std::unique_ptr<cpu_particle_detail::System>> systems(programs.size());
    for (auto& system : systems) {
        check(cpu_particle_detail::startSystem(std::move(programs[static_cast<std::size_t>(&system-systems.data())]),system,true));
        // A system without event outputs or signal inputs holds no queues: prepared hosts keep many idle worlds.
        const auto publishes=std::any_of(system->program->stages.begin(),system->program->stages.end(),[](const auto& stage) {
            return std::any_of(stage.io.begin(),stage.io.end(),[](const auto& io) { return io.kind==1 || io.kind==3; }); });
        const auto receives=std::any_of(system->program->callbacks.begin(),system->program->callbacks.end(),
            [](const auto& callback) { return callback.operation==0x36; });
        const auto* queues=system->queues.get();
        require((queues!=nullptr)==(publishes || receives) && (!queues || (queues->pending.list.empty() &&
            queues->incoming.empty()!=receives)), "Event queues were allocated for a system that cannot use them.");
        // #151: the plan says why a stage needs the interpreter.
        require((system->program->stages[1].planFallback == CpuBatchFallback::None) == system->stages[1].batched &&
            (system->program->stages[0].planFallback == CpuBatchFallback::None) == system->stages[0].batched,
            "The batch plan's fallback reason does not match its selection.");
        if (!system->stages[1].batched) require(system->program->stages[1].planFallback != CpuBatchFallback::NotRun,
            "An Update stage on the interpreter has no fallback reason.");
        if (anySelection) continue; // --any: compare whichever stages the planner selects
        if (system->stages[1].batched != expectBatch)
        {
            throw std::runtime_error(std::string(path) + ": unexpected update batch selection: " +
                cpuBatchFallbackName(system->program->stages[1].planFallback));
        }
        require(system->stages[0].batched == (expectBatch && expectSpawn), "The intended birth execution path was not selected.");
        if (expectBatch && expectSpawn) require(!system->slotVms && system->plan(0).enabled && system->plan(1).enabled,
            "Isolated stages retained per-particle VM storage.");
        if (ownAttributes) for (const auto stage : {0u, 1u}) requireOwnColumns(system->plan(stage));
        if (movingOwner) require(!system->plan(0).uniforms.empty(),
            "The Spawn stage does not read the Emitter Matrix as a bound input.");
        // #270: what depends only on the Emitter Matrix runs once per step, not once per block.
        if (movingOwner) require(system->plan(0).frameSteps != 0 && !system->plan(0).sharedColumns.empty(),
            "The Spawn stage computes the Emitter Matrix work for every block.");
        if (expectBatch) requireStepForEachNode(*system, path);
    }
    auto automatic = std::unique_ptr<SpawnableHost>{}, reference = std::unique_ptr<SpawnableHost>{};
    auto options = SpawnableHostOptions{};
    options.cpuParticleBatching=automaticBatching;
    // #151 part 3: the batched Update split over lanes (one lane from 8 live particles on) must give the
    // interpreter's bits for any lane count.
    auto spawn = test_threads::SpawnParallelFor{};
    spawn.lanes = lanes;
    if (lanes > 1) options.threads = spawn.threads();
    options.cpuParticlesPerLane=lanes==1 ? 1024 : 8;
    check(SpawnableHost::create(package,options,automatic));
    options.cpuParticleBatching = false;
    options.threads = {};
    check(SpawnableHost::create(referencePackage,options,reference));
    const auto stageIo=[&](auto&& wanted) {
        return std::any_of(systems.begin(),systems.end(),[&](const auto& system) {
            return std::any_of(system->program->stages.begin(),system->program->stages.end(),[&](const auto& stage) {
                return std::any_of(stage.io.begin(),stage.io.end(),[&](const auto& io) { return wanted(io); }); }); }); };
    const auto publishing=stageIo([](const auto& io) { return (io.kind==1 || io.kind==3) && cpu_particle_detail::nonzero(io.root); }),
        receiving=stageIo([](const auto& io) { return io.kind==2; });
    auto published = std::size_t{};
    auto time = 0.0;
    for (auto frame=0;frame<300;++frame) {
        // #151: an input Signal of the stage, twice in some steps: those run on the interpreter, between batched ones.
        if (playPhases && (frame==95 || frame==200))
            for (auto* host : {automatic.get(), reference.get()}) check(host->fireGameSignal(frame==95 ? "loop" : "end"));
        for (auto sent=0;receiving && sent<(frame%33==27 ? 2 : frame%11==5 ? 1 : 0);++sent)
            require(automatic->fireGameSignal("trigger")==reference->fireGameSignal("trigger"),"The hosts took the Signal differently.");
        if (frame==40 || frame==60 || frame==90) {
            const auto scale = frame==40 ? 0.0 : frame==60 ? .25 : 1.0;
            check(automatic->setTimeScale(scale)); check(reference->setTimeScale(scale));
        }
        const auto delta = frame==0 ? 0.0 : expectedNote ? .25 : frame%7==0 ? .1 : frame%3==0 ? 1.0/120 : 1.0/60;
        time += delta;
        if (frame % 25 == 0) { // #270: a step's shared values follow the host's quality
            auto quality = HostQualitySnapshot{};
            quality.availability = HostQualityAvailability::Known;
            quality.tier = static_cast<HostQualityTier>(frame / 25 % 5);
            quality.frameSerial = static_cast<std::uint64_t>(frame) + 1;
            check(automatic->setHostQuality(quality)); check(reference->setHostQuality(quality));
        }
        if (movingOwner) { moveOwner(*automatic, frame); moveOwner(*reference, frame); }
        const auto actual = automatic->advance(time,delta), expected = reference->advance(time,delta);
        require(actual == expected, "Batch and interpreter returned different status codes.");
        // #581: a wrong value ends nothing. Both told it in the same step, about the same node.
        if (expectedNote && frame == noteFrame) {
            const auto notes = package.valueNotes->all(), others = referencePackage.valueNotes->all();
            require(!notes.empty() && notes.size() == others.size(), "The two paths did not tell the same number of wrong values.");
            // The batch finds them node by node and the interpreter particle by particle, so not in the same order.
            for (const auto& note : notes)
                require(std::any_of(others.begin(), others.end(), [&](const auto& other) { return note.nodes == other.nodes && note.text == other.text; }),
                    std::string(path) + ": only the batch told " + note.text->key);
            if (std::none_of(notes.begin(), notes.end(), [&](const auto& note) { return std::strcmp(note.text->key, expectedNote) == 0; }))
                throw std::runtime_error(std::string(path) + ": told " + notes.front().text->key + " and not " + expectedNote);
        }
        check(actual);
        for (const auto& system : systems) {
            auto count = std::size_t{}, otherCount = std::size_t{};
            check(automatic->cpuParticleCount(system->id.data(),count));
            check(reference->cpuParticleCount(system->id.data(),otherCount));
            require(count==otherCount, "Batch changed particle emission or retirement.");
            std::array<CpuParticleSnapshot,39> copied{};
            std::array<CpuParticleTiming,39> clocks{};
            copied.front().id=copied.back().id=UINT64_MAX;
            clocks.front().age=clocks.back().age=-123;
            for (auto index=0u;index<count;++index) {
                if (index%37==0) {
                    std::size_t written=999;
                    check(automatic->cpuParticleRead({},system->id.data(),index,copied.data()+1,clocks.data()+1,37,written));
                    require(written==std::min(std::size_t{37},count-index),"Bulk read returned the wrong range length.");
                    require(copied.front().id==UINT64_MAX && copied.back().id==UINT64_MAX &&
                        clocks.front().age==-123 && clocks.back().age==-123,"Bulk read overran caller buffers.");
                }
                auto a = CpuParticleSnapshot{}, b = CpuParticleSnapshot{};
                check(automatic->cpuParticleAt(system->id.data(),index,a));
                check(reference->cpuParticleAt(system->id.data(),index,b));
                require(std::memcmp(&a,&b,sizeof(a))==0, "Batch changed full particle state or stable ordering.");
                const auto numbers = {a.position[0], a.position[1], a.position[2], a.color[0], a.color[1], a.color[2], a.color[3], a.size[0], a.size[1]};
                require(!expectedNote || std::all_of(numbers.begin(), numbers.end(), [](float number) { return std::isfinite(number); }),
                    "A particle kept a value that is not finite.");
                require(std::memcmp(&a,&copied[1+index%37],sizeof(a))==0,"Bulk read changed snapshot values or ordering.");
                auto ta = CpuParticleTiming{}, tb = CpuParticleTiming{};
                check(automatic->cpuParticleTiming({},system->id.data(),index,ta));
                check(reference->cpuParticleTiming({},system->id.data(),index,tb));
                require(ta.age==tb.age && ta.life==tb.life, "Batch changed particle age/lifetime.");
                require(ta.age==clocks[1+index%37].age && ta.life==clocks[1+index%37].life,"Bulk read changed animation timing.");
            }
            std::size_t written=999;
            check(automatic->cpuParticleRead({},system->id.data(),count,copied.data(),nullptr,1,written));
            require(written==0,"Bulk read at the end must be empty.");
            require(automatic->cpuParticleRead({},system->id.data(),count+1,copied.data(),nullptr,1,written)==Result::InvalidArgument && written==0,
                "Bulk read must reject an index past the live range.");
        }
        published += compareSent(*automatic, *reference);
        compareHeard(*automatic, *reference);
    }
    require((published != 0) == publishing, "A stage whose outputs the graph reads sent nothing, or one that nobody reads sent something.");
    // #151: the statistics report the path each stage took and the reason; the reference host has batching off.
    auto effect = EffectStatistics{};
    auto automaticSystems = std::vector<SystemStatistics>{}, referenceSystems = std::vector<SystemStatistics>{};
    check(automatic->statistics(effect, &automaticSystems));
    check(reference->statistics(effect, &referenceSystems));
    for (const auto& stats : referenceSystems)
        for (const auto& stage : stats.stages)
            require(stage.batchedRuns == 0 && (stage.fallback == CpuBatchFallback::Disabled || stage.fallback == CpuBatchFallback::NotRun),
                "A host with batching off reported batch runs.");
    for (auto index = std::size_t{}; index < automaticSystems.size(); ++index)
        require(automaticSystems[index].droppedEvents == referenceSystems[index].droppedEvents &&
            automaticSystems[index].droppedSpawns == referenceSystems[index].droppedSpawns, "Batch changed the counted drops.");
    for (const auto& stats : automaticSystems) {
        const auto& update = stats.stages[1];
        // #581: with a division by 0 that no particle chooses, the interpreter looks at the 1st, 2nd, 4th, 8th ... block.
        if (onlyBatched && update.interpretedRuns > (seldomLooks ? update.batchedRuns / 20 : 0))
            throw std::runtime_error(std::string(path) + ": " + std::to_string(update.interpretedRuns) + " particles ran again on the interpreter");
        if (!anySelection && automaticBatching && expectBatch && update.fallback != CpuBatchFallback::Events) {
            if (update.fallback != CpuBatchFallback::None)
                throw std::runtime_error(std::string(path) + ": the batched Update stage reported " +
                    cpuBatchFallbackName(update.fallback));
            if (lanes > 1 && stats.particles >= 16 && update.lanes < 2)
                throw std::runtime_error(std::string(path) + ": the batched Update did not use several lanes");
        }
        if (!anySelection && !expectBatch)
            require(update.fallback != CpuBatchFallback::None && update.interpretedRuns > 0, "The interpreted Update stage reported the batch path.");
    }
    check(automatic->stop()); check(reference->stop());
    for (const auto& system : systems) {
        auto count=std::size_t{};
        check(automatic->cpuParticleCount(system->id.data(),count));
        require(count==0,"Stop retained batched particles.");
    }
}
// #384: the instances of a group share the VM that runs what the batch path cannot. In one step a Signal sends every
// instance through it; later the block of one instance is replayed on it, because particle 40 has a wrong value (#581: and all go on). What the particles
// published arrives once, from their own instance, in the interpreter's order.
void groupReplay(const char* path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Could not read the group fixture.");
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package));
    auto threads = test_threads::SpawnParallelFor{};
    threads.lanes = lanes;
    std::unique_ptr<SpawnableHost> hosts[2]; // batched, interpreter
    for (auto which = 0; which < 2; ++which)
    {
        auto options = SpawnableHostOptions{};
        options.cpuParticleBatching = which == 0;
        if (which == 0 && lanes > 1) options.threads = threads.threads();
        options.cpuParticlesPerLane = lanes == 1 ? 1024 : 8;
        options.instanceGroupParticlesPerTask = 1;
        check(SpawnableHost::create(package, options, hosts[which]));
        check(hosts[which]->advance(0, 0));
    }
    std::vector<SpawnableScope> instances[2];
    auto published = std::vector<cpu_particle_detail::SentSignals::Signal>{}; // by one instance in one step
    for (auto frame = 1; frame <= 61; ++frame)
    {
        for (auto which = 0; which < 2; ++which)
        {
            auto& host = *hosts[which];
            if (frame <= 3) check(host.fireGameSignal("start"));
            if (frame == 6) check(host.fireGameSignal("trigger"));
            // The instance with the wrong value is not the one that made the VM.
            if (frame == 10) check(host.forceTerminate(instances[which][0]));
            const auto result = host.advance(frame / 60.0, 1.0 / 60);
            check(result);
            for (auto event = NamedIoEvent{}; host.popGameIoEvent(event);) {}
            for (auto event = SpawnableHostEvent{}; host.popEvent(event);)
            {
                if (event.kind != SpawnableHostEventKind::Spawn) continue;
                auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, event.instanceId};
                std::copy_n(event.containerId, 16, scope.containerId);
                instances[which].push_back(scope);
            }
        }
        require(instances[0].size() == std::min<std::size_t>(frame, 3) && instances[1].size() == instances[0].size(),
            "The group did not start three instances.");
        for (auto index = std::size_t{}; index < instances[0].size(); ++index)
        {
            published.clear();
            static_cast<void>(compareSent(*hosts[0], *hosts[1], instances[0][index], instances[1][index], &published));
            if (frame < 61 || index != 1) continue;
            require(published.size() >= 39, "The replayed block did not publish its Signals.");
            for (auto first = published.begin(); first != published.end(); ++first)
                require(std::none_of(first + 1, published.end(), [&](const auto& other) { return other.particleId == first->particleId &&
                    other.io == first->io; }), "The replay published a Signal twice.");
        }
        if (frame != 6 && frame != 61) continue;
        auto effect = EffectStatistics{};
        auto systems = std::vector<SystemStatistics>{};
        check(hosts[0]->statistics(effect, &systems));
        require(systems.size() == 1 && systems[0].stages[1].fallback == (frame == 6 ? CpuBatchFallback::Events : CpuBatchFallback::None),
            "The group did not run on the VM that its instances share.");
    }
}
}
int runAll(int argc, char** argv)
{
    if (argc == 4 && std::string(argv[1]) == "--aot-only")
    {
        try
        {
            for (const auto automatic : {true, false})
                liberafx::cpu_particle_batch_tests::compare(argv[3], true, nullptr, 1, true, argv[2], automatic);
            std::cout << "AOT and reference CPU paths agree.\n";
            return 0;
        }
        catch (const std::exception& error)
        {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc < 4) { std::cout << "Supply batch, emission/retirement and fallback fixtures (last).\n"; return 77; }
    try {
        for (auto index=1;index<argc-1;++index) {
            const auto mode=std::string(argv[index]);
            if (mode == "--aot") {
                if (index+2 >= argc-1) throw std::runtime_error("Supply original and preoptimized packages.");
                const auto* original=argv[++index];
                const auto* optimized=argv[++index];
                for (const auto automatic : {true, false})
                    liberafx::cpu_particle_batch_tests::compare(optimized,true,nullptr,1,true,original,automatic);
            } else if (mode == "--optimized") {
                // The default compile (exports and the preview) against one without the optimizer, on both paths.
                if (index+2 >= argc-1) throw std::runtime_error("Supply original and optimized packages.");
                const auto* original=argv[++index];
                const auto* optimized=argv[++index];
                for (const auto automatic : {true, false})
                    liberafx::cpu_particle_batch_tests::compare(optimized,true,nullptr,1,true,
                        original,automatic,true);
            } else if (mode == "--unused-operation") {
                if (++index >= argc-1) throw std::runtime_error("Supply a fixture that reads Age.");
                liberafx::cpu_particle_batch_tests::requireNoLifetimeColor(argv[index]);
            } else if (mode == "--spawn-fallback") {
                if (++index >= argc-1) throw std::runtime_error("Supply the unsupported Spawn fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,nullptr,1,false);
            } else if (mode == "--birth-divide" || mode == "--birth-mixed") {
                if (++index >= argc-1) throw std::runtime_error("Supply the birth failure fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"Divide",0); // mixed: also a Lifetime below 0, which is 0 (#581)
            } else if (mode == "--divide-zero" || mode == "--mixed-error") {
                if (++index >= argc-1) throw std::runtime_error("Supply the division-by-zero fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"Divide"); // mixed: also a Lifetime below 0, which is 0 (#581)
            } else if (mode == "--late-error") {
                // #270 D: the first wrong value is on particle 40 (age 2, frame 8), past the first 32-particle block of a
                // wider chunk: the blocks before and after it stay batched, and the state matches the interpreter.
                if (++index >= argc-1) throw std::runtime_error("Supply the late-error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"Divide",8);
            } else if (mode == "--far-edges") {
                // #395: Smoothstep has no result for the edges of particle 40. The batch plan knows that its inputs are finite, and no
                // operation before it looks at its own results.
                if (++index >= argc-1) throw std::runtime_error("Supply the far-edges fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"NotAllowed",0);
            } else if (mode == "--compare-error") {
                // #151: the failing block's replay on the shared VM knows which Compare nodes already fired.
                if (++index >= argc-1) throw std::runtime_error("Supply the Compare error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"Divide",4);
            } else if (mode == "--group-replay") {
                if (++index >= argc-1) throw std::runtime_error("Supply the group fixture.");
                liberafx::cpu_particle_batch_tests::groupReplay(argv[index]);
            } else if (mode == "--count-error") {
                // #151: the replay knows the counts kept so far: the third Signal of particle 40 fails.
                if (++index >= argc-1) throw std::runtime_error("Supply the count error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"Divide",2);
            } else if (mode == "--moving") {
                // A batched Spawn that reads the Emitter Matrix, with the owner moving every frame.
                if (++index >= argc-1) throw std::runtime_error("Supply the package.");
                liberafx::cpu_particle_batch_tests::movingOwner = true;
                liberafx::cpu_particle_batch_tests::compare(argv[index],true);
                liberafx::cpu_particle_batch_tests::movingOwner = false;
            } else if (mode == "--batched" || mode == "--batched-looks") {
                if (++index >= argc-1) throw std::runtime_error("Supply the package.");
                liberafx::cpu_particle_batch_tests::onlyBatched = true;
                liberafx::cpu_particle_batch_tests::seldomLooks = mode == "--batched-looks";
                liberafx::cpu_particle_batch_tests::compare(argv[index],true);
                liberafx::cpu_particle_batch_tests::onlyBatched = liberafx::cpu_particle_batch_tests::seldomLooks = false;
            } else if (mode == "--own" || mode == "--own-error") {
                // #500: --own-error: Move has no finite result for particle 40 after the attributes were written.
                if (++index >= argc-1) throw std::runtime_error("Supply the own attributes fixture.");
                liberafx::cpu_particle_batch_tests::ownAttributes = true;
                liberafx::cpu_particle_batch_tests::onlyBatched = mode == "--own";
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,mode=="--own-error" ? "NotFinite" : nullptr);
                liberafx::cpu_particle_batch_tests::ownAttributes = liberafx::cpu_particle_batch_tests::onlyBatched = false;
            } else if (mode == "--select-error") {
                // #359: particle 40 chooses the input that divides by zero; only then it is told.
                if (++index >= argc-1) throw std::runtime_error("Supply the Select error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,"Divide",0);
            } else if (mode == "--phases") {
                if (++index >= argc-1) throw std::runtime_error("Supply the package.");
                liberafx::cpu_particle_batch_tests::playPhases = true;
                liberafx::cpu_particle_batch_tests::compare(argv[index],true);
                liberafx::cpu_particle_batch_tests::playPhases = false;
            } else if (mode == "--capacity") {
                // #267: a batched system's memory check counts only what it allocates. A 1,000,000-capacity
                // fountain whose Spawn and Update both batch keeps one shared VM per stage, so it starts; the
                // estimate used to charge every slot a VM and refused it (InsufficientWork) at any memory budget.
                if (++index >= argc-1) throw std::runtime_error("Supply the large package.");
                auto stream = std::ifstream(argv[index], std::ios::binary);
                liberafx::cpu_particle_batch_tests::require(stream.good(), "Could not read the large package.");
                const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
                auto package = liberafx::SpawnablePackage{};
                liberafx::cpu_particle_batch_tests::check(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package));
                std::vector<std::unique_ptr<liberafx::cpu_particle_detail::SystemProgram>> programs;
                liberafx::cpu_particle_batch_tests::check(liberafx::cpu_particle_detail::parse(
                    package.cpuPrograms.data(), package.cpuPrograms.size(), programs));
                for (auto& program : programs) {
                    auto system = std::unique_ptr<liberafx::cpu_particle_detail::System>{};
                    liberafx::cpu_particle_batch_tests::check(liberafx::cpu_particle_detail::startSystem(std::move(program), system, true));
                    liberafx::cpu_particle_batch_tests::require(system->capacity >= 1000000, "The large package is not 1,000,000 particles.");
                    liberafx::cpu_particle_batch_tests::require(!system->slotVms, "The large fountain should batch both stages.");
                }
                auto options = liberafx::SpawnableHostOptions{};
                auto host = std::unique_ptr<liberafx::SpawnableHost>{};
                liberafx::cpu_particle_batch_tests::check(liberafx::SpawnableHost::create(std::move(package), options, host));
            } else if (mode == "--any") {
                // Any package (the samples): automatic and interpreter agree whether or not a stage is batched.
                if (++index >= argc-1) throw std::runtime_error("Supply the package.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],false,nullptr,1,true,
                    nullptr,true,true);
            } else liberafx::cpu_particle_batch_tests::compare(argv[index],true);
        }
        liberafx::cpu_particle_batch_tests::compare(argv[argc-1],false);
        std::cout << "Batch/interpreter full state, timing, stable IDs, events, pause/slow, emission/retirement and Stop agree.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

int main(int argc, char** argv)
{
    // #151 part 3: the whole set on 1, 2 and 8 lanes, bit for bit against the interpreter.
    for (const auto count : {1u, 2u, 8u}) {
        liberafx::cpu_particle_batch_tests::lanes = count;
        const auto status = runAll(argc, argv);
        if (status != 0) {
            std::cerr << "(" << count << " lanes)\n";
            return status;
        }
    }
    return 0;
}
