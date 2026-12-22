#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include "../TestThreads.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace liberafx::cpu_particle_batch_tests {
inline std::uint32_t lanes = 1;
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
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
void moveOwner(SpawnableHost& host, int frame)
{
    const auto angle = frame * 0.037;
    const auto c = std::cos(angle), s = std::sin(angle), scale = 1.0 + 0.25 * std::sin(frame * 0.11);
    const double matrix[16] = {c * scale, 0, s * scale, 0.5 * frame, 0, scale, 0, -0.125 * frame, -s * scale, 0, c * scale, 3.0 - 0.01 * frame,
        0, 0, 0, 1};
    check(host.setOwnerMatrix(matrix, 16));
}
// The events both hosts published since the last call: the same ones in the same order. Returns how many.
std::size_t compareEvents(SpawnableHost& automatic, SpawnableHost& reference)
{
    auto a = CpuParticleEvent{}, b = CpuParticleEvent{};
    for (auto count = std::size_t{};; ++count) {
        const auto hasA=automatic.popCpuParticleEvent(a), hasB=reference.popCpuParticleEvent(b);
        require(hasA==hasB, "Batch changed event count.");
        if (!hasA) return count;
        require(std::memcmp(&a,&b,sizeof(a))==0, "Batch changed event payload or ordering.");
    }
}
void compare(const char* path, bool expectBatch, bool expectError = false, Result expectedFailure = Result::DivideByZero,
    int errorFrame = 1, bool expectSpawn = true, int expectFusion = -1, const char* referencePath = nullptr, bool automaticBatching = true,
    bool anySelection = false)
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Could not read compiled CPU fixture.");
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(),bytes.size(),package));
    auto referencePackage=SpawnablePackage{};
    if (referencePath) {
        auto referenceStream=std::ifstream(referencePath,std::ios::binary);
        require(referenceStream.good(),"Could not read the unoptimized reference package.");
        const auto original=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(referenceStream),{});
        check(loadSpawnablePackage(original.data(),original.size(),referencePackage));
        require(package.cpuPrograms.size()<referencePackage.cpuPrograms.size(),
            "Ahead-of-time compilation did not shrink the CPU binary.");
    }
    std::vector<std::unique_ptr<cpu_particle_detail::System>> systems;
    check(cpu_particle_detail::parse(package.cpuPrograms.data(), package.cpuPrograms.size(),systems));
    require(!systems.empty(), "No CPU systems in the fixture.");
    for (auto& system : systems) {
        check(system->initialize(nullptr,0,true));
        // A system without event outputs or signal inputs holds no queues: prepared hosts keep many idle worlds.
        const auto publishes=std::any_of(std::begin(system->stages),std::end(system->stages),[](const auto& stage) {
            return std::any_of(stage.io.begin(),stage.io.end(),[](const auto& io) { return io.kind==1 || io.kind==3; }); });
        const auto receives=std::any_of(system->callbacks.begin(),system->callbacks.end(),
            [](const auto& callback) { return callback.operation==0x36; });
        require(system->pending.empty()!=publishes && system->events.empty()!=publishes &&
            system->incoming.empty()!=receives, "Event queues were allocated for a system that cannot use them.");
        // #151: the plan says why a stage needs the interpreter.
        require((system->stages[1].planFallback == CpuBatchFallback::None) == system->updateBatch.enabled &&
            (system->stages[0].planFallback == CpuBatchFallback::None) == system->spawnBatch.enabled,
            "The batch plan's fallback reason does not match its selection.");
        if (!system->updateBatch.enabled) require(system->stages[1].planFallback != CpuBatchFallback::NotRun,
            "An Update stage on the interpreter has no fallback reason.");
        if (anySelection) continue; // --any: compare whichever stages the planner selects
        if (system->updateBatch.enabled != expectBatch)
        {
            throw std::runtime_error(std::string(path) + ": unexpected update batch selection: " +
                cpuBatchFallbackName(system->stages[1].planFallback));
        }
        require(system->spawnBatch.enabled == (expectBatch && expectSpawn), "The intended birth execution path was not selected.");
        if (expectBatch && expectSpawn) require(!system->slotVms && system->sharedSpawn && system->sharedUpdate,
            "Isolated stages retained per-particle VM storage.");
        if (movingOwner) require(!system->spawnBatch.uniforms.empty(),
            "The Spawn stage does not read the Emitter Matrix as a bound input.");
        // #270: what depends only on the Emitter Matrix runs once per step, not once per block.
        if (movingOwner) require(system->spawnBatch.frameSteps != 0 && !system->spawnBatch.sharedColumns.empty(),
            "The Spawn stage computes the Emitter Matrix work for every block.");
        if (expectFusion>=0) {
            const auto fused=std::count_if(system->updateBatch.values.begin(),system->updateBatch.values.end(),
                [](const auto& step) { return step.kind==cpu_particle_detail::BatchStepKind::LifetimeColor; });
            if (fused!=expectFusion) throw std::runtime_error(std::string(path)+": expected "+std::to_string(expectFusion)+
                " fused lifetime operations, got "+std::to_string(fused));
        }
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
    check(SpawnableHost::create(referencePath ? referencePackage : package,options,reference));
    const auto stageIo=[&](auto&& wanted) {
        return std::any_of(systems.begin(),systems.end(),[&](const auto& system) {
            return std::any_of(std::begin(system->stages),std::end(system->stages),[&](const auto& stage) {
                return std::any_of(stage.io.begin(),stage.io.end(),[&](const auto& io) { return wanted(io.kind); }); }); }); };
    const auto publishing=stageIo([](auto kind) { return kind==1 || kind==3; }), receiving=stageIo([](auto kind) { return kind==2; });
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
        const auto delta = frame==0 ? 0.0 : expectError ? .25 : frame%7==0 ? .1 : frame%3==0 ? 1.0/120 : 1.0/60;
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
        if (expectError && frame == errorFrame) {
            require(actual == expectedFailure, "Batched evaluation did not preserve the first failure in particle order.");
            static_cast<void>(compareEvents(*automatic, *reference));
            return;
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
        published += compareEvents(*automatic, *reference);
    }
    require((published != 0) == publishing, "A stage with outputs published nothing.");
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
}
int runAll(int argc, char** argv)
{
    if (argc == 4 && std::string(argv[1]) == "--aot-only")
    {
        try
        {
            liberafx::cpu_particle_batch_tests::compare(argv[3], true, false,
                liberafx::Result::DivideByZero, 1, true, 1, argv[2]);
            liberafx::cpu_particle_batch_tests::compare(argv[3], true, false,
                liberafx::Result::DivideByZero, 1, true, 1, argv[2], false);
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
                liberafx::cpu_particle_batch_tests::compare(optimized,true,false,liberafx::Result::DivideByZero,1,true,1,original);
                liberafx::cpu_particle_batch_tests::compare(optimized,true,false,liberafx::Result::DivideByZero,1,true,1,original,false);
            } else if (mode == "--optimized") {
                // The default compile (exports and the preview) against one without the optimizer, on both paths.
                if (index+2 >= argc-1) throw std::runtime_error("Supply original and optimized packages.");
                const auto* original=argv[++index];
                const auto* optimized=argv[++index];
                for (const auto automatic : {true, false})
                    liberafx::cpu_particle_batch_tests::compare(optimized,true,false,liberafx::Result::DivideByZero,1,true,-1,
                        original,automatic,true);
            } else if (mode == "--fused" || mode == "--unfused") {
                if (++index >= argc-1) throw std::runtime_error("Supply the lifetime-color fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,false,liberafx::Result::DivideByZero,1,true,
                    mode=="--fused" ? 1 : 0);
            } else if (mode == "--spawn-fallback") {
                if (++index >= argc-1) throw std::runtime_error("Supply the unsupported Spawn fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,false,liberafx::Result::DivideByZero,1,false);
            } else if (mode == "--birth-divide" || mode == "--birth-mixed") {
                if (++index >= argc-1) throw std::runtime_error("Supply the birth failure fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,true,
                    mode=="--birth-mixed" ? liberafx::Result::InvalidArgument : liberafx::Result::DivideByZero,0);
            } else if (mode == "--divide-zero" || mode == "--mixed-error") {
                if (++index >= argc-1) throw std::runtime_error("Supply the division-by-zero fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,true,
                    mode=="--mixed-error" ? liberafx::Result::InvalidArgument : liberafx::Result::DivideByZero);
            } else if (mode == "--late-error") {
                // #270 D: the first error is on particle 40 (age 2, frame 8), past the first 32-particle block of a
                // wider chunk: the blocks before it commit, and the error and state match the interpreter.
                if (++index >= argc-1) throw std::runtime_error("Supply the late-error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,true,liberafx::Result::DivideByZero,8);
            } else if (mode == "--compare-error") {
                // #151: the failing block's replay on the shared VM knows which Compare nodes already fired.
                if (++index >= argc-1) throw std::runtime_error("Supply the Compare error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,true,liberafx::Result::DivideByZero,4);
            } else if (mode == "--count-error") {
                // #151: the replay knows the counts kept so far: the third Signal of particle 40 fails.
                if (++index >= argc-1) throw std::runtime_error("Supply the count error fixture.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],true,true,liberafx::Result::DivideByZero,2);
            } else if (mode == "--moving") {
                // A batched Spawn that reads the Emitter Matrix, with the owner moving every frame.
                if (++index >= argc-1) throw std::runtime_error("Supply the package.");
                liberafx::cpu_particle_batch_tests::movingOwner = true;
                liberafx::cpu_particle_batch_tests::compare(argv[index],true);
                liberafx::cpu_particle_batch_tests::movingOwner = false;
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
                std::vector<std::unique_ptr<liberafx::cpu_particle_detail::System>> systems;
                liberafx::cpu_particle_batch_tests::check(liberafx::cpu_particle_detail::parse(
                    package.cpuPrograms.data(), package.cpuPrograms.size(), systems));
                for (auto& system : systems) {
                    liberafx::cpu_particle_batch_tests::require(system->capacity >= 1000000, "The large package is not 1,000,000 particles.");
                    liberafx::cpu_particle_batch_tests::check(system->initialize(nullptr, 0, true));
                    liberafx::cpu_particle_batch_tests::require(!system->slotVms, "The large fountain should batch both stages.");
                }
                auto options = liberafx::SpawnableHostOptions{};
                auto host = std::unique_ptr<liberafx::SpawnableHost>{};
                liberafx::cpu_particle_batch_tests::check(liberafx::SpawnableHost::create(std::move(package), options, host));
            } else if (mode == "--any") {
                // Any package (the samples): automatic and interpreter agree whether or not a stage is batched.
                if (++index >= argc-1) throw std::runtime_error("Supply the package.");
                liberafx::cpu_particle_batch_tests::compare(argv[index],false,false,liberafx::Result::DivideByZero,1,true,-1,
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
