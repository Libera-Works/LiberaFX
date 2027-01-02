#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "liberafx/engine/Topology/LbTopologySequential.h"
#include "SystemTestSupport.h"
#include <algorithm>
#include <array>
#include "../TestCheck.h"
#include <cmath>
#include <fstream>
#include <iterator>
#include <iostream>
#include <limits>
#include <utility>

namespace liberafx::cpu_particle_tests {
using Bytes = std::vector<std::uint8_t>;

auto emptyProgram() -> Bytes
{
    return runtime_test_fixture::promoteSimpleProgram(
        {'L', 'F', 'X', 'B', 2, 0, 1, 0, 0, 0, 0, 0, 96, 0, 0, 0});
}
void u32(Bytes& bytes, std::uint32_t value)
{
    for (auto index = 0u; index < 4; ++index)
    {
        bytes.push_back(static_cast<std::uint8_t>(value >> (index * 8)));
    }
}
void number(Bytes& bytes, double value)
{
    auto bits = std::uint64_t{};
    std::memcpy(&bits, &value, sizeof(bits));
    for (auto index = 0u; index < 8; ++index)
    {
        bytes.push_back(static_cast<std::uint8_t>(bits >> (index * 8)));
    }
}
auto payload(std::uint32_t capacity, std::uint32_t burst, double rate) -> Bytes
{
    auto bytes = Bytes{};
    u32(bytes, liberafx::formatVersions::kLbCpuParticlePackage);
    u32(bytes, 1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    u32(bytes, capacity);
    u32(bytes, 1234);
    u32(bytes, 32);
    number(bytes, rate);
    u32(bytes, burst);
    number(bytes, 0.0);
    bytes.resize(bytes.size() + 16, 0);
    u32(bytes, 0);
    u32(bytes, 0);
    bytes.resize(bytes.size() + 16, 0); // No rate source.
    u32(bytes, 0);
    bytes.push_back(1); // Emission can continue.
    for (auto stage = 0u; stage < 2; ++stage)
    {
        bytes.resize(bytes.size() + 16, 0);
        auto program = emptyProgram();
        u32(bytes, static_cast<std::uint32_t>(program.size()));
        bytes.insert(bytes.end(), program.begin(), program.end());
        u32(bytes, 0);
    }
    u32(bytes, 0); // No tags.
    bytes.push_back(0); // No Draw Matrix rows.
    u32(bytes, 0xffffffffu); // No Rotation channel (#127).
    u32(bytes, 0xffffffffu); // No Orientation channel (#127).
    u32(bytes, 0); // No Constraint (#469).
    u32(bytes, 0); // No Fields.
    u32(bytes, 0); // No Point Set table.
    u32(bytes, 0); // No Local Fields (#120).
    return bytes;
}
auto inlineJob(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}
// #469: a Constraint links with the topologies of its package, so a package without any Point Set or topology is refused.
void constraintWithoutSetsTest()
{
    const auto plain = payload(8, 3, 0);
    auto list = Bytes{0}; // no RestScale channel
    for (const auto value : {1u, 0u, 1u, 0xffffffffu, 0u, 0xffffffffu, 0u, 8u, 1u}) u32(list, value); // one Constraint: Stretch = set 0, no Bend, no Tethers, 8 iterations, 1 substep
    for (const auto value : {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0}) number(list, value); // the last one: Tether Length
    u32(list, 0); // no topology of the step
    u32(list, 0); // no Constraint Shape
    auto parsed = cpu_particle_detail::ConstraintSolver{};
    LIBERAFX_CHECK(parsed.read(list.data(), list.size()));
    // A damaged count of Constraints is refused before memory is taken for it, also when it is below the bytes that are left.
    for (const auto claimed : {2u, static_cast<std::uint32_t>(list.size() - 5)})
    {
        auto damaged = Bytes{0};
        u32(damaged, claimed);
        damaged.insert(damaged.end(), list.begin() + 5, list.end());
        auto refused = cpu_particle_detail::ConstraintSolver{};
        LIBERAFX_CHECK(!refused.read(damaged.data(), damaged.size()) && refused.cards.capacity() == 0);
    }
    auto bytes = plain;
    bytes[76] = cpu_particle_detail::ConstraintSolver::channels; // the system's custom channels
    auto blob = Bytes{};
    u32(blob, static_cast<std::uint32_t>(list.size()));
    blob.insert(blob.end(), list.begin(), list.end());
    bytes.erase(bytes.end() - 16, bytes.end() - 12);
    bytes.insert(bytes.end() - 12, blob.begin(), blob.end());
    auto systems = std::vector<std::unique_ptr<cpu_particle_detail::SystemProgram>>{};
    LIBERAFX_CHECK(cpu_particle_detail::parse(bytes.data(), bytes.size(), systems) == Result::Ok && !systems.front()->constraints.empty());
    auto world = std::unique_ptr<CpuParticleWorld>{};
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
    bytes = plain;
    bytes[76] = cpu_particle_detail::ConstraintSolver::channels;
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok); // the same system without it
}
void poolTests()
{
    auto bytes = payload(8, 3, 0);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    LIBERAFX_CHECK(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    LIBERAFX_CHECK(world->advance(root, 0, true, {}) == Result::Ok);
    auto id = std::array<std::uint8_t, 16>{1};
    auto count = std::size_t{};
    LIBERAFX_CHECK(world->count(id.data(), count) == Result::Ok && count == 3);
    auto snapshot = CpuParticleSnapshot{};
    auto timing = CpuParticleTiming{};
    for (auto index = 0u; index < 3; ++index)
    {
        LIBERAFX_CHECK(world->at(id.data(), index, snapshot) == Result::Ok && snapshot.id == index + 1);
        LIBERAFX_CHECK(snapshot.color[3] == 1 && snapshot.size[0] == 1 && snapshot.position[0] == 0);
    }
    LIBERAFX_CHECK(world->advance(root, 0, true, {}) == Result::Ok && world->activeCount() == 3);
    LIBERAFX_CHECK(world->advance(root, 1, false, {}) == Result::Ok && world->activeCount() == 3);
    LIBERAFX_CHECK(world->timing(id.data(), 0, timing) == Result::Ok && timing.age == 1 && timing.life == 2);
    auto materialValues = std::array<LiberaParticleMaterialValues, 3>{};
    auto materialWritten = std::size_t{};
    LIBERAFX_CHECK(world->readMaterial(id.data(), 0, materialValues.data(), materialValues.size(), materialWritten) == Result::Ok);
    LIBERAFX_CHECK(materialWritten == 3 && materialValues[0].standard[0] == .5f && materialValues[0].standard[1] == 1 && materialValues[0].standard[2] == 2);
    LIBERAFX_CHECK(materialValues[0].standard[3] != materialValues[1].standard[3] && materialValues[0].standard[3] >= 0 && materialValues[0].standard[3] <= 1);
    LIBERAFX_CHECK(materialValues[0].color[3] == 1 && materialValues[0].custom[15] == 0);
    auto repeatedMaterial = LiberaParticleMaterialValues{};
    LIBERAFX_CHECK(world->readMaterial(id.data(), 0, &repeatedMaterial, 1, materialWritten) == Result::Ok && materialWritten == 1);
    LIBERAFX_CHECK(std::memcmp(&repeatedMaterial, &materialValues[0], sizeof(repeatedMaterial)) == 0);
    LIBERAFX_CHECK(world->readMaterial(id.data(), 4, &repeatedMaterial, 1, materialWritten) == Result::InvalidArgument && materialWritten == 0);
    LIBERAFX_CHECK(world->timing(id.data(), 3, timing) != Result::Ok);
    LIBERAFX_CHECK(world->advance(root, 2, false, {}) == Result::Ok && world->activeCount() == 0);
    LIBERAFX_CHECK(world->advance(root, 1, true, {}) == Result::InvalidArgument);
    bytes = payload(2, 0, 3);
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    LIBERAFX_CHECK(world->advance(root, 0, true, {}) == Result::Ok);
    LIBERAFX_CHECK(world->advance(root, 1, true, {}) == Result::Ok);
    // #109: emission beyond the capacity (3 requested, 2 fit) is dropped and counted; the effect keeps running.
    LIBERAFX_CHECK(world->activeCount() == 2 && world->drops().spawns == 1);
    {
        // #128: the same numbers per system (merged by id), with the storage of the two slots.
        auto systems = std::vector<SystemStatistics>{};
        world->collectStatistics(systems);
        LIBERAFX_CHECK(systems.size() == 1 && systems[0].scopes == 1 && systems[0].particles == 2 && systems[0].capacity == 2);
        LIBERAFX_CHECK(systems[0].droppedSpawns == 1 && systems[0].bytes >= 2 * 14 * sizeof(double));
        world->collectStatistics(systems, false);
        LIBERAFX_CHECK(systems.size() == 1 && systems[0].scopes == 1 && systems[0].droppedSpawns == 2);
        LIBERAFX_CHECK(world->fieldTruncations().fields == 0 && world->fieldTruncations().particleFields == 0);
    }
    bytes[0] = 2;
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
    bytes[0] = 0;
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
    bytes = payload(2, 0, 3);
    bytes.pop_back();
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::InvalidBinary);
}

// The ids of the live particles, in slot order.
auto liveIds(const cpu_particle_detail::System& system) -> std::vector<std::uint64_t>
{
    auto ids = std::vector<std::uint64_t>{};
    for (auto slot = std::uint32_t{}; slot < system.capacity; ++slot)
    {
        if (system.particleData.active[slot]) ids.push_back(system.particleData.id[slot]);
    }
    return ids;
}

// #384: a system starts with 8 slots and doubles them, so its storage follows the particles, not a chunk of 64; a world
// that is used again keeps its room.
void smallStorageTests()
{
    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    LIBERAFX_CHECK(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    const auto id = std::array<std::uint8_t, 16>{1};
    const auto bytesOf = [&](std::uint32_t capacity, std::uint32_t burst) {
        const auto package = payload(capacity, burst, 0);
        auto world = std::unique_ptr<CpuParticleWorld>{};
        LIBERAFX_CHECK(CpuParticleWorld::create(package.data(), package.size(), nullptr, 0, world) == Result::Ok);
        auto bytes = std::uint64_t{};
        auto runs = std::uint64_t{};
        for (auto life = 0; life < 2; ++life)
        {
            LIBERAFX_CHECK(world->advance(root, 0, true, {}) == Result::Ok && world->activeCount() == burst);
            for (auto index = 0u; index < burst; ++index)
            {
                auto snapshot = CpuParticleSnapshot{};
                LIBERAFX_CHECK(world->at(id.data(), index, snapshot) == Result::Ok && snapshot.id == index + 1);
            }
            auto systems = std::vector<SystemStatistics>{};
            world->collectStatistics(systems);
            LIBERAFX_CHECK(systems.size() == 1 && (life == 0 || systems[0].bytes == bytes));
            bytes = systems[0].bytes;
            // The host has added what the life before ran when it gave the world back, so this one counts from 0.
            const auto& spawn = systems[0].stages[0];
            LIBERAFX_CHECK(life == 0 || spawn.batchedRuns + spawn.interpretedRuns == runs);
            runs = spawn.batchedRuns + spawn.interpretedRuns;
            LIBERAFX_CHECK(runs == burst);
            LIBERAFX_CHECK(world->resetForPoolReuse() == Result::Ok);
        }
        return bytes;
    };
    LIBERAFX_CHECK(bytesOf(1000, 1) == bytesOf(8, 8) && bytesOf(1000, 9) == bytesOf(16, 16));
    LIBERAFX_CHECK(bytesOf(1000, 17) == bytesOf(32, 32) && bytesOf(1000, 33) == bytesOf(64, 64));
    LIBERAFX_CHECK(bytesOf(1000, 65) == bytesOf(128, 128) && bytesOf(3, 1) < bytesOf(8, 1));
}
// #500: how wide a step runs follows from its live particles, not from the room the system has.
void stepWidthTests()
{
    using namespace cpu_particle_detail;
    auto plan = ParticleBatchPlan{};
    plan.maxWidth = 512;
    auto system = System{};
    system.updateWidth = 1024;
    system.updateWidthIndex = 5;
    const std::pair<std::size_t, std::size_t> expected[] = {{0, 0}, {32, 0}, {33, 1}, {64, 1}, {200, 3}, {512, 4}, {5000, 4}};
    for (const auto& [live, index] : expected)
    {
        system.live = live;
        LIBERAFX_CHECK(system.stepWidthIndexOf(plan) == index);
    }
    system.updateWidth = 64; // storage that has not grown yet
    system.updateWidthIndex = 1;
    LIBERAFX_CHECK(system.stepWidthIndexOf(plan) == 1);
}
// #384: the working columns of a group: one set a thread, phase and width in use, laid out from the plan, freed with the width.
void sharedWorkTests()
{
    using namespace cpu_particle_detail;
    // Two phases of the owner (#151): the second has a constant of its own and runs at most 64 wide.
    auto plans = std::vector<ParticleBatchPlan>(2);
    auto& plan = plans[0];
    const float numbers[2] = {3, -5};
    auto constants = std::uint32_t{}, value = std::uint32_t{};
    LIBERAFX_CHECK(plan.constant(numbers, 2, constants) && plan.allocate(1, value) && plan.columns == 3);
    plan.enabled = true;
    plan.maxWidth = 128;
    auto other = std::uint32_t{};
    LIBERAFX_CHECK(plans[1].constant(numbers + 1, 1, other) && plans[1].allocate(1, value) && other == constants);
    plans[1].enabled = true;
    plans[1].maxWidth = 64;
    LIBERAFX_CHECK(plan.allocate(1, value) && plan.columns == 4);
    auto works = BatchWorks{};
    works.users[0] = 5; // 32 wide
    works.users[2] = 1; // 128 wide
    works.prepare(3, plans, plans);
    LIBERAFX_CHECK(works.workers.size() == 3);
    for (auto& each : works.workers)
    {
        const auto& worker = each.phases[0];
        const auto& second = each.phases[1];
        LIBERAFX_CHECK(worker.spawn && worker.update[0] && worker.update[1] && worker.update[2] && !worker.update[3] && !worker.update[5]);
        LIBERAFX_CHECK(worker.spawn->width == 32 && worker.update[2]->width == 128 && worker.update[2]->block.size() == 128);
        for (auto lane = 0u; lane < 128; ++lane)
            LIBERAFX_CHECK(worker.update[2]->column(constants)[lane] == 3 && worker.update[2]->column(constants + 1)[lane] == -5);
        // The 128 wide system runs the second plan 64 wide.
        LIBERAFX_CHECK(second.spawn && second.update[0] && second.update[1] && !second.update[2] && !each.phases[2].spawn);
        LIBERAFX_CHECK(second.update[1]->width == 64 && second.update[1]->column(other)[63] == -5);
    }
    const auto* kept = works.workers[2].phases[0].update[0].get();
    const auto before = works.bytes();
    works.users[2] = 0;
    works.prepare(1, plans, plans); // fewer threads now: nothing new, and the unused width goes on every worker
    LIBERAFX_CHECK(works.workers.size() == 3 && works.workers[2].phases[0].update[0].get() == kept && works.bytes() < before);
    for (auto& worker : works.workers) LIBERAFX_CHECK(!worker.phases[0].update[1] && !worker.phases[0].update[2] && !worker.phases[1].update[1] && worker.phases[1].update[0] && worker.phases[0].spawn);
    // The same columns again keep what they hold; another width starts from the plan.
    auto& work = *works.workers[0].phases[0].spawn;
    work.column(value)[7] = 9;
    work.constantsFilled = 32;
    work.use(plan, 32);
    LIBERAFX_CHECK(work.column(value)[7] == 9 && work.constantsFilled == 32);
    work.use(plan, 64);
    LIBERAFX_CHECK(work.column(value)[7] == 0 && work.constantsFilled == 0 && work.column(constants)[63] == 3);
}
void batchFallbackAndDeathTests()
{
    using namespace cpu_particle_detail;
    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    LIBERAFX_CHECK(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    const auto makeSystem = [] {
        auto bytes = payload(4, 3, 0);
        auto systems = std::vector<std::unique_ptr<SystemProgram>>{};
        LIBERAFX_CHECK(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        auto system = std::unique_ptr<System>{};
        LIBERAFX_CHECK(startSystem(std::move(systems[0]), system, false) == Result::Ok);
        // Empty VMs let the deliberately malformed test-only batch plan
        // replay successfully via the same scalar fallback as a real plan.
        for (auto stage = 0u; stage < 2; ++stage)
        {
            auto& vm = system->tables->works.workers[0].vms[stage];
            const auto& tables = system->program->stages[stage];
            vm = std::make_unique<StageVm>();
            vm->work.allocate(tables.workStride, tables.program.workAlignment());
            LIBERAFX_CHECK(vm->instance.initialize(tables.program, static_cast<double*>(vm->work.data),
                tables.workStride / sizeof(double)) == Result::Ok);
            programOf(*system).stages[stage].plans[0].enabled = system->stages[stage].batched = true;
        }
        return system;
    };
    auto system = makeSystem();
    auto invalidValue = BatchStep{}; // Table operation 0 is not an operation: the block replays in the interpreter.
    programOf(*system).stages[0].plans[0].values.push_back(invalidValue);
    LIBERAFX_CHECK(system->tick(root, 0, true, false, false, 0, {}) == Result::Ok);
    LIBERAFX_CHECK(system->stages[0].batched && system->stages[0].replayed && liveIds(*system) == std::vector<std::uint64_t>({1, 2, 3}));

    const auto addCommand = [](ParticleBatchPlan& plan, std::uint8_t operation, float value) {
        auto column = std::uint32_t{};
        LIBERAFX_CHECK(plan.constant(&value, 1, column));
        plan.addCommand(operation, 0, column, static_cast<std::uint8_t>(vm::LbVmType::Float));
    };
    system = makeSystem();
    addCommand(programOf(*system).stages[0].plans[0], 0x24, 0); // Set Lifetime 0
    LIBERAFX_CHECK(system->tick(root, 0, true, false, false, 0, {}) == Result::Ok && system->live == 0);
    LIBERAFX_CHECK(system->stages[0].batched && system->nextId == 4 && liveIds(*system).empty());

    system = makeSystem();
    addCommand(programOf(*system).stages[1].plans[0], 0x24, 0);
    LIBERAFX_CHECK(system->tick(root, 0, true, false, false, 0, {}) == Result::Ok && system->live == 0);
    LIBERAFX_CHECK(system->stages[1].batched && system->nextId == 4 && liveIds(*system).empty());

    system = makeSystem();
    system->stages[0].batched = false;
    LIBERAFX_CHECK(system->tick(root, 0, true, false, false, 0, {}) == Result::Ok && system->live == 3);
    addCommand(programOf(*system).stages[1].plans[0], 0x26, 2); // Set Age 2
    LIBERAFX_CHECK(system->tick(root, 1, false, false, false, 0, {}) == Result::Ok && system->live == 0);
    LIBERAFX_CHECK(system->stages[1].batched && liveIds(*system).empty());

    system = makeSystem();
    LIBERAFX_CHECK(system->tick(root, 0, true, false, false, 0, {}) == Result::Ok);
    system->particleData.life[0] = 0.5;
    programOf(*system).stages[1].plans[0].values.push_back(invalidValue);
    LIBERAFX_CHECK(system->tick(root, 1, false, false, false, 0, {}) == Result::Ok && system->stages[1].batched && system->stages[1].replayed);
    LIBERAFX_CHECK(liveIds(*system) == std::vector<std::uint64_t>({2, 3}));
    LIBERAFX_CHECK(system->tick(root, 2, false, false, false, 0, {}) == Result::Ok && system->live == 0);
    LIBERAFX_CHECK(liveIds(*system).empty());
}

void mixedDeathTests()
{
    using namespace cpu_particle_detail;
    // One real Update entry -> SetLife(0.5). The same valid program is used
    // by the scalar VM and the compiled batch plan.
    auto legacy = Bytes(16 + 3 * 256, 0);
    std::memcpy(legacy.data(), "LFXB", 4);
    legacy[4] = 3;
    legacy[6] = 1;
    legacy[8] = 3;
    legacy[13] = 1;
    auto constant = std::size_t{16};
    legacy[constant] = 1;
    legacy[constant + 16] = 1;
    legacy[constant + 17] = 1;
    runtime_test_fixture::put32(legacy, constant + 24, UINT32_MAX);
    runtime_test_fixture::put32(legacy, constant + 28, UINT32_MAX);
    const auto value = 0.5;
    std::memcpy(legacy.data() + constant + 32, &value, sizeof(value));
    auto descriptors = std::array<CustomNodeDescriptor, 2>{};
    for (auto index = 0u; index < 2; ++index)
    {
        const auto offset = std::size_t{16 + (index + 1) * 256};
        const auto type = typeId(index == 0 ? 5 : 0x24);
        legacy[offset] = static_cast<std::uint8_t>(index + 2);
        legacy[offset + 16] = 41;
        legacy[offset + 18] = index == 0 ? 0 : 1;
        legacy[offset + 19] = 1;
        std::copy(type.begin(), type.end(), legacy.begin() + offset + 24);
        runtime_test_fixture::put32(legacy, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input)
        {
            runtime_test_fixture::put32(legacy, offset + 48 + input * 8, UINT32_MAX);
            runtime_test_fixture::put32(legacy, offset + 208 + input * 4, UINT32_MAX);
        }
        std::copy(type.begin(), type.end(), descriptors[index].typeId);
        descriptors[index].abiVersion = 1;
        descriptors[index].execution = CustomExecution::Signal;
        descriptors[index].branchCount = 1;
    }
    descriptors[1].inputCount = 1;
    descriptors[1].inputTypes[0] = 1;
    const auto entry = std::size_t{16 + 256};
    const auto command = std::size_t{16 + 2 * 256};
    runtime_test_fixture::put32(legacy, entry + 208, 2);
    runtime_test_fixture::put32(legacy, command + 48, 0);
    legacy[command + 52] = 1;
    const auto updateBytes = runtime_test_fixture::promoteSimpleProgram(
        legacy, descriptors.data(), descriptors.size());
    const auto makeSystem = [&](bool batching) {
        const auto bytes = payload(4, 3, 1);
        auto systems = std::vector<std::unique_ptr<SystemProgram>>{};
        LIBERAFX_CHECK(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        systems[0]->stages[1].bytes = std::make_shared<const std::vector<std::uint8_t>>(updateBytes);
        systems[0]->stages[1].entry[0] = 2;
        auto system = std::unique_ptr<System>{};
        LIBERAFX_CHECK(startSystem(std::move(systems[0]), system, batching) == Result::Ok);
        LIBERAFX_CHECK(system->stages[1].batched == batching);
        return system;
    };
    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    LIBERAFX_CHECK(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    auto scalar = makeSystem(false);
    auto batch = makeSystem(true);
    const auto advance = [&](System& system) {
        LIBERAFX_CHECK(system.tick(root, 0, true, false, false, 0, {}) == Result::Ok && system.live == 3);
        system.particleData.life[0] = 3;   // Dies in the Update command.
        system.particleData.life[1] = 0.5; // Dies during the age gather.
        system.particleData.life[2] = 3;   // Dies in the Update command.
        LIBERAFX_CHECK(system.tick(root, 1, true, false, false, 0, {}) == Result::Ok && system.live == 1);
        // Only the particle born in this step is left: 1, 2 and 3 are dead.
        LIBERAFX_CHECK(liveIds(system) == std::vector<std::uint64_t>({4}));
    };
    advance(*scalar);
    advance(*batch);
    LIBERAFX_CHECK(batch->stages[1].batched); // Do not pass by scalar fallback alone.
}

void slotReuseAndPoolTests()
{
    auto systemId = std::array<std::uint8_t, 16>{1};
    auto bytes = payload(3, 1, 1);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world) == Result::Ok);
    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    LIBERAFX_CHECK(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);
    const auto idAt = [&](std::size_t index) {
        auto particle = CpuParticleSnapshot{};
        LIBERAFX_CHECK(world->at(systemId.data(), index, particle) == Result::Ok);
        return particle.id;
    };
    LIBERAFX_CHECK(world->advance(root, 0, true, {}) == Result::Ok);
    LIBERAFX_CHECK(world->activeCount() == 1 && idAt(0) == 1);
    LIBERAFX_CHECK(world->advance(root, 1, true, {}) == Result::Ok);
    LIBERAFX_CHECK(world->activeCount() == 2 && idAt(0) == 1 && idAt(1) == 2);
    // Particle 3 takes the slot of particle 1, and its own id.
    LIBERAFX_CHECK(world->advance(root, 2, true, {}) == Result::Ok);
    LIBERAFX_CHECK(world->activeCount() == 2 && idAt(0) == 3 && idAt(1) == 2);
    LIBERAFX_CHECK(world->resetForPoolReuse() == Result::Ok);
    LIBERAFX_CHECK(world->advance(root, 0, true, {}) == Result::Ok);
    LIBERAFX_CHECK(world->activeCount() == 1 && idAt(0) == 1);

    auto package = SpawnablePackage{};
    package.parentBytecode = emptyProgram();
    package.cpuPrograms = payload(3, 1, 1);
    package.autoDestroyWhenIdle = false;
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(package, options, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    auto host = static_cast<SpawnableHost*>(nullptr);
    LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    auto count = std::size_t{99};
    LIBERAFX_CHECK(host->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 0);
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
    LIBERAFX_CHECK(host->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 1);
    auto missingId = std::array<std::uint8_t, 16>{2};
    LIBERAFX_CHECK(host->cpuParticleCount({}, missingId.data(), count) == Result::InvalidHandle && count == 0);
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    LIBERAFX_CHECK(host->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 0);
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
    LIBERAFX_CHECK(host->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 1);
    LIBERAFX_CHECK(host->stop() == Result::Ok);
    LIBERAFX_CHECK(host->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 0);
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);

    package.cpuPrograms = payload(2, 1, 0);
    package.autoDestroyWhenIdle = true;
    auto finished = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(package, {}, finished) == Result::Ok);
    LIBERAFX_CHECK(finished->advance(0, 0) == Result::Ok);
    LIBERAFX_CHECK(finished->advance(2, 2) == Result::Ok && finished->rootFinished());
    LIBERAFX_CHECK(finished->cpuParticleCount({}, systemId.data(), count) == Result::Ok && count == 0);
}
// #402: a Signal keeps the values of its particle, and the graph's pin has the newest particle's.
void graphSignals(cpu_particle_detail::System& system)
{
    using namespace cpu_particle_detail;
    system.queues = std::make_unique<EventQueues>();
    auto& queue = *system.queues;
    queue.stride = 1;
    auto signal = Io{}, property = Io{};
    signal.kind = 3;
    property.kind = property.width = 1;
    signal.root[0] = 1;
    property.root[0] = 2;
    signal.stage = property.stage = 1;
    property.pin = 0;
    queue.pins.resize(1);
    queue.pins[0].io = &property;
    const auto send = [&](const Io& io, double value) {
        system.sendToGraph(io, &value, system.particleData.id[0]);
    };
    system.particleData.id[0] = 24;
    send(signal, 0);
    send(signal, 0);
    send(property, 7);
    system.particleData.id[0] = 11;
    send(signal, 0);
    send(property, 8);
    auto spawned = property; // a Property of the other stage is not this Signal's
    spawned.stage = 0;
    send(spawned, 9);
    LIBERAFX_CHECK(queue.pending.list.size() == 3 && queue.pending.rows == std::vector<double>({7, 7, 8}));
    LIBERAFX_CHECK(queue.pins[0].particleId == 24 && queue.pins[0].values[0] == 7 && queue.sent);
    // A lane of the batched Update keeps the Signals with their Properties, and else the newest value.
    auto lane = BatchEvents{};
    lane.newest.resize(1);
    lane.publish(0, 40, property, {1});
    lane.publish(1, 60, property, {2});
    lane.publish(2, 50, signal, {});
    lane.publish(2, 50, property, {3});
    lane.publish(3, 30, property, {4});
    LIBERAFX_CHECK(lane.published.size() == 2 && lane.rest && lane.published.back().values[0] == 3);
    system.publishRest(lane);
    LIBERAFX_CHECK(queue.pins[0].particleId == 60 && queue.pins[0].values[0] == 2 && lane.published.empty() && !lane.rest);
}

void scopedNodeTests()
{
    using namespace cpu_particle_detail;
    auto system = System{};
    system.particleData.initialize(1);
    system.particleData.reset(0,23);
    system.setCurrent(0);
    system.seed = 7;
    system.stepDelta = 0.5;
    auto context = Callback{{}, 0x21, 0};
    alignas(16) auto inputs = std::array<float, 16>{4, 2, 0};
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs.data();
    invocation.context = &context;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok);
    context.operation = 0x25;
    inputs = {};
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok);
    LIBERAFX_CHECK(system.particleData.position[0][0] == 2 && system.particleData.position[1][0] == 1);
    alignas(16) auto output = std::array<float, 4>{};
    invocation.outputs = output.data();
    context.operation = 0x16;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 23);
    context.operation = 0x43;
    inputs[4] = 3;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok);
    auto first = output;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output == first);
    system.particleData.id[0] = 24;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output != first);
    graphSignals(system);
    system.queues->incoming.resize(1);
    context.operation = 0x36;
    auto input = SignalInput{&system, &context};
    invocation.context = &input;
    LIBERAFX_CHECK(System::receive(invocation) == Result::Ok);
    LIBERAFX_CHECK(System::receive(invocation) == Result::Ok && system.droppedSignals == 1 && system.incomingCount == 1);
}
void materialFixture(const char* path, unsigned slot = 0, bool high = false, bool dynamic = false)
{
    auto stream = std::ifstream(path, std::ios::binary);
    auto bytes = Bytes(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>{});
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto id = std::array<std::uint8_t, 16>{}; std::copy_n(package.cpuPrograms.data() + 8, 16, id.data());
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
    auto values = std::array<LiberaParticleMaterialValues, 2>{}; auto written = std::size_t{};
    auto slots = std::array<std::uint32_t, 16>{};
    for (auto c = 0u; c < slots.size(); ++c) slots[c] = c;
    if (high) slots[0] = 63;
    LIBERAFX_CHECK(host->cpuParticleReadMaterial({}, id.data(), 0, values.data(), values.size(), written, high ? slots.data() : nullptr) == Result::Ok && written == 2);
    for (auto i = 0u; i < 2; ++i)
    {
        auto particle = CpuParticleSnapshot{}; LIBERAFX_CHECK(host->cpuParticleAt(id.data(), i, particle) == Result::Ok);
        std::cout << "material particle " << i << " x=" << particle.position[0] << " size=" << particle.size[0]
            << " custom=" << values[i].custom[0] << "," << values[i].custom[1] << "," << values[i].custom[2] << "," << values[i].custom[3] << std::endl;
        LIBERAFX_CHECK(std::abs(particle.position[0] - (i == 0 ? -.6 : .6)) < 1e-6);
        if (!dynamic) LIBERAFX_CHECK(values[i].custom[slot] == (i == 0 ? .25f : .75f));
    }
    if (high)
    {
        slots[0] = 62;
        LIBERAFX_CHECK(host->cpuParticleReadMaterial({}, id.data(), 0, values.data(), values.size(), written, slots.data()) == Result::Ok && values[0].custom[0] == 0);
        slots[0] = 63;
        LIBERAFX_CHECK(host->cpuParticleReadMaterial({}, id.data(), 0, values.data(), values.size(), written, slots.data()) == Result::Ok && values[0].custom[0] == .25f);
    }
    if (dynamic)
    {
        const auto extraSlots = std::array<std::uint32_t, 4>{16, 17, 18, 63};
        auto extra = std::array<float, 8>{};
        LIBERAFX_CHECK(host->cpuParticleReadMaterialCustom({}, id.data(), 0, extraSlots.data(), extraSlots.size(), extra.data(), 2, written) == Result::Ok && written == 2);
        LIBERAFX_CHECK(extra[3] == .25f && extra[7] == .75f);
        LIBERAFX_CHECK(host->cpuParticleReadMaterialCustom({}, id.data(), 1, extraSlots.data(), extraSlots.size(), extra.data(), 2, written) == Result::Ok && written == 1 && extra[3] == .75f);
        LIBERAFX_CHECK(host->cpuParticleReadMaterialCustom({}, id.data(), 2, extraSlots.data(), extraSlots.size(), extra.data(), 2, written) == Result::Ok && written == 0);
    }
}
void compiledFixture(const char* path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(stream.good());
    auto bytes = Bytes(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>{});
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    LIBERAFX_CHECK(package.packageVersion == liberafx::formatVersions::kLbSpawnablePackage && package.cpuPrograms.size() > 24);
    auto id = std::array<std::uint8_t, 16>{};
    std::copy_n(package.cpuPrograms.data() + 8, 16, id.data());
    auto systemMetadata = std::vector<std::unique_ptr<cpu_particle_detail::SystemProgram>>{};
    LIBERAFX_CHECK(cpu_particle_detail::parse(package.cpuPrograms.data(), package.cpuPrograms.size(), systemMetadata) == Result::Ok);
    auto inputSignal = std::array<std::uint8_t, 16>{};
    for (const auto& io : systemMetadata[0]->stages[1].io)
    {
        if (io.kind == 2)
        {
            inputSignal = io.node;
        }
    }
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
    auto count = std::size_t{};
    LIBERAFX_CHECK(host->cpuParticleCount(id.data(), count) == Result::Ok && count == 3);
    LIBERAFX_CHECK(host->dispatchSignal(inputSignal.data()) == Result::Ok);
    LIBERAFX_CHECK(host->advance(1, 1) == Result::Ok);
    auto snapshot = CpuParticleSnapshot{};
    LIBERAFX_CHECK(host->cpuParticleAt(id.data(), 0, snapshot) == Result::Ok);
    LIBERAFX_CHECK(snapshot.position[0] == 10); // Root Property -> per-particle Update VM -> Move -> native snapshot.
    LIBERAFX_CHECK(host->stop() == Result::Ok && host->activeCount() == 0);
}
// Nearby Particles: grid query versus brute force over the same snapshot.
// Read Particle By ID runtime ops. Custom-node inputs are 4-lane records, so
// id = inputs[0], attr = inputs[4], slot = inputs[8]. Garbage in the unused
// lanes inputs[1]/inputs[2] must not select the attribute.
void pathPositionTests()
{
    using namespace cpu_particle_detail;
    constexpr auto capacity = std::size_t{6};
    // A path that was never reserved ignores births and reports no particle.
    auto unused = PathIndex{};
    unused.noteBirth(0, 1);
    LIBERAFX_CHECK(unused.lastBorn == 0 && !unused.query(0, 1).found && unused.query(0, 1).count == 0.0);

    auto storage = ParticleStorage{};
    storage.initialize(capacity);
    // Births and deaths since the last snapshot boundary, in order.
    auto events = std::vector<topology::SequentialEvent>{};
    const auto record = [&](topology::SequentialEventKind kind, std::uint32_t slot)
    {
        auto event = topology::SequentialEvent{};
        event.kind = kind;
        event.node.ref.particle = storage.id[slot];
        event.node.order = static_cast<std::int64_t>(storage.id[slot]);
        event.node.position[0] = storage.position[0][slot];
        events.push_back(event);
    };
    auto path = PathIndex{};
    path.reserve(capacity);
    auto nextId = std::uint64_t{1};
    // Same hook order as the runtime Birth/Death sites (tick spawn loop and
    // spawnBatches): note the path birth, then the death if needed.
    const auto birth = [&](std::uint32_t slot, double x)
    {
        LIBERAFX_CHECK(!storage.active[slot]);
        const auto id = nextId++;
        storage.reset(slot, id);
        storage.position[0][slot] = x;
        record(topology::SequentialEventKind::Spawn, slot);
        path.noteBirth(slot, id);
        storage.active[slot] = 1;
        return id;
    };
    const auto death = [&](std::uint32_t slot)
    {
        LIBERAFX_CHECK(storage.active[slot]);
        record(topology::SequentialEventKind::Death, slot);
        storage.active[slot] = 0;
    };
    const auto slotOf = [&](std::uint64_t id)
    {
        auto found = capacity;
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (storage.active[slot] && storage.id[slot] == id)
            {
                found = slot;
            }
        }
        return found;
    };
    const auto queryId = [&](std::uint64_t id)
    {
        return path.query(slotOf(id), id);
    };

    // The Sequential reference, fed with the births and deaths at every
    // snapshot boundary (double-buffered storage).
    auto domain = topology::NodeRef{};
    domain.scope = 1;
    domain.generation = 1;
    domain.system[0] = 0x6B;
    auto owner = topology::SequentialState{};
    LIBERAFX_CHECK(topology::resetSequential(domain, 1, owner) == Result::Ok);
    auto nodeBuffers = std::array<std::array<topology::Node, capacity>, 2>{};
    auto edgeBuffers = std::array<std::array<topology::Edge, capacity>, 2>{};
    auto tailBuffers = std::array<std::array<topology::SequentialTail, 1>, 2>{};
    auto buffer = std::size_t{};
    auto finalNodes = std::array<topology::Node, capacity>{};
    auto finalCount = std::size_t{};
    const auto applyOwner = [&](const topology::NodeRef& eventDomain, bool reverseFinal)
    {
        for (auto& event : events)
        {
            const auto particle = event.node.ref.particle;
            event.node.ref = eventDomain;
            event.node.ref.particle = particle;
        }
        finalCount = 0;
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (storage.active[slot])
            {
                auto& node = finalNodes[finalCount++];
                node = {};
                node.ref = domain;
                node.ref.particle = storage.id[slot];
                node.order = static_cast<std::int64_t>(storage.id[slot]);
                node.position[0] = storage.position[0][slot];
            }
        }
        std::sort(finalNodes.begin(), finalNodes.begin() + static_cast<std::ptrdiff_t>(finalCount),
            [](const topology::Node& left, const topology::Node& right)
            {
                return topology::compare(left.ref, right.ref) < 0;
            });
        if (reverseFinal)
        {
            std::reverse(finalNodes.begin(), finalNodes.begin() + static_cast<std::ptrdiff_t>(finalCount));
        }
        const auto output = buffer ^ 1;
        const auto storageOut = topology::SequentialStorage{nodeBuffers[output].data(), capacity,
            edgeBuffers[output].data(), capacity, tailBuffers[output].data(), 1};
        auto next = topology::SequentialState{};
        const auto result = topology::updateSequential(owner, events.data(), events.size(),
            finalNodes.data(), finalCount, storageOut, next);
        if (result != Result::Ok)
        {
            LIBERAFX_CHECK(next.view.nodeCount == 0 && next.view.edgeCount == 0);
            return result;
        }
        owner = next;
        buffer = output;
        events.clear();
        return result;
    };
    // Every live particle's path query must equal the owner's edges, and the
    // segment-local index, count, distance and identity must follow them.
    const auto synchronize = [&]()
    {
        LIBERAFX_CHECK(applyOwner(domain, false) == Result::Ok);
        LIBERAFX_CHECK(path.capture(storage, capacity) == Result::Ok);
        LIBERAFX_CHECK(owner.view.nodeCount == finalCount);
        auto incomingEdges = std::size_t{};
        for (auto index = std::size_t{}; index < finalCount; ++index)
        {
            const auto particle = finalNodes[index].ref.particle;
            const auto result = queryId(particle);
            LIBERAFX_CHECK(result.found);
            auto incoming = std::uint64_t{};
            auto outgoing = std::uint64_t{};
            for (auto edgeIndex = std::size_t{}; edgeIndex < owner.view.edgeCount; ++edgeIndex)
            {
                const auto& edge = owner.view.edges[edgeIndex];
                if (edge.targetRef.particle == particle)
                {
                    LIBERAFX_CHECK(incoming == 0);
                    incoming = edge.sourceRef.particle;
                }
                if (edge.sourceRef.particle == particle)
                {
                    LIBERAFX_CHECK(outgoing == 0);
                    outgoing = edge.targetRef.particle;
                }
            }
            LIBERAFX_CHECK(result.previousId == static_cast<double>(incoming));
            LIBERAFX_CHECK(result.nextId == static_cast<double>(outgoing));
            if (incoming == 0)
            {
                LIBERAFX_CHECK(result.index == 0.0 && result.distance == 0.0);
                LIBERAFX_CHECK(result.segmentId == static_cast<double>(particle));
            }
            else
            {
                ++incomingEdges;
                const auto previous = queryId(incoming);
                const auto step = std::abs(storage.position[0][slotOf(particle)] -
                    storage.position[0][slotOf(incoming)]);
                LIBERAFX_CHECK(result.index == previous.index + 1.0 && result.count == previous.count);
                LIBERAFX_CHECK(result.segmentId == previous.segmentId && result.length == previous.length);
                LIBERAFX_CHECK(result.distance == previous.distance + step);
            }
            if (outgoing == 0)
            {
                LIBERAFX_CHECK(result.index == result.count - 1.0 && result.distance == result.length);
            }
            const auto normalized = result.count > 1.0 ? result.index / (result.count - 1.0) : 0.0;
            LIBERAFX_CHECK(result.normalized == normalized);
        }
        LIBERAFX_CHECK(incomingEdges == owner.view.edgeCount);
    };

    // One segment 1 -> 5; slot order differs from birth order.
    birth(3, 0);
    birth(0, 1);
    birth(4, 3);
    birth(1, 6);
    birth(2, 10);
    synchronize();
    auto result = queryId(5);
    LIBERAFX_CHECK(result.index == 4.0 && result.count == 5.0 && result.length == 10.0 && result.segmentId == 1.0);

    // Middle death breaks the path; 2 and 4 are never reconnected.
    death(4);
    synchronize();
    result = queryId(2);
    LIBERAFX_CHECK(result.nextId == 0.0 && result.count == 2.0 && result.length == 1.0);
    result = queryId(4);
    LIBERAFX_CHECK(result.previousId == 0.0 && result.index == 0.0 && result.segmentId == 4.0);
    result = queryId(5);
    LIBERAFX_CHECK(result.distance == 4.0 && result.length == 4.0 && result.normalized == 1.0);

    // Tail tombstone: the tail 5 dies, so 6 (reusing its slot) starts a new
    // segment instead of linking to the older survivor 4; 7 then links to 6.
    death(2);
    birth(2, 20);
    birth(4, 21);
    synchronize();
    result = queryId(6);
    LIBERAFX_CHECK(result.previousId == 0.0 && result.nextId == 7.0 && result.segmentId == 6.0);
    result = queryId(4);
    LIBERAFX_CHECK(result.count == 1.0 && result.nextId == 0.0 && result.normalized == 0.0 && result.length == 0.0);

    // Same-step transient 8 is born and dies before 9 reuses its slot; the
    // dead tail 8 makes 9 a segment head.
    birth(5, 30);
    death(5);
    birth(5, 31);
    synchronize();
    result = queryId(9);
    LIBERAFX_CHECK(result.previousId == 0.0 && result.segmentId == 9.0 && result.count == 1.0);
    LIBERAFX_CHECK(queryId(7).nextId == 0.0);

    // Two consecutive deaths in one step, then 10 links to the living tail 9.
    death(0);
    death(3);
    birth(0, 40);
    synchronize();
    result = queryId(10);
    LIBERAFX_CHECK(result.previousId == 9.0 && result.index == 1.0 && result.distance == 9.0 && result.segmentId == 9.0);

    // A particle born after the capture (e.g. evaluated in its birth step) is
    // absent until the next capture, as is the reused slot's previous ID.
    const auto late = birth(3, 50);
    result = path.query(3, late);
    LIBERAFX_CHECK(!result.found && result.index == -1.0 && result.normalized == -1.0 && result.distance == -1.0);
    LIBERAFX_CHECK(result.count == 0.0 && result.length == 0.0 && result.previousId == 0.0 && result.nextId == 0.0);
    LIBERAFX_CHECK(result.segmentId == 0.0);
    LIBERAFX_CHECK(!path.query(3, 1).found && !path.query(capacity, late).found);

    // Owner input validation: invalid scope/generation, a foreign domain,
    // non-ascending snapshot arrays and non-ascending spawn IDs are rejected
    // and leave the previous owner state usable.
    auto invalid = topology::SequentialState{};
    auto badDomain = domain;
    badDomain.scope = 0;
    LIBERAFX_CHECK(topology::resetSequential(badDomain, 1, invalid) == Result::InvalidArgument);
    badDomain = domain;
    badDomain.generation = 0;
    LIBERAFX_CHECK(topology::resetSequential(badDomain, 1, invalid) == Result::InvalidArgument);
    badDomain = domain;
    badDomain.generation = 2;
    LIBERAFX_CHECK(applyOwner(badDomain, false) == Result::InvalidHandle);
    LIBERAFX_CHECK(applyOwner(domain, true) != Result::Ok);
    auto stale = topology::SequentialEvent{};
    stale.node.ref = domain;
    stale.node.ref.particle = owner.lastParticle;
    stale.node.order = static_cast<std::int64_t>(owner.lastParticle);
    auto staleNext = topology::SequentialState{};
    const auto staleStorage = topology::SequentialStorage{nodeBuffers[buffer ^ 1].data(), capacity,
        edgeBuffers[buffer ^ 1].data(), capacity, tailBuffers[buffer ^ 1].data(), 1};
    LIBERAFX_CHECK(topology::updateSequential(owner, &stale, 1, finalNodes.data(), 0, staleStorage, staleNext) ==
        Result::InvalidHandle);
    synchronize();
    LIBERAFX_CHECK(queryId(late).previousId == 10.0 && queryId(late).segmentId == 9.0);

    // Non-finite positions fail the capture and leave every slot off the path.
    const auto savedX = storage.position[0][0];
    storage.position[0][0] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(path.capture(storage, capacity) == Result::NonFinite);
    LIBERAFX_CHECK(!queryId(9).found && !queryId(10).found);
    storage.position[0][0] = 1e308;
    storage.position[0][5] = -1e308;
    LIBERAFX_CHECK(path.capture(storage, capacity) == Result::NonFinite);
    LIBERAFX_CHECK(!queryId(9).found);
    storage.position[0][0] = savedX;
    storage.position[0][5] = 31;

    // Pool reuse restarts spawn IDs and the lineage with a new owner lifetime.
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        storage.active[slot] = 0;
    }
    path.resetLineage();
    LIBERAFX_CHECK(path.lastBorn == 0 && std::all_of(path.predecessor.begin(), path.predecessor.end(),
        [](std::uint64_t value)
        {
            return value == 0;
        }));
    LIBERAFX_CHECK(!path.query(0, 10).found);
    nextId = 1;
    events.clear();
    domain.generation = 2;
    LIBERAFX_CHECK(topology::resetSequential(domain, 1, owner) == Result::Ok);
    birth(2, 0);
    birth(5, 2);
    synchronize();
    result = queryId(2);
    LIBERAFX_CHECK(result.previousId == 1.0 && result.index == 1.0 && result.length == 2.0 && result.segmentId == 1.0);

    // Runtime reads: 0x6C Bool kind 0, 0x6B Float kinds 1-8; others rejected.
    auto system = System{};
    system.particleData = std::move(storage);
    system.pathIndex = std::make_unique<PathIndex>(path);
    system.setCurrent(5);
    auto context = Callback{{}, 0x6C, 0};
    alignas(16) auto inputs = std::array<float, 4>{};
    alignas(16) auto output = std::array<float, 4>{};
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs.data();
    invocation.outputs = output.data();
    invocation.context = &context;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 1.0);
    context.operation = 0x6B;
    const double expected[] = {1.0, 1.0, 2.0, 1.0, 2.0, 2.0, 1.0, 0.0, 1.0};
    for (auto kind = 1; kind <= 8; ++kind)
    {
        inputs[0] = kind;
        output[0] = 9;
        LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == expected[kind]);
    }
    const double rejectedScalarKinds[] = {0.0, 9.0, -1.0, 1.5, std::nan("")};
    for (const auto kind : rejectedScalarKinds)
    {
        inputs[0] = kind;
        output[0] = 9;
        LIBERAFX_CHECK(System::invoke(invocation) == Result::InvalidArgument && output[0] == 0.0);
    }
    context.operation = 0x6C;
    inputs[0] = 1.0;
    output[0] = 9;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::InvalidArgument && output[0] == 0.0);
    system.setCurrent(UINT32_MAX);
    inputs[0] = 0.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::NotReady);
}
// Particle Path Position through a real CpuParticleWorld. Hand-built stage
// programs use the same typed instruction encoding as the other fixtures:
// Spawn sets life = (ID - center)^2 + offset, so lifetimes, a zero-life
// transient and middle deaths follow from real ages and step boundaries.
// Update queries every Path kind and writes it to custom slot = kind.
struct PathProgramBuilder final {
    Bytes bytes;
    explicit PathProgramBuilder(std::uint32_t count)
        : bytes(16 + std::size_t{count} * 256, 0)
    {
        std::memcpy(bytes.data(), "LFXB", 4);
        bytes[4] = 3;
        bytes[6] = 1;
        bytes[8] = static_cast<std::uint8_t>(count);
        bytes[13] = 1;
    }
    auto offset(std::uint32_t index) -> std::size_t
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        bytes[at] = static_cast<std::uint8_t>(index + 1);
        return at;
    }
    void custom(std::uint32_t index, bool signal, std::uint8_t operation, std::uint8_t inputCount)
    {
        const auto at = offset(index);
        const auto type = cpu_particle_detail::typeId(operation);
        bytes[at + 16] = signal ? 41 : 40;
        bytes[at + 17] = signal ? 0 : 1;
        bytes[at + 18] = inputCount;
        bytes[at + 19] = signal ? 1 : 0;
        std::copy(type.begin(), type.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 24));
        runtime_test_fixture::put32(bytes, at + 40, 1);
        for (auto input = 0u; input < 4; ++input)
        {
            runtime_test_fixture::put32(bytes, at + 48 + input * 8, UINT32_MAX);
            runtime_test_fixture::put32(bytes, at + 208 + input * 4, UINT32_MAX);
        }
    }
    void constantInput(std::uint32_t index, std::uint32_t input, double value)
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        std::memcpy(bytes.data() + at + 80 + input * 32, &value, sizeof(value));
    }
    void sourceInput(std::uint32_t index, std::uint32_t input, std::uint32_t source)
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        runtime_test_fixture::put32(bytes, at + 48 + input * 8, source);
        bytes[at + 52 + input * 8] = 1;
    }
    void branch(std::uint32_t index, std::uint32_t target)
    {
        const auto at = std::size_t{16} + std::size_t{index} * 256;
        runtime_test_fixture::put32(bytes, at + 208, target);
    }
    // Builtin scalar opcode: 1 constant, 3 add, 4 subtract, 5 multiply.
    void builtin(std::uint32_t index, std::uint8_t opcode, std::uint32_t left, std::uint32_t right, double value)
    {
        const auto at = offset(index);
        bytes[at + 16] = opcode;
        bytes[at + 17] = 1;
        bytes[at + 18] = left == UINT32_MAX ? 0 : 1;
        bytes[at + 19] = right == UINT32_MAX ? 0 : 1;
        runtime_test_fixture::put32(bytes, at + 24, left);
        runtime_test_fixture::put32(bytes, at + 28, right);
        std::memcpy(bytes.data() + at + 32, &value, sizeof(value));
    }
};
// Input shapes for typing only; System::initialize binds its own callbacks.
auto pathTypingDescriptors() -> std::array<CustomNodeDescriptor, 4>
{
    auto descriptors = std::array<CustomNodeDescriptor, 4>{};
    const auto operations = std::array<std::uint8_t, 4>{0x24, 0x27, 0x6B, 0x6C};
    for (auto index = std::size_t{}; index < descriptors.size(); ++index)
    {
        auto& descriptor = descriptors[index];
        const auto type = cpu_particle_detail::typeId(operations[index]);
        std::copy(type.begin(), type.end(), descriptor.typeId);
        descriptor.abiVersion = 1;
        const auto signal = operations[index] < 0x30;
        descriptor.execution = signal ? CustomExecution::Signal : CustomExecution::Parameter;
        descriptor.branchCount = signal ? 1 : 0;
        descriptor.outputCount = signal ? 0 : 1;
        descriptor.outputTypes[0] = static_cast<std::uint8_t>(signal ? 0 : 1);
        descriptor.inputCount = operations[index] == 0x27 ? 2 : 1;
        for (auto input = 0u; input < descriptor.inputCount; ++input)
        {
            descriptor.inputTypes[input] = 1;
        }
    }
    return descriptors;
}
auto pathSpawnLifeProgram(double center, double offset) -> Bytes
{
    // 0 stage event -> 7 SetLife((ID - center)^2 + offset).
    auto builder = PathProgramBuilder{8};
    builder.custom(0, true, 5, 0);
    builder.branch(0, 7);
    builder.custom(1, false, 0x16, 0);
    builder.builtin(2, 1, UINT32_MAX, UINT32_MAX, center);
    builder.builtin(3, 4, 1, 2, 0);
    builder.builtin(4, 5, 3, 3, 0);
    builder.builtin(5, 1, UINT32_MAX, UINT32_MAX, offset);
    builder.builtin(6, 3, 4, 5, 0);
    builder.custom(7, true, 0x24, 1);
    builder.sourceInput(7, 0, 6);
    const auto descriptors = pathTypingDescriptors();
    return runtime_test_fixture::promoteSimpleProgram(builder.bytes, descriptors.data(), descriptors.size());
}
constexpr auto pathKindCount = std::uint32_t{9};
auto pathQueryProgram() -> Bytes
{
    // 0 stage event -> 10..18 Set Material Scalar(slot k, Path kind k);
    // 1..9 are the queries (0x6C for kind 0, 0x6B for kinds 1..8).
    auto builder = PathProgramBuilder{1 + pathKindCount * 2};
    builder.custom(0, true, 5, 0);
    builder.branch(0, 1 + pathKindCount);
    for (auto kind = 0u; kind < pathKindCount; ++kind)
    {
        const auto query = 1 + kind;
        const auto command = 1 + pathKindCount + kind;
        builder.custom(query, false, kind == 0 ? 0x6C : 0x6B, 1);
        builder.constantInput(query, 0, kind);
        builder.custom(command, true, 0x27, 2);
        builder.constantInput(command, 0, kind);
        builder.sourceInput(command, 1, query);
        if (kind + 1 < pathKindCount)
        {
            builder.branch(command, command + 1);
        }
    }
    const auto descriptors = pathTypingDescriptors();
    return runtime_test_fixture::promoteSimpleProgram(builder.bytes, descriptors.data(), descriptors.size());
}
auto pathWorldPayload(std::uint32_t capacity, std::uint32_t burst, double rate, std::uint32_t customCount,
    const Bytes& spawnProgram, const Bytes& updateProgram) -> Bytes
{
    auto bytes = Bytes{};
    u32(bytes, liberafx::formatVersions::kLbCpuParticlePackage);
    u32(bytes, 1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    u32(bytes, capacity);
    u32(bytes, 1234);
    u32(bytes, 32);
    number(bytes, rate);
    u32(bytes, burst);
    number(bytes, 0.0);
    bytes.resize(bytes.size() + 16, 0);
    u32(bytes, 0);
    u32(bytes, customCount);
    bytes.resize(bytes.size() + 16, 0); // No rate source.
    u32(bytes, 0);
    bytes.push_back(1); // Emission can continue.
    for (const auto* program : {&spawnProgram, &updateProgram})
    {
        const auto entry = bytes.size();
        bytes.resize(entry + 16, 0);
        bytes[entry] = 1; // Stage event is instruction 0 (node ID 1).
        u32(bytes, static_cast<std::uint32_t>(program->size()));
        bytes.insert(bytes.end(), program->begin(), program->end());
        u32(bytes, 0);
    }
    u32(bytes, 0); // No tags.
    bytes.push_back(0); // No Draw Matrix rows.
    u32(bytes, 0xffffffffu); // No Rotation channel (#127).
    u32(bytes, 0xffffffffu); // No Orientation channel (#127).
    u32(bytes, 0); // No Constraint (#469).
    u32(bytes, 0); // No Fields.
    u32(bytes, 0); // No Point Set table.
    u32(bytes, 0); // No Local Fields (#120).
    return bytes;
}
// #389: a custom node in a particle stage gets the owner's time, in a batch and one particle at a time.
void customNodeTimeTests()
{
    using namespace cpu_particle_detail;
    struct Seen { std::vector<double> times, own; };
    auto seen = Seen{};
    auto descriptors = std::array<CustomNodeDescriptor, 5>{};
    const auto known = pathTypingDescriptors();
    std::copy(known.begin(), known.end(), descriptors.begin());
    auto& probe = descriptors[4];
    std::fill(std::begin(probe.typeId), std::end(probe.typeId), std::uint8_t{0x5A});
    probe.abiVersion = 1;
    probe.outputCount = 1;
    probe.outputTypes[0] = 1;
    probe.context = &seen;
    probe.function = [](CustomNodeInvocation& call) noexcept -> Result {
        static_cast<Seen*>(call.context)->times.push_back(call.time);
        static_cast<Seen*>(call.context)->own.push_back(call.evaluationTime);
        call.outputs[0] = 50;
        return Result::Ok;
    };
    // 0 stage event -> 2 SetLife(1 the probe).
    auto builder = PathProgramBuilder{3};
    builder.custom(0, true, 5, 0);
    builder.branch(0, 2);
    builder.custom(1, false, 0x16, 0);
    std::fill_n(builder.bytes.begin() + 16 + 256 + 24, 16, std::uint8_t{0x5A});
    builder.custom(2, true, 0x24, 1);
    builder.sourceInput(2, 0, 1);
    const auto update = runtime_test_fixture::promoteSimpleProgram(builder.bytes, descriptors.data(), descriptors.size());

    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    for (const auto batching : {false, true})
    {
        auto root = Instance{};
        alignas(16) auto work = std::array<double, 128>{};
        LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
        const auto bytes = payload(8, 3, 1);
        auto systems = std::vector<std::unique_ptr<SystemProgram>>{};
        LIBERAFX_CHECK(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        systems[0]->stages[1].bytes = std::make_shared<const std::vector<std::uint8_t>>(update);
        systems[0]->stages[1].entry[0] = 1;
        auto started = std::unique_ptr<System>{};
        LIBERAFX_CHECK(startSystem(std::move(systems[0]), started, batching, &probe, 1) == Result::Ok);
        auto& system = *started;
        LIBERAFX_CHECK(system.stages[1].batched == batching);
        for (const auto time : {0.0, 1.0, 2.0, 3.0})
        {
            seen = {};
            LIBERAFX_CHECK(root.updateAsync(time, inlineJob, nullptr) == Result::Ok);
            LIBERAFX_CHECK(system.tick(root, time, true, false, false, 0, {}) == Result::Ok && !seen.times.empty());
            LIBERAFX_CHECK(std::all_of(seen.times.begin(), seen.times.end(), [&](double value) { return value == time; }));
        }
        // The particles are 0, 1, 2 and 3 seconds old: the node's own clock still is the age.
        LIBERAFX_CHECK(*std::min_element(seen.own.begin(), seen.own.end()) < 3);
    }
}
void pathPositionWorldTests()
{
    using namespace cpu_particle_detail;
    const auto systemId = std::array<std::uint8_t, 16>{1};
    constexpr auto capacity = std::size_t{16};
    const auto queryProgram = pathQueryProgram();
    auto programBytes = emptyProgram();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), program) == Result::Ok);
    auto root = Instance{};
    alignas(16) auto work = std::array<double, 128>{};
    LIBERAFX_CHECK(root.initialize(program, work.data(), work.size()) == Result::Ok);
    LIBERAFX_CHECK(root.updateAsync(0, inlineJob, nullptr) == Result::Ok);

    // A system without Path nodes neither reserves nor captures the path.
    {
        const auto bytes = payload(4, 1, 0);
        auto systems = std::vector<std::unique_ptr<SystemProgram>>{};
        LIBERAFX_CHECK(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        auto system = std::unique_ptr<System>{};
        LIBERAFX_CHECK(startSystem(std::move(systems[0]), system, false) == Result::Ok);
        LIBERAFX_CHECK(!system->usesPath && !system->pathIndex);
    }
    {
        const auto bytes = pathWorldPayload(4, 1, 0, pathKindCount, pathSpawnLifeProgram(6, 0), queryProgram);
        auto systems = std::vector<std::unique_ptr<SystemProgram>>{};
        LIBERAFX_CHECK(parse(bytes.data(), bytes.size(), systems) == Result::Ok);
        auto system = std::unique_ptr<System>{};
        LIBERAFX_CHECK(startSystem(std::move(systems[0]), system, false) == Result::Ok);
        LIBERAFX_CHECK(system->usesPath && system->pathIndex->order.size() == 4);
    }
    // Spawn placement is rejected at load: a spawning particle is never on
    // the start-of-step path, so it could only read absence.
    {
        const auto bytes = pathWorldPayload(4, 1, 0, pathKindCount, queryProgram, queryProgram);
        auto world = std::unique_ptr<CpuParticleWorld>{};
        LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, false) ==
            Result::UnsupportedBinary && !world);
    }

    auto domain = topology::NodeRef{};
    domain.scope = 1;
    std::copy(systemId.begin(), systemId.end(), domain.system);
    auto owner = topology::SequentialState{};
    auto nodeBuffers = std::array<std::array<topology::Node, capacity>, 2>{};
    auto edgeBuffers = std::array<std::array<topology::Edge, capacity>, 2>{};
    auto tailBuffers = std::array<std::array<topology::SequentialTail, 1>, 2>{};
    auto buffer = std::size_t{};
    const auto incomingOf = [&](std::uint64_t particle)
    {
        auto source = std::uint64_t{};
        for (auto index = std::size_t{}; index < owner.view.edgeCount; ++index)
        {
            if (owner.view.edges[index].targetRef.particle == particle)
            {
                LIBERAFX_CHECK(source == 0);
                source = owner.view.edges[index].sourceRef.particle;
            }
        }
        return source;
    };
    const auto outgoingOf = [&](std::uint64_t particle)
    {
        auto target = std::uint64_t{};
        for (auto index = std::size_t{}; index < owner.view.edgeCount; ++index)
        {
            if (owner.view.edges[index].sourceRef.particle == particle)
            {
                LIBERAFX_CHECK(target == 0);
                target = owner.view.edges[index].targetRef.particle;
            }
        }
        return target;
    };
    const auto ownerNode = [&](std::uint64_t particle) -> const topology::Node*
    {
        for (auto index = std::size_t{}; index < owner.view.nodeCount; ++index)
        {
            if (owner.view.nodes[index].ref.particle == particle)
            {
                return owner.view.nodes + index;
            }
        }
        return nullptr;
    };
    const auto gap = [&](std::uint64_t left, std::uint64_t right)
    {
        const auto* first = ownerNode(left);
        const auto* second = ownerNode(right);
        auto sum = 0.0;
        for (auto lane = 0u; lane < 3; ++lane)
        {
            const auto delta = second->position[lane] - first->position[lane];
            sum += delta * delta;
        }
        return std::sqrt(sum);
    };
    // Expected node values derived only from the Sequential owner's state at
    // the previous step boundary (the same instant as the runtime capture).
    const auto expectedFor = [&](std::uint64_t particle)
    {
        auto expected = std::array<double, pathKindCount>{0, -1, 0, -1, -1, 0, 0, 0, 0};
        if (!ownerNode(particle))
        {
            return expected;
        }
        auto head = particle;
        auto index = 0.0;
        while (incomingOf(head) != 0)
        {
            head = incomingOf(head);
            index += 1.0;
        }
        auto count = 1.0;
        auto distance = 0.0;
        auto length = 0.0;
        for (auto current = head; outgoingOf(current) != 0; current = outgoingOf(current))
        {
            length += gap(current, outgoingOf(current));
            count += 1.0;
            if (outgoingOf(current) == particle)
            {
                distance = length;
            }
        }
        expected[0] = 1;
        expected[1] = index;
        expected[2] = count;
        expected[3] = count > 1.0 ? index / (count - 1.0) : 0.0;
        expected[4] = distance;
        expected[5] = length;
        expected[6] = static_cast<double>(incomingOf(particle));
        expected[7] = static_cast<double>(outgoingOf(particle));
        expected[8] = static_cast<double>(head);
        return expected;
    };

    const auto run = [&](double lifeOffset, bool batching, const auto& inspect)
    {
        const auto bytes = pathWorldPayload(static_cast<std::uint32_t>(capacity), 3, 2, pathKindCount,
            pathSpawnLifeProgram(6, lifeOffset), queryProgram);
        auto world = std::unique_ptr<CpuParticleWorld>{};
        LIBERAFX_CHECK(CpuParticleWorld::create(bytes.data(), bytes.size(), nullptr, 0, world, batching) == Result::Ok);
        // The second lifetime after a pool reset restarts IDs in a new
        // generation and must reproduce the first one exactly.
        for (auto generation = std::uint64_t{1}; generation <= 2; ++generation)
        {
            if (generation == 2)
            {
                LIBERAFX_CHECK(world->resetForPoolReuse() == Result::Ok);
            }
            auto lastBorn = std::uint64_t{};
            domain.generation = generation;
            LIBERAFX_CHECK(topology::resetSequential(domain, 1, owner) == Result::Ok);
            for (auto step = 0u; step < 7; ++step)
            {
                LIBERAFX_CHECK(world->advance(root, step, true, {}) == Result::Ok);
                auto snapshots = std::vector<CpuParticleSnapshot>(capacity);
                auto written = std::size_t{};
                LIBERAFX_CHECK(world->read(systemId.data(), 0, snapshots.data(), nullptr, snapshots.size(), written) ==
                    Result::Ok && written == world->activeCount());
                auto slots = std::array<std::uint32_t, pathKindCount>{};
                for (auto kind = 0u; kind < pathKindCount; ++kind)
                {
                    slots[kind] = kind;
                }
                auto values = std::vector<float>(capacity * pathKindCount);
                auto valueCount = std::size_t{};
                LIBERAFX_CHECK(world->readMaterialCustom(systemId.data(), 0, slots.data(), slots.size(), values.data(),
                    capacity, valueCount) == Result::Ok && valueCount == written);
                auto newborns = std::size_t{};
                for (auto index = std::size_t{}; index < written; ++index)
                {
                    const auto expected = expectedFor(snapshots[index].id);
                    newborns += expected[0] == 0 ? 1 : 0;
                    for (auto kind = 0u; kind < pathKindCount; ++kind)
                    {
                        LIBERAFX_CHECK(values[index * pathKindCount + kind] == static_cast<float>(expected[kind]));
                    }
                }
                LIBERAFX_CHECK(newborns == (step == 0 ? 3u : 2u) - (lifeOffset == 0 && step == 2 ? 1u : 0u));
                const auto lookup = [&](std::uint64_t particle) -> const float*
                {
                    for (auto index = std::size_t{}; index < written; ++index)
                    {
                        if (snapshots[index].id == particle)
                        {
                            return values.data() + index * pathKindCount;
                        }
                    }
                    return nullptr;
                };
                inspect(step, lookup);

                // Commit this step to the owner at the same boundary.
                // The step kills particles first, then spawns in id order; a
                // zero-life particle is born and dies without being seen.
                auto finalNodes = std::vector<topology::Node>(written);
                for (auto index = std::size_t{}; index < written; ++index)
                {
                    auto& node = finalNodes[index];
                    node.ref = domain;
                    node.ref.particle = snapshots[index].id;
                    node.order = static_cast<std::int64_t>(snapshots[index].id);
                    std::copy_n(snapshots[index].position, 3, node.position);
                }
                std::sort(finalNodes.begin(), finalNodes.end(), [](const auto& left, const auto& right)
                {
                    return topology::compare(left.ref, right.ref) < 0;
                });
                const auto finalNode = [&](std::uint64_t particle)
                {
                    return std::find_if(finalNodes.begin(), finalNodes.end(),
                        [&](const auto& node) { return node.ref.particle == particle; });
                };
                auto events = std::vector<topology::SequentialEvent>{};
                for (auto index = std::size_t{}; index < owner.view.nodeCount; ++index)
                {
                    const auto& node = owner.view.nodes[index];
                    if (finalNode(node.ref.particle) == finalNodes.end())
                    {
                        events.push_back({topology::SequentialEventKind::Death, node});
                    }
                }
                const auto births = step == 0 ? 3u : 2u;
                for (auto birth = 0u; birth < births; ++birth)
                {
                    auto node = topology::Node{};
                    node.ref = domain;
                    node.ref.particle = ++lastBorn;
                    node.order = static_cast<std::int64_t>(lastBorn);
                    const auto live = finalNode(lastBorn);
                    if (live != finalNodes.end()) node = *live;
                    events.push_back({topology::SequentialEventKind::Spawn, node});
                    if (live == finalNodes.end()) events.push_back({topology::SequentialEventKind::Death, node});
                }
                const auto output = buffer ^ 1;
                const auto storage = topology::SequentialStorage{nodeBuffers[output].data(), capacity,
                    edgeBuffers[output].data(), capacity, tailBuffers[output].data(), 1};
                auto next = topology::SequentialState{};
                LIBERAFX_CHECK(topology::updateSequential(owner, events.data(), events.size(), finalNodes.data(),
                    finalNodes.size(), storage, next) == Result::Ok);
                owner = next;
                buffer = output;
            }
        }
    };
    const auto expectValues = [](const float* values, double index, double count, double previous, double next,
        double segment)
    {
        LIBERAFX_CHECK(values && values[0] == 1.0f && values[1] == static_cast<float>(index));
        LIBERAFX_CHECK(values[2] == static_cast<float>(count) && values[6] == static_cast<float>(previous));
        LIBERAFX_CHECK(values[7] == static_cast<float>(next) && values[8] == static_cast<float>(segment));
    };
    const auto expectAbsent = [](const float* values)
    {
        LIBERAFX_CHECK(values && values[0] == 0.0f && values[1] == -1.0f && values[2] == 0.0f && values[3] == -1.0f);
        LIBERAFX_CHECK(values[4] == -1.0f && values[5] == 0.0f && values[6] == 0.0f && values[7] == 0.0f &&
            values[8] == 0.0f);
    };
    for (const auto batching : {false, true})
    {
        // Lives 25,16,9,4,1,0,1,4,... Two births per step after a burst of 3.
        // Step 2: tail 5 dies, then 6 (zero life) and 7 are born, all in slot 4.
        // Step 3: 7's predecessor 6 died at birth, so 7 starts a new segment.
        // Step 4: 8's predecessor 7 died (tail tombstone); 4 stays the tail.
        run(0.0, batching, [&](std::uint32_t step, const auto& lookup)
        {
            if (step == 2)
            {
                expectValues(lookup(4), 3, 5, 3, 5, 1);
                LIBERAFX_CHECK(!lookup(5) && !lookup(6));
                expectAbsent(lookup(7));
            }
            if (step == 4)
            {
                expectValues(lookup(4), 3, 4, 3, 0, 1);
                expectValues(lookup(8), 0, 2, 0, 9, 8);
                expectValues(lookup(9), 1, 2, 8, 0, 8);
                expectAbsent(lookup(10));
            }
        });
        // Lives 26,17,10,5,2,1,2,5,... Step 3: middle particles 5 and 6 die
        // between live 4 and 7. Step 4: 4 is never reconnected to 7.
        run(1.0, batching, [&](std::uint32_t step, const auto& lookup)
        {
            if (step == 3)
            {
                expectValues(lookup(4), 3, 7, 3, 5, 1);
                expectValues(lookup(7), 6, 7, 6, 0, 1);
                LIBERAFX_CHECK(!lookup(5) && !lookup(6));
            }
            if (step == 4)
            {
                expectValues(lookup(4), 3, 4, 3, 0, 1);
                LIBERAFX_CHECK(!lookup(7));
                expectValues(lookup(8), 1, 3, 7, 9, 7);
                expectValues(lookup(9), 2, 3, 8, 0, 7);
            }
            if (step == 5)
            {
                expectValues(lookup(8), 0, 4, 0, 9, 8);
                expectValues(lookup(11), 3, 4, 10, 0, 8);
            }
        });
    }
}
void readByIdOperationTests()
{
    using namespace cpu_particle_detail;
    constexpr auto capacity = std::size_t{3};
    auto system = System{};
    system.particleData.initialize(capacity);
    for (auto slot = 0u; slot < capacity; ++slot)
    {
        system.particleData.reset(slot, 10 + slot);
    }
    system.particleData.active[0] = 1;
    system.particleData.active[1] = 1;
    system.particleData.active[2] = 0;
    system.particleData.position[0][1] = 1.0;
    system.particleData.position[1][1] = 0.5;
    system.particleData.position[2][1] = 0.25;
    system.particleData.life[1] = 1.5;
    system.readSnapshot = std::make_unique<ParticleSnapshot>();
    system.readSnapshot->capture(system.particleData, capacity);
    system.neighborIndex = std::make_unique<NeighborIndex>();
    system.neighborIndex->reserve(capacity);
    LIBERAFX_CHECK(system.neighborIndex->capture(system.particleData, capacity) == Result::Ok);
    system.setCurrent(0);
    auto context = Callback{{}, 0x67, 0};
    alignas(16) auto inputs = std::array<float, 16>{};
    alignas(16) auto output = std::array<float, 4>{};
    auto invocation = CustomNodeInvocation{};
    invocation.inputs = inputs.data();
    invocation.outputs = output.data();
    invocation.context = &context;

    // Nearby Nearest ID (kind 2) finds particle 11; inactive 12 is ignored.
    inputs[0] = 2.0;
    inputs[4] = 256.0;
    inputs[8] = 2.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 11.0);
    const auto nearestId = output[0];

    // 0x6A: typed Bool Found.
    context.operation = 0x6A;
    inputs = {};
    inputs[0] = nearestId;
    inputs[1] = 6.0;
    inputs[2] = 3.0;
    output = {9, 9, 9, 9};
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 1.0);
    const double absentIds[] = {12.0, 99.0, 0.0, -1.0, std::nan("")};
    for (const auto id : absentIds)
    {
        inputs[0] = id;
        output[0] = 9;
        LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 0.0);
    }
    inputs[0] = nearestId;
    const double rejectedAttributes[] = {1.0, 5.0, 7.0, std::nan("")};
    for (const auto attr : rejectedAttributes)
    {
        inputs[4] = attr;
        output[0] = 9;
        LIBERAFX_CHECK(System::invoke(invocation) == Result::InvalidArgument && output[0] == 0.0);
    }

    // 0x1A..0x1D: attr/slot come from inputs[4]/inputs[8], not lanes 1/2.
    inputs = {};
    inputs[0] = nearestId;
    inputs[1] = 6.0;
    inputs[2] = 3.0;
    context.operation = 0x1A;
    inputs[4] = 0.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 1.0);
    inputs[4] = 5.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 1.5);
    inputs[4] = 7.0;
    inputs[8] = 0.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 0.0);
    context.operation = 0x1C;
    inputs[4] = 1.0;
    inputs[8] = 0.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok);
    LIBERAFX_CHECK(output[0] == 1.0 && output[1] == 0.5 && output[2] == 0.25);
    inputs[0] = 12.0;
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok);
    LIBERAFX_CHECK(output[0] == 0.0 && output[1] == 0.0 && output[2] == 0.0);
    inputs[0] = nearestId;
    inputs[8] = std::nan("");
    LIBERAFX_CHECK(System::invoke(invocation) == Result::Ok && output[0] == 0.0);
}
void neighborIndexTests()
{
    using cpu_particle_detail::NeighborIndex;
    using cpu_particle_detail::NeighborResult;
    using cpu_particle_detail::ParticleStorage;
    constexpr auto capacity = std::size_t{64};
    auto storage = ParticleStorage{};
    storage.initialize(capacity);
    auto seed = std::uint64_t{12345};
    auto next = [&seed]()
    {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(seed >> 11) / 9007199254740992.0;
    };
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        storage.active[slot] = slot % 5 != 3 ? 1 : 0;
        storage.id[slot] = 1000 - slot;
        for (auto axis = 0u; axis < 3; ++axis)
        {
            storage.position[axis][slot] = next() * 8.0 - 4.0;
        }
    }
    auto index = NeighborIndex{};
    index.reserve(capacity);
    LIBERAFX_CHECK(index.capture(storage, capacity) == Result::Ok);
    const double radii[] = {0.25, 0.75, 1.0, 1.5, 3.0, 6.0};
    for (const auto radius : radii)
    {
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (!storage.active[slot])
            {
                continue;
            }
            const double position[3] = {storage.position[0][slot], storage.position[1][slot], storage.position[2][slot]};
            auto expectedCount = 0.0;
            auto expectedBest = radius;
            auto expectedId = std::uint64_t{};
            double sum[3] = {};
            for (auto other = std::size_t{}; other < capacity; ++other)
            {
                if (!storage.active[other] || storage.id[other] == storage.id[slot])
                {
                    continue;
                }
                const auto dx = storage.position[0][other] - position[0];
                const auto dy = storage.position[1][other] - position[1];
                const auto dz = storage.position[2][other] - position[2];
                const auto squared = dx * dx + dy * dy + dz * dz;
                if (!(squared < radius * radius))
                {
                    continue;
                }
                const auto distance = std::sqrt(squared);
                if (expectedCount == 0 || distance < expectedBest ||
                    (distance == expectedBest && storage.id[other] < expectedId))
                {
                    expectedBest = distance;
                    expectedId = storage.id[other];
                }
                ++expectedCount;
                sum[0] += storage.position[0][other];
                sum[1] += storage.position[1][other];
                sum[2] += storage.position[2][other];
            }
            auto result = NeighborResult{};
            LIBERAFX_CHECK(index.query(position, radius, 65536, storage.id[slot], result) == Result::Ok);
            LIBERAFX_CHECK(result.complete && result.count == expectedCount && result.found == (expectedCount != 0));
            LIBERAFX_CHECK(result.nearestDistance == expectedBest && result.nearestId == static_cast<double>(expectedId));
            for (auto axis = 0u; axis < 3; ++axis)
            {
                const auto center = expectedCount != 0 ? sum[axis] / expectedCount : position[axis];
                LIBERAFX_CHECK(std::abs(result.center[axis] - center) <= 1e-12);
            }
        }
    }
    // Six radii exceed the four lazily built levels; reused levels stay exact.
    LIBERAFX_CHECK(index.levelCount == NeighborIndex::maximumLevels);

    // Strict boundary, self exclusion, ID tie-break and empty fallbacks.
    auto small = ParticleStorage{};
    small.initialize(4);
    const double xs[] = {0.0, 1.0, -1.0, 0.5};
    const std::uint64_t smallIds[] = {7, 9, 8, 3};
    for (auto slot = 0u; slot < 4; ++slot)
    {
        small.active[slot] = slot < 3 ? 1 : 0;
        small.id[slot] = smallIds[slot];
        small.position[0][slot] = xs[slot];
    }
    auto exact = NeighborIndex{};
    exact.reserve(4);
    LIBERAFX_CHECK(exact.capture(small, 4) == Result::Ok);
    const double origin[3] = {0, 0, 0};
    auto result = NeighborResult{};
    LIBERAFX_CHECK(exact.query(origin, 1.0, 256, 7, result) == Result::Ok);
    LIBERAFX_CHECK(result.count == 0 && !result.found && result.nearestId == 0 && result.nearestDistance == 1.0);
    LIBERAFX_CHECK(result.center[0] == 0 && result.complete);
    LIBERAFX_CHECK(exact.query(origin, 1.5, 256, 7, result) == Result::Ok);
    LIBERAFX_CHECK(result.count == 2 && result.nearestId == 8 && result.nearestDistance == 1.0 && result.center[0] == 0);
    LIBERAFX_CHECK(exact.query(origin, 1.5, 256, 99, result) == Result::Ok);
    LIBERAFX_CHECK(result.count == 3 && result.nearestId == 7 && result.nearestDistance == 0);
    // Exhausting the search limit is reported, not hidden.
    LIBERAFX_CHECK(exact.query(origin, 1.5, 1, 7, result) == Result::Ok);
    LIBERAFX_CHECK(!result.complete && result.count == 0);
    // Invalid inputs fail visibly.
    const double invalid[3] = {std::numeric_limits<double>::quiet_NaN(), 0, 0};
    LIBERAFX_CHECK(exact.query(origin, 0.0, 256, 7, result) == Result::InvalidArgument);
    LIBERAFX_CHECK(exact.query(origin, -1.0, 256, 7, result) == Result::InvalidArgument);
    LIBERAFX_CHECK(exact.query(origin, std::numeric_limits<double>::infinity(), 256, 7, result) == Result::InvalidArgument);
    LIBERAFX_CHECK(exact.query(origin, 1.0, 0, 7, result) == Result::InvalidArgument);
    LIBERAFX_CHECK(exact.query(origin, 1.0, 1.5, 7, result) == Result::InvalidArgument);
    LIBERAFX_CHECK(exact.query(origin, 1.0, 65537, 7, result) == Result::InvalidArgument);
    LIBERAFX_CHECK(exact.query(invalid, 1.0, 256, 7, result) == Result::NonFinite);
    // A new capture invalidates the cached result.
    LIBERAFX_CHECK(exact.query(origin, 1.5, 256, 7, result) == Result::Ok && result.count == 2);
    small.active[1] = 0;
    LIBERAFX_CHECK(exact.capture(small, 4) == Result::Ok);
    LIBERAFX_CHECK(exact.query(origin, 1.5, 256, 7, result) == Result::Ok && result.count == 1 && result.nearestId == 8);
    small.position[1][2] = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(exact.capture(small, 4) == Result::NonFinite && exact.count == 0);
}}
auto main(int argc, char** argv) -> int
{
    liberafx::cpu_particle_tests::poolTests();
    liberafx::cpu_particle_tests::constraintWithoutSetsTest();
    liberafx::cpu_particle_tests::smallStorageTests();
    liberafx::cpu_particle_tests::sharedWorkTests();
    liberafx::cpu_particle_tests::stepWidthTests();
    liberafx::cpu_particle_tests::batchFallbackAndDeathTests();
    liberafx::cpu_particle_tests::mixedDeathTests();
    liberafx::cpu_particle_tests::slotReuseAndPoolTests();
    liberafx::cpu_particle_tests::scopedNodeTests();
    liberafx::cpu_particle_tests::neighborIndexTests();
    liberafx::cpu_particle_tests::readByIdOperationTests();
    liberafx::cpu_particle_tests::pathPositionTests();
    liberafx::cpu_particle_tests::customNodeTimeTests();
    liberafx::cpu_particle_tests::pathPositionWorldTests();
    if (argc == 2)
    {
        liberafx::cpu_particle_tests::compiledFixture(argv[1]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material-z") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2], 2);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material-high") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2], 0, true);
    }
    if (argc == 3 && std::strcmp(argv[1], "--material-dynamic") == 0)
    {
        liberafx::cpu_particle_tests::materialFixture(argv[2], 0, false, true);
    }
    return 0;
}
