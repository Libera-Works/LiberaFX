#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "../Vm/ProgramFixture.h"
#include "../Vm/CustomInvocationFixture.h"
#include "../Vm/CustomNodeProgramFixture.h"
#include "../../Source/Math/QuaternionRandom/LbQuaternionRandomNodes.h"
#include "../../Source/Math/LbQuaternionMath.h"
#include "../../Source/Math/LbRandomMath.h"
#include "../TestCheck.h"
#include <cmath>
#include <utility>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace liberafx::quaternion_random_tests
{
using Inputs = std::array<double, 20>;
using Outputs = std::array<double, 4>;

// #144: custom node outputs are binary32, so results match to float precision.
auto close(double a, double b, double tolerance = 2e-6) noexcept -> bool
{
    return std::abs(a - b) <= tolerance;
}

auto descriptor(unsigned id) -> const CustomNodeDescriptor&
{
    for (const auto& entry : quaternion_random_node_detail::quaternionRandomNodeDescriptors())
    {
        if (entry.typeId[15] == id)
        {
            return entry;
        }
    }
    std::abort();
}

auto evaluate(unsigned id, const Inputs& inputs, Outputs& outputs) -> Result
{
    const auto& entry = descriptor(id);
    return runtime_test_fixture::invokeCustom(entry, inputs, outputs);
}

void checkVector(const math::LbVector& actual, const math::LbVector& expected, double tolerance = 2e-12)
{
    for (auto lane = 0u; lane < 3; ++lane)
    {
        if (!close(actual[lane], expected[lane], tolerance))
        {
            std::fprintf(stderr, "lane %u: actual=%.17g expected=%.17g tolerance=%.17g\n",
                lane, actual[lane], expected[lane], tolerance);
        }
        LIBERAFX_CHECK(close(actual[lane], expected[lane], tolerance));
    }
}

void runQuaternionTests()
{
    auto inputs = Inputs{};
    auto outputs = Outputs{};
    LIBERAFX_CHECK(evaluate(1, inputs, outputs) == Result::Ok && outputs == Outputs({0, 0, 0, 1}));
    inputs[0] = 1; inputs[4] = 2; inputs[8] = 3; inputs[12] = 4;
    LIBERAFX_CHECK(evaluate(2, inputs, outputs) == Result::Ok && outputs == Outputs({1, 2, 3, 4}));
    inputs = {1, 2, 3, 4};
    LIBERAFX_CHECK(evaluate(4, inputs, outputs) == Result::Ok && outputs == Outputs({-1, -2, -3, 4}));
    LIBERAFX_CHECK(evaluate(5, inputs, outputs) == Result::Ok);
    auto product = math::multiplyQuaternion({1, 2, 3, 4}, outputs);
    LIBERAFX_CHECK(close(product[0], 0) && close(product[1], 0) && close(product[2], 0) && close(product[3], 1));
    inputs = {};
    for (auto id : {3u, 5u, 8u, 10u, 11u})
    {
        // #581: a quaternion of 0 is no rotation, as on the GPU.
        outputs.fill(123);
        LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::ValueReplaced);
        for (auto lane = 0u; lane < descriptor(id).outputTypes[0]; ++lane)
        {
            LIBERAFX_CHECK(outputs[lane] == (lane == 3 ? 1 : 0));
        }
    }
    // An axis of 0 is no rotation, as on the GPU: an effect in a running game does not stop for it (#562).
    inputs[4] = 90;
    LIBERAFX_CHECK(evaluate(9, inputs, outputs) == Result::Ok && outputs == Outputs({0, 0, 0, 1}));
    inputs = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), 0, 0}; // Inputs are binary32.
    LIBERAFX_CHECK(evaluate(3, inputs, outputs) == Result::Ok && close(outputs[0], std::sqrt(0.5)));
    inputs = {std::numeric_limits<float>::denorm_min(), 0, 0, 0};
    LIBERAFX_CHECK(evaluate(3, inputs, outputs) == Result::Ok && outputs[0] == 1);
    LIBERAFX_CHECK(evaluate(5, inputs, outputs) == Result::Ok && !std::isfinite(outputs[0])); // the VM makes 0 of it
    inputs = {std::numeric_limits<double>::infinity(), 0, 0, 1};
    LIBERAFX_CHECK(evaluate(3, inputs, outputs) == Result::ValueReplaced && outputs == Outputs({0, 0, 0, 1}));

    // Exact convention checks against the existing matrix implementation, including gimbal lock.
    const auto angles = std::array<math::LbVector, 9>{{
        {0, 0, 90}, {90, 0, 0}, {0, 90, 0}, {20, -35, 70}, {-120, 45, 170},
        {12, 90, 33}, {-50, -90, 120}, {0, 89.99999, 180}, {360, -720, 1080}}};
    for (const auto& degrees : angles)
    {
        auto quaternion = math::quaternionFromEuler(degrees);
        auto matrix = math::makeTransform({}, degrees, {1, 1, 1});
        for (auto column = 0u; column < 3; ++column)
        {
            auto vector = math::LbVector{};
            vector[column] = 1;
            auto rotated = math::LbVector{};
            LIBERAFX_CHECK(math::rotateByQuaternion(quaternion, vector, rotated));
            checkVector(rotated, {matrix[column], matrix[4 + column], matrix[8 + column]});
        }
        auto restored = math::LbVector{};
        LIBERAFX_CHECK(math::quaternionToEuler(quaternion, restored));
        auto roundtrip = math::makeTransform({}, restored, {1, 1, 1});
        for (auto lane = 0u; lane < 16; ++lane)
        {
            // So close to straight up, only roll and yaw together are known (the limit in Core/Shared/Vm/Rotations.lsl).
            LIBERAFX_CHECK(close(matrix[lane], roundtrip[lane], degrees[1] == 89.99999 ? 2e-7 : 2e-8));
        }
    }
    auto rotated = math::LbVector{};
    LIBERAFX_CHECK(math::rotateByQuaternion(math::quaternionFromEuler({90, 0, 0}), {0, 1, 0}, rotated));
    checkVector(rotated, {0, 0, -1});
    LIBERAFX_CHECK(math::rotateByQuaternion(math::quaternionFromEuler({0, 90, 0}), {1, 0, 0}, rotated));
    checkVector(rotated, {0, 0, 1});
    auto axis = math::LbQuaternion{};
    LIBERAFX_CHECK(math::quaternionFromAxisAngle({0, 0, 7}, 90, axis));
    LIBERAFX_CHECK(math::rotateByQuaternion(axis, {1, 0, 0}, rotated));
    checkVector(rotated, {0, 1, 0});

    auto a = math::quaternionFromEuler({23, 45, -10});
    auto b = math::quaternionFromEuler({-70, 5, 120});
    auto once = math::LbVector{}, twice = math::LbVector{}, combined = math::LbVector{};
    LIBERAFX_CHECK(math::rotateByQuaternion(b, {1, 2, 3}, once));
    LIBERAFX_CHECK(math::rotateByQuaternion(a, once, twice));
    LIBERAFX_CHECK(math::rotateByQuaternion(math::multiplyQuaternion(a, b), {1, 2, 3}, combined));
    checkVector(combined, twice);
    auto antipode = a;
    for (auto& component : antipode)
    {
        component = -component;
    }
    for (auto t : {0.0, 0.1, 0.5, 0.9, 1.0})
    {
        auto interpolated = math::LbQuaternion{};
        LIBERAFX_CHECK(math::slerpQuaternion(a, antipode, t, interpolated));
        LIBERAFX_CHECK(math::rotateByQuaternion(interpolated, {1, 2, 3}, once));
        LIBERAFX_CHECK(math::rotateByQuaternion(a, {1, 2, 3}, twice));
        checkVector(once, twice);
    }
    auto halfway = math::LbQuaternion{};
    LIBERAFX_CHECK(math::slerpQuaternion({0, 0, 0, 1}, math::quaternionFromEuler({0, 0, 270}), 0.5, halfway));
    LIBERAFX_CHECK(math::rotateByQuaternion(halfway, {1, 0, 0}, rotated));
    checkVector(rotated, {std::sqrt(0.5), -std::sqrt(0.5), 0});
    auto near = math::quaternionFromEuler({0, 0, 0.000001});
    LIBERAFX_CHECK(math::slerpQuaternion({0, 0, 0, 1}, near, 0.5, halfway));
    LIBERAFX_CHECK(close(halfway[3], 1));
    LIBERAFX_CHECK(math::slerpQuaternion(a, b, -5, halfway));
    LIBERAFX_CHECK(math::rotateByQuaternion(halfway, {1, 2, 3}, once));
    LIBERAFX_CHECK(math::rotateByQuaternion(a, {1, 2, 3}, twice));
    checkVector(once, twice);
}

void runRandomTests()
{
    auto inputs = Inputs{};
    inputs[0] = 12345; inputs[4] = 17; inputs[8] = -7; inputs[12] = 11;
    auto outputs = Outputs{};
    LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::Ok);
    auto first = outputs[0];
    LIBERAFX_CHECK(close(first, -7 * (1 - math::randomUnit(12345, 17)) + 11 * math::randomUnit(12345, 17)));
    inputs[4] = 999;
    LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::Ok && outputs[0] != first);
    inputs[4] = 17;
    LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::Ok && outputs[0] == first);
    inputs[8] = 11; inputs[12] = -7;
    LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::Ok && outputs[0] == first);
    // #213 Node Seed (last input): another Node Seed, another sequence, drawn from stream nodeSeed × 65536 (the GPU's
    // random(seed, sample, nodeSeed * 65536u)); the same Node Seed repeats; outside 0..65535 or fractional is refused.
    inputs[16] = 3;
    LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::Ok && outputs[0] != first);
    auto seeded = outputs[0];
    LIBERAFX_CHECK(close(seeded, -7 * (1 - math::randomUnit(12345, 17, 3u << 16)) + 11 * math::randomUnit(12345, 17, 3u << 16)));
    LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::Ok && outputs[0] == seeded);
    for (auto bad : {65536.0, 0.5, -1.0})
    {
        inputs[16] = bad;
        LIBERAFX_CHECK(evaluate(0x21, inputs, outputs) == Result::InvalidArgument);
    }
    inputs[16] = 0;
    {
        auto sphere = Inputs{};
        sphere[0] = 42; sphere[4] = 5; sphere[8] = 9;
        LIBERAFX_CHECK(evaluate(0x25, sphere, outputs) == Result::Ok);
        auto point = math::randomSpherePoint(42, 5, 9u << 16);
        LIBERAFX_CHECK(close(outputs[0], point[0]) && close(outputs[1], point[1]) && close(outputs[2], point[2]));
        LIBERAFX_CHECK(math::randomSphereDirection(42, 5, 0)[0] == math::randomSphereDirection(42, 5)[0]);
    }
    for (auto id : {0x21u, 0x22u, 0x23u, 0x24u, 0x25u})
    {
        // #581: the nearest whole number that there is.
        const auto nearest = [&](unsigned input, double wrong, double right) {
            auto expected = Outputs{};
            const auto before = std::exchange(inputs[input], right);
            LIBERAFX_CHECK(evaluate(id, inputs, expected) == Result::Ok);
            inputs[input] = wrong;
            outputs = {};
            LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::ValueReplaced && outputs == expected);
            inputs[input] = before;
        };
        nearest(0, 0.5, 0);
        nearest(0, -1, 0);
        nearest(4, 17.5, 17);
        nearest(4, -1, 0);
        inputs[4] = 4294967296.0;
        LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::ValueReplaced);
        inputs[4] = 17;
    }
    // #144: node inputs and outputs are binary32, so the node sees integers up to 2^24 exactly;
    // the full int32 range is covered by math::randomInteger below.
    inputs[8] = -16777216.0; inputs[12] = 16777216.0;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::Ok);
    LIBERAFX_CHECK(outputs[0] == static_cast<double>(static_cast<float>(math::randomInteger(12345, 17, -16777216, 16777216))));
    inputs[8] = 0.5; inputs[12] = 0;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::ValueReplaced && outputs[0] == 0);
    inputs[8] = 2147483648.0; inputs[12] = 2147483648.0;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::ValueReplaced && outputs[0] == 2147483648.0);
    inputs[8] = -9; inputs[12] = -9;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::Ok && outputs[0] == -9);
    inputs[8] = 10; inputs[12] = -10;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::Ok && outputs[0] >= -10 && outputs[0] <= 10);
    auto exercisedRejection = false;
    for (auto index = 0u; index < 256; ++index)
    {
        // More than half the uint32 domain: almost half of initial words need rejection.
        constexpr auto count = std::uint64_t{2147483649};
        constexpr auto threshold = std::uint64_t{2147483647};
        auto stream = 0u;
        auto word = math::randomWord(42, index, stream);
        while (word < threshold)
        {
            exercisedRejection = true;
            word = math::randomWord(42, index, ++stream);
        }
        auto expected = std::int64_t{-2147483648LL} + static_cast<std::int64_t>(word % count);
        LIBERAFX_CHECK(math::randomInteger(42, index, std::numeric_limits<std::int32_t>::min(), 0) == expected);
    }
    LIBERAFX_CHECK(exercisedRejection);
    // #213 shared rule (docs/design/shared-random.md): the same known answers are checked over the C ABI
    // (Converter/Gpu.Tests/GpuRandomTests.cs) and, through GPU runs, by the engines.
    LIBERAFX_CHECK(math::randomWord(0, 0, 0) == 0xa53296b4u && math::randomWord(1, 1000, 0) == 0x8958ec7fu &&
           math::randomWord(12345, 17, 2) == 0x788ba90bu && math::randomWord(0xdeadbeefu, 0xffffff01u, 1) == 0xceb3f855u);
    LIBERAFX_CHECK(math::randomUnit(1, 1000) == 9001196.0 / 16777216.0 &&
           static_cast<double>(static_cast<float>(math::randomUnit(12345, 17, 2))) == math::randomUnit(12345, 17, 2));
    LIBERAFX_CHECK(math::particleSeed(1, 1) == 16331616u && math::particleSeed(1, 2) == 14371907u &&
           math::particleSeed(7, 1) == 11057181u && math::particleSeed(1, (std::uint64_t{1} << 32) + 5) == 1552995u);
    // #213 instance seeds: the authored Seed mixed with the instance seed; spawn seeds fold to 32 bits.
    LIBERAFX_CHECK(math::instanceSystemSeed(1, 0) == 0x220d7d31u && math::instanceSystemSeed(1, 1) == 0x6098b74cu &&
           math::instanceSystemSeed(1, 0x12345678u) == 0x9c54a457u && math::instanceSystemSeed(7, 0) == 0x6fea3e40u &&
           math::particleSeed(math::instanceSystemSeed(1, 0), 1) == 10894262u &&
           math::instanceSeedOf(0x0000000100000002ull) == 3u);
    // #416 seeds from names, plays and domains. These numbers are published: they never change.
    LIBERAFX_CHECK(math::kLbInitialGameSeed == 0xe461574du && math::kLbPlaySeedStream == 0x69b015fbu &&
           math::kLbSpawnDomain == 0x1cefa01au && math::kLbTrulyRandomDomain == 0x2ed6f3d6u &&
           math::kLbNodeDomain == 0x977d0c86u);
    auto game = math::GameSeed{};
    LIBERAFX_CHECK(game.next() == 0x916461b9u && game.next() == 0x10fe73acu && game.counter == 2);
    game.start(5);
    LIBERAFX_CHECK(game.next() == 0xe6b4526eu && game.next() == 0xb8b7745au && game.next() == 0xa7c8ec6fu);
    // Truly random plays do not move the shared source, and repeat with the game seed when that is asked for.
    game.trulyRandomStart = 9;
    LIBERAFX_CHECK(math::kLbTrulyRandomStream == 0x1592058eu && game.nextTrulyRandom(false) == 0xbddbed7bu &&
           game.nextTrulyRandom(true) == 0x1912aa83u && game.counter == 3);
    // A state read in the middle goes on with the same seeds.
    auto resumed = math::GameSeed{5, 1};
    LIBERAFX_CHECK(resumed.next() == 0xb8b7745au);
    LIBERAFX_CHECK(math::domainSeed(0, math::kLbSpawnDomain) == 0 && math::domainSeed(5, math::kLbSpawnDomain) == 0xfe3df490u);
    LIBERAFX_CHECK(math::spawnedInstanceSeed(0x0000000100000002ull, 0) == 3u &&
           math::spawnedInstanceSeed(0x0000000100000002ull, 5) == 0xfe3df493u);
    // What a part of an effect receives (#416): its instance's seed, 0, or one made from a number drawn for the play. Another truly random
    // number does not change what comes from the shared one, and the other way round; nor does the instance's own seed.
    using math::SystemSeedSource;
    constexpr auto drawn = math::DrawnSeeds{9, 7};
    LIBERAFX_CHECK(math::receivedSeed(SystemSeedSource::Effect, 5, drawn) == 5 && math::receivedSeed(SystemSeedSource::Fixed, 5, drawn) == 0 &&
           math::receivedSeed(SystemSeedSource::TrulyRandom, 5, drawn) == 0xaa3f0102u &&
           math::receivedSeed(SystemSeedSource::TrulyRandom, 5, {9, 6}) == 0xaa3f0102u &&
           math::receivedSeed(SystemSeedSource::TrulyRandom, 6, drawn) != math::receivedSeed(SystemSeedSource::TrulyRandom, 5, drawn) &&
           math::receivedSeed(SystemSeedSource::TrulyRandom, 5, {8, 7}) != math::receivedSeed(SystemSeedSource::TrulyRandom, 5, drawn));
    LIBERAFX_CHECK(math::receivedSeed(SystemSeedSource::Shared, 5, drawn) == 0xd1f701f3u && math::receivedSeed(SystemSeedSource::Shared, 6, {8, 7}) == 0xd1f701f3u &&
           math::receivedSeed(SystemSeedSource::Shared, 5, {9, 6}) != 0xd1f701f3u && math::receivedSeed(SystemSeedSource::Shared, 5, {9, 0}) == 0);
    inputs = {12345, 0, 0, 0, 17, 0, 0, 0, -2, 10, 0.25, 0, 3, -10, 0.25, 0};
    LIBERAFX_CHECK(evaluate(0x23, inputs, outputs) == Result::Ok && outputs[0] >= -2 && outputs[0] <= 3 &&
           outputs[1] >= -10 && outputs[1] <= 10 && outputs[2] == 0.25);
    auto mean = math::LbVector{};
    auto meanRadiusCubed = 0.0;
    auto buckets = std::array<unsigned, 7>{};
    for (auto index = 0u; index < 4096; ++index)
    {
        auto direction = math::randomSphereDirection(42, index);
        auto point = math::randomSpherePoint(42, index);
        auto lengthSquared = 0.0, radiusSquared = 0.0;
        for (auto lane = 0u; lane < 3; ++lane)
        {
            lengthSquared += direction[lane] * direction[lane];
            radiusSquared += point[lane] * point[lane];
            mean[lane] += direction[lane];
        }
        LIBERAFX_CHECK(close(lengthSquared, 1) && radiusSquared <= 1 + 1e-14);
        meanRadiusCubed += std::pow(radiusSquared, 1.5);
        auto integer = math::randomInteger(42, index, 0, 6);
        LIBERAFX_CHECK(integer >= 0 && integer <= 6);
        ++buckets[static_cast<std::size_t>(integer)];
        LIBERAFX_CHECK(math::randomInteger(42, index, 6, 0) == integer);
    }
    for (auto component : mean)
    {
        LIBERAFX_CHECK(std::abs(component / 4096) < 0.06);
    }
    LIBERAFX_CHECK(std::abs(meanRadiusCubed / 4096 - 0.5) < 0.06);
    for (auto count : buckets)
    {
        LIBERAFX_CHECK(count > 450 && count < 750);
    }
}

auto enqueue(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}

// Handcrafted v3 records independently check UUID network order / little-endian numeric
// fields and native registry dispatch for every new descriptor, without a converter binary.
void runRegistryTests()
{
    for (const auto& entry : quaternion_random_node_detail::quaternionRandomNodeDescriptors())
    {
        // Every input a default of 1 (the Random nodes' Node Seed, #213, is their fifth or third input).
        auto current = runtime_test_fixture::customNodeProgram(entry, [](unsigned, unsigned) { return 1.0; });
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        LIBERAFX_CHECK(Program::load(current.data(), current.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        LIBERAFX_CHECK(std::memcmp(binding.descriptor->typeId, entry.typeId, 16) == 0);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        for (auto lane = 0u; lane < entry.outputTypes[0]; ++lane)
        {
            LIBERAFX_CHECK(std::isfinite(work[lane]));
        }
    }
}

// #562: the Float that the shaders give for a particle's id is the one the CPU gives, also where a Float has no room for each number.
void runParticleIdTests()
{
    const auto same = [](std::uint32_t id) {
        return math::random_rule::LiberaParticleIdValue(id) == static_cast<float>(static_cast<double>(std::uint64_t{id}));
    };
    for (const auto limit : {1u, 1u << 16, 1u << 24, 1u << 25, 100'000'000u, 1u << 31, 0xffff0000u})
        for (auto step = 0u; step < 2000; ++step) LIBERAFX_CHECK(same(limit + step) && same(limit - 1 - step));
    LIBERAFX_CHECK(math::random_rule::LiberaParticleIdValue(16'777'215) == 16'777'215.0f);
    LIBERAFX_CHECK(math::random_rule::LiberaParticleIdValue(16'777'217) == 16'777'216.0f);
    LIBERAFX_CHECK(math::random_rule::LiberaParticleIdValue(16'777'219) == 16'777'220.0f);
    // The Seed is made of the whole number, so two neighbours with one Float still have a Seed each.
    LIBERAFX_CHECK(math::random_rule::LiberaParticleSeed(7, 16'777'216) != math::random_rule::LiberaParticleSeed(7, 16'777'217));
}

// #652: a block of particles gets what each particle gets alone, bit for bit, and a block with a value that the node has to speak about is refused.
void runColumnTests()
{
    constexpr auto particles = std::size_t{257};
    const auto instanceSeed = std::uint32_t{0x1234abcdu};
    for (const auto id : {0x21u, 0x22u, 0x23u, 0x24u, 0x25u})
    {
        const auto& node = descriptor(id);
        LIBERAFX_CHECK(node.functionBatch != nullptr);
        auto slots = std::vector<CustomValueSlot>(node.inputCount);
        auto words = 0u;
        for (auto input = 0u; input < node.inputCount; ++input)
        {
            slots[input] = {node.inputTypes[input], 0, node.inputTypes[input], input * 4};
            words += node.inputTypes[input];
        }
        const auto outputSlot = CustomValueSlot{node.outputTypes[0], 0, node.outputTypes[0], 0};
        const auto lanes = static_cast<unsigned>(node.outputTypes[0]);
        for (auto round = 0u; round < 24; ++round)
        {
            auto columns = std::vector<std::vector<float>>(words, std::vector<float>(particles));
            for (auto word = 0u; word < words; ++word)
                for (auto p = std::size_t{}; p < particles; ++p)
                {
                    const auto number = math::randomWord(round, static_cast<std::uint32_t>(p), word);
                    auto& value = columns[word][p];
                    if (word < 2) value = static_cast<float>(number >> (number & 31u)); // whole, from 0 to 2^32
                    else if (word + 1 == words) value = static_cast<float>((round % 3 == 2 ? (number >> 8) % math::kLbSeedSources * math::kLbNodeSeedSourceUnit : 0u) + (round % 2 ? number & 0xffffu : round));
                    else value = id == 0x22u ? static_cast<float>(static_cast<std::int32_t>(number) >> (number & 31u)) : static_cast<float>(static_cast<std::int32_t>(number)) * 1e-6f;
                    if (word < 2 && value >= 4294967296.0f) value = 4294967040.0f;
                    if (id == 0x22u && value >= 2147483648.0f && word > 1 && word + 1 != words) value = 2147483520.0f;
                }
            auto in = std::vector<const float*>{};
            for (const auto& column : columns) in.push_back(column.data());
            auto results = std::vector<std::vector<float>>(lanes, std::vector<float>(particles));
            auto out = std::vector<float*>{};
            for (auto& column : results) out.push_back(column.data());
            auto call = CustomNodeInvocation{};
            call.inputCount = node.inputCount;
            call.inputSlots = slots.data();
            call.outputCount = 1;
            call.outputSlots = &outputSlot;
            call.inputsFinite = round % 4 == 1;
            if (round % 3 != 0) call.instanceSeed = &instanceSeed;
            call.drawnSeeds = {99, 98};
            LIBERAFX_CHECK(node.functionBatch(call, particles, in.data(), out.data()) == Result::Ok && call.note == nullptr);
            for (auto p = std::size_t{}; p < particles; ++p)
            {
                float inputs[20]{}, outputs[4]{};
                for (auto input = 0u, word = 0u; input < node.inputCount; ++input)
                    for (auto lane = 0u; lane < node.inputTypes[input]; ++lane) inputs[input * 4 + lane] = columns[word++][p];
                auto alone = call;
                alone.inputs = inputs;
                alone.outputs = outputs;
                LIBERAFX_CHECK(node.function(alone) == Result::Ok);
                for (auto lane = 0u; lane < lanes; ++lane) LIBERAFX_CHECK(std::memcmp(&outputs[lane], &results[lane][p], sizeof(float)) == 0);
            }
            call.inputsFinite = false;
            for (const auto wrong : {0.5f, -1.0f, 4294967296.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
                for (const auto word : {0u, 1u, words - 1})
                {
                    const auto kept = std::exchange(columns[word][particles / 2], wrong);
                    LIBERAFX_CHECK(node.functionBatch(call, particles, in.data(), out.data()) == Result::InvalidArgument);
                    columns[word][particles / 2] = kept;
                }
        }
    }
}

}

int main(int argc, char** argv)
{
    using namespace liberafx::quaternion_random_tests;
    runQuaternionTests();
    runRandomTests();
    runColumnTests();
    runRegistryTests();
    runParticleIdTests();
    LIBERAFX_CHECK(argc == 1 && argv != nullptr);
}
