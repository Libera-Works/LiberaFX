#include "liberafx/LbSpawnablePackage.h"
#include "ProgramFixture.h"
#include "CustomInvocationFixture.h"
#include "CustomNodeProgramFixture.h"
#include "../Core/QuaternionRandom/LbQuaternionRandomNodes.h"
#include "liberafx/math/LbQuaternionMath.h"
#include "liberafx/math/LbRandomMath.h"
#include "TestCheck.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>
#ifdef _WIN32
#include <crtdbg.h>
#endif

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
    for (auto id : {3u, 5u, 8u, 9u, 10u, 11u})
    {
        outputs.fill(123);
        LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::InvalidArgument);
        for (auto lane = 0u; lane < descriptor(id).outputTypes[0]; ++lane)
        {
            LIBERAFX_CHECK(outputs[lane] == 0);
        }
    }
    inputs = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), 0, 0}; // Inputs are binary32.
    LIBERAFX_CHECK(evaluate(3, inputs, outputs) == Result::Ok && close(outputs[0], std::sqrt(0.5)));
    inputs = {std::numeric_limits<float>::denorm_min(), 0, 0, 0};
    LIBERAFX_CHECK(evaluate(3, inputs, outputs) == Result::Ok && outputs[0] == 1);
    LIBERAFX_CHECK(evaluate(5, inputs, outputs) == Result::NonFinite);
    inputs = {std::numeric_limits<double>::infinity(), 0, 0, 1};
    LIBERAFX_CHECK(evaluate(3, inputs, outputs) == Result::NonFinite);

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
            LIBERAFX_CHECK(close(matrix[lane], roundtrip[lane], 2e-8));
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
        inputs[0] = 0.5;
        LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::InvalidArgument);
        inputs[0] = 12345; inputs[4] = 4294967296.0;
        LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::InvalidArgument);
        inputs[4] = -1;
        LIBERAFX_CHECK(evaluate(id, inputs, outputs) == Result::InvalidArgument);
        inputs[4] = 17;
    }
    // #144: node inputs and outputs are binary32, so the node sees integers up to 2^24 exactly;
    // the full int32 range is covered by math::randomInteger below.
    inputs[8] = -16777216.0; inputs[12] = 16777216.0;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::Ok);
    LIBERAFX_CHECK(outputs[0] == static_cast<double>(static_cast<float>(math::randomInteger(12345, 17, -16777216, 16777216))));
    inputs[8] = 0.5;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::InvalidArgument);
    inputs[8] = 2147483648.0;
    LIBERAFX_CHECK(evaluate(0x22, inputs, outputs) == Result::InvalidArgument);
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
    // #213 shared rule (docs/design/shared-random.md): the same known answers are checked by the C# twin
    // (Gpu/LiberaGpu.Core.Tests/GpuRandomTests.cs) and, through GPU runs, by the engines.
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

// Compiler-generated LFXP fixture from WriteNativeFixtures. This path does not
// invoke the standalone converter and is not executable-converter integration coverage.
void runCompiledFixture(const char* path, bool random)
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>{});
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    const auto& programBytes = package.parentBytecode;
    auto program = Program{};
    auto bindings = std::array<CustomNodeBinding, 2>{};
    LIBERAFX_CHECK(Program::load(programBytes.data(), programBytes.size(), nullptr, 0, bindings.data(), bindings.size(), program) == Result::Ok);
    auto wordCount = (program.workBytes() + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t);
    auto work = std::vector<std::max_align_t>(wordCount);
    auto instance = Instance{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()),
        work.size() * sizeof(std::max_align_t) / sizeof(double)) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(7, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
    auto expected = math::LbVector{};
    if (random)
    {
        auto x = math::randomUnit(12345, 7, 0), y = math::randomUnit(12345, 7, 1);
        expected = {-2 * (1 - x) + 3 * x, -10 * (1 - y) + 10 * y, 0.25};
    }
    else
    {
        auto matrix = math::makeTransform({}, {20, -35, 70}, {1, 1, 1});
        expected = {matrix[0] + 2 * matrix[1] - 3 * matrix[2],
                    matrix[4] + 2 * matrix[5] - 3 * matrix[6],
                    matrix[8] + 2 * matrix[9] - 3 * matrix[10]};
    }
    auto values = reinterpret_cast<const double*>(work.data());
    checkVector({values[4], values[5], values[6]}, expected);
}
}

int main(int argc, char** argv)
{
#ifdef _WIN32
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    using namespace liberafx::quaternion_random_tests;
    runQuaternionTests();
    runRandomTests();
    runRegistryTests();
    if (argc == 3)
    {
        runCompiledFixture(argv[1], false);
        runCompiledFixture(argv[2], true);
    }
    else
    {
        LIBERAFX_CHECK(argc == 1);
    }
}
