#include "ProgramFixture.h"
#include "CustomInvocationFixture.h"
#include "liberafx/LbVfxRuntime.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/math/LbMatrixMath.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {
using namespace liberafx;
using Bytes = std::array<std::uint8_t, 272>;

void write32(Bytes& bytes, std::size_t offset, std::uint32_t value)
{
    for (auto i = 0u; i < 4; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}
template <typename Buffer>
void writeDouble(Buffer& bytes, std::size_t offset, double value)
{
    auto bits = std::uint64_t{};
    std::memcpy(&bits, &value, 8);
    for (auto i = 0u; i < 8; ++i) bytes[offset + i] = static_cast<std::uint8_t>(bits >> (8 * i));
}
auto rawFixture(const CustomNodeDescriptor& descriptor) -> std::vector<std::uint8_t>
{
    auto bytes = Bytes{};
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 3; bytes[6] = 1; bytes[8] = 1; bytes[13] = 1;
    bytes[16] = 1;
    bytes[32] = 40; bytes[33] = descriptor.outputTypes[0]; bytes[34] = descriptor.inputCount;
    std::memcpy(bytes.data() + 40, descriptor.typeId, 16);
    write32(bytes, 56, descriptor.abiVersion);
    for (auto i = 0u; i < 4; ++i)
    {
        write32(bytes, 64 + i * 8, 0xffffffffu);
        write32(bytes, 224 + i * 4, 0xffffffffu);
        for (auto lane = 0u; lane < 4; ++lane) writeDouble(bytes, 96 + i * 32 + lane * 8, 1);
    }
    if (descriptor.typeId[15] == 53 || descriptor.typeId[15] == 54)
    {
        writeDouble(bytes, 96 + 2 * 32, 2);
    }
    return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
}
auto promote(const std::vector<std::uint8_t>& raw, const CustomNodeDescriptor& descriptor) -> std::vector<std::uint8_t>
{
    return runtime_test_fixture::promoteSimpleProgram(raw, &descriptor, 1);
}
auto fixture(const CustomNodeDescriptor& descriptor) -> std::vector<std::uint8_t>
{
    return promote(rawFixture(descriptor), descriptor);
}
auto enqueue(void*, Job job, void* context) noexcept -> bool { job(context); return true; }
auto overrideNode(CustomNodeInvocation& call) noexcept -> Result { call.outputs[0] = 42; return Result::Ok; }

auto evaluate(const CustomNodeDescriptor& descriptor, const std::array<double, 16>& inputs,
              std::array<double, 4>& output) -> Result
{
    return runtime_test_fixture::invokeCustom(descriptor, inputs, output);
}
}

int main(int argc, char** argv)
{
#if defined(_WIN32)
    _set_error_mode(_OUT_TO_STDERR);
#endif
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    auto count = std::size_t{};
    auto registry = builtinNodes(count);
    assert(registry != nullptr && count == 94); // Includes the three real-time clock primitives, the two quality nodes (#109) and Point Set Count (#101).
    const std::uint8_t expectedPrefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44};
    assert(std::memcmp(registry[0].typeId, expectedPrefix, sizeof(expectedPrefix)) == 0);
    if (argc >= 2)
    {
        auto file = std::ifstream(argv[1], std::ios::binary);
        auto packageBytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
        auto package = SpawnablePackage{};
        assert(loadSpawnablePackage(packageBytes.data(), packageBytes.size(), package) == Result::Ok);
        auto& compiled = package.parentBytecode;
        auto compiledBinding = CustomNodeBinding{};
        auto compiledProgram = Program{};
        assert(Program::load(compiled.data(), compiled.size(), nullptr, 0, &compiledBinding, 1, compiledProgram) == Result::Ok);
        alignas(16) auto compiledWork = std::array<double, 128>{};
        auto compiledInstance = Instance{};
        assert(compiledInstance.initialize(compiledProgram, compiledWork.data(), compiledWork.size()) == Result::Ok);
        assert(compiledInstance.updateAsync(0, enqueue, nullptr) == Result::Ok);
        assert(compiledInstance.result() == Result::Ok && runtime_test_fixture::workFloat(compiledWork, 0) == 1);
    }
    if (argc >= 3)
    {
        auto file = std::ifstream(argv[2], std::ios::binary);
        auto packageBytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
        auto package = SpawnablePackage{};
        assert(loadSpawnablePackage(packageBytes.data(), packageBytes.size(), package) == Result::Ok);
        auto& compiled = package.parentBytecode;
        auto bindings = std::array<CustomNodeBinding, 3>{};
        auto program = Program{};
        assert(Program::load(compiled.data(), compiled.size(), nullptr, 0, bindings.data(), bindings.size(), program) == Result::Ok);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        assert(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        assert(instance.updateAsync(1.5707963267948966, enqueue, nullptr) == Result::Ok);
        assert(instance.result() == Result::Ok && std::abs(runtime_test_fixture::workFloat(work, 8) - 1) < 1e-6f &&
               runtime_test_fixture::workFloat(work, 9) == 0.25 && runtime_test_fixture::workFloat(work, 10) == 0 && runtime_test_fixture::workFloat(work, 11) == 1);
    }
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (registry[i].execution != CustomExecution::Parameter) continue;
        auto bytes = fixture(registry[i]);
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        assert(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        assert(binding.descriptor == &registry[i]);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        assert(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        assert(instance.setTimeContext(0, 0) == Result::Ok);
        assert(instance.updateAsync(0, enqueue, nullptr) == Result::Ok);
        assert(instance.result() == Result::Ok);
    }

    for (auto index = std::size_t{51}; index < 53; ++index)
    {
        auto bytes = fixture(registry[index]);
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        assert(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        assert(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        assert(instance.updateAsync(0, enqueue, nullptr) == Result::Ok);
        assert(instance.result() == Result::NotReady);
        assert(instance.setTimeContext(-1, 0) == Result::InvalidArgument);
        assert(instance.setTimeContext(3, -1) == Result::InvalidArgument);
        assert(instance.setTimeContext(3, 0.125) == Result::Ok);
        assert(instance.updateAsync(1, enqueue, nullptr) == Result::Ok);
        assert(instance.result() == Result::Ok && runtime_test_fixture::workFloat(work, 0) == (index == 51 ? 3 : 0.125));
        assert(instance.updateAsync(2, enqueue, nullptr) == Result::Ok);
        assert(instance.result() == Result::NotReady);
        assert(instance.setTimeContext(4, 0.125) == Result::Ok);
        assert(instance.clearTimeContext() == Result::Ok);
        assert(instance.updateAsync(2, enqueue, nullptr) == Result::Ok);
        assert(instance.result() == Result::NotReady);
    }

    for (auto index = std::size_t{49}; index < 51; ++index)
    {
        auto raw = rawFixture(registry[index]);
        writeDouble(raw, 96, 2);
        auto bytes = promote(raw, registry[index]);
        const auto nodeId = bytes.data() + runtime_test_fixture::blockPayloadOffset(bytes, "NODE");
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        assert(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        alignas(16) auto work = std::array<double, 128>{};
        auto defaults = std::array<double, 16>{};
        auto instance = Instance{};
        assert(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) == Result::Ok);
        assert(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        assert(runtime_test_fixture::workFloat(work, 0) == (index == 49 ? 2 : 0));
        assert(instance.setParameter(nodeId, 0, 0, 10) == Result::Ok);
        assert(instance.updateAsync(1, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        assert(runtime_test_fixture::workFloat(work, 0) == (index == 49 ? 1 : 0.5));
        assert(instance.updateAsync(3, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        assert(runtime_test_fixture::workFloat(work, 0) == (index == 49 ? 0 : 1));
        auto zeroRaw = raw;
        writeDouble(zeroRaw, 96, 0);
        auto zeroBytes = promote(zeroRaw, registry[index]);
        auto zeroProgram = Program{};
        auto zeroBinding = CustomNodeBinding{};
        assert(Program::load(zeroBytes.data(), zeroBytes.size(), nullptr, 0, &zeroBinding, 1, zeroProgram) == Result::Ok);
        alignas(16) auto zeroWork = std::array<double, 128>{};
        auto zero = Instance{};
        assert(zero.initialize(zeroProgram, zeroWork.data(), zeroWork.size()) == Result::Ok);
        assert(zero.updateAsync(0, enqueue, nullptr) == Result::Ok && zero.result() == Result::Ok);
        assert(runtime_test_fixture::workFloat(zeroWork, 0) == (index == 49 ? 0 : 1));
    }

    auto raw = rawFixture(registry[0]);
    writeDouble(raw, 96, -8);
    auto bytes = promote(raw, registry[0]);
    auto binding = CustomNodeBinding{};
    auto program = Program{};
    assert(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
    alignas(16) auto work = std::array<double, 128>{};
    auto defaults = std::array<double, 16>{};
    auto instance = Instance{};
    assert(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) == Result::Ok);
    assert(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
    assert(runtime_test_fixture::workFloat(work, 0) == 8);
    assert(instance.setParameter(bytes.data() + runtime_test_fixture::blockPayloadOffset(bytes, "NODE"), 0, 0, -3) == Result::Ok);
    assert(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && runtime_test_fixture::workFloat(work, 0) == 3);
    auto overrideDescriptor = registry[0];
    overrideDescriptor.function = overrideNode;
    auto overrideProgram = Program{};
    assert(Program::load(bytes.data(), bytes.size(), &overrideDescriptor, 1, &binding, 1, overrideProgram) == Result::Ok);
    assert(binding.descriptor == &overrideDescriptor);
    overrideDescriptor.abiVersion = 2;
    assert(Program::load(bytes.data(), bytes.size(), &overrideDescriptor, 1, &binding, 1, overrideProgram) == Result::UnsupportedBinary);
    bytes[runtime_test_fixture::blockPayloadOffset(bytes, "TYPE")] ^= 0xff;
    assert(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, overrideProgram) == Result::UnknownCustomNode);

    auto input = std::array<double, 16>{};
    auto output = std::array<double, 4>{};
    input[0] = -1.5;
    assert(evaluate(registry[2], input, output) == Result::Ok && output[0] == -2);
    input[0] = -2.1; input[4] = 2;
    assert(evaluate(registry[1], input, output) == Result::Ok && output[0] == -4);
    input[4] = 0;
    assert(evaluate(registry[1], input, output) == Result::DivideByZero);
    assert(evaluate(registry[4], input, output) == Result::NonFinite);
    input[0] = 180;
    assert(evaluate(registry[16], input, output) == Result::Ok && output[0] == -180);
    input = {}; input[0] = std::numeric_limits<float>::max(); input[1] = input[0];
    assert(evaluate(registry[24], input, output) == Result::NonFinite);
    assert(evaluate(registry[26], input, output) == Result::Ok &&
           std::abs(output[0] - std::sqrt(0.5)) < 1e-6 && output[1] == output[0]);
    input = {};
    assert(evaluate(registry[26], input, output) == Result::Ok && output[0] == 0 && output[1] == 0);
    input[0] = 1; input[5] = 1;
    assert(evaluate(registry[33], input, output) == Result::Ok && output[2] == 1);
    input = {}; input[0] = 4; input[4] = 2; input[8] = 1;
    assert(evaluate(registry[19], input, output) == Result::InvalidArgument);
    input = {}; input[0] = 2; input[1] = 4; input[4] = 6; input[5] = 8; input[8] = 0.25;
    assert(evaluate(registry[37], input, output) == Result::Ok && output[0] == 3 && output[1] == 5);
    input = {}; input[0] = 0.25; input[4] = 0.5; input[8] = 0.75; input[12] = 1;
    assert(evaluate(registry[46], input, output) == Result::Ok &&
           output[0] == 0.25 && output[1] == 0.5 && output[2] == 0.75 && output[3] == 1);

    for (auto i = 0u; i < 11; ++i)
    {
        auto& descriptor = registry[62 + i];
        assert(std::memcmp(descriptor.typeId, expectedPrefix, sizeof(expectedPrefix)) == 0);
        assert(descriptor.typeId[15] == 48 + i && descriptor.abiVersion == 1 &&
               descriptor.outputCount == 1 && descriptor.outputTypes[0] == 1);
        input = {};
        input[0] = std::numeric_limits<double>::infinity();
        assert(evaluate(descriptor, input, output) == Result::NonFinite);
        input[0] = std::numeric_limits<double>::quiet_NaN();
        assert(evaluate(descriptor, input, output) == Result::NonFinite);
    }
    input = {}; input[0] = -5.5; input[4] = 2;
    assert(evaluate(registry[62], input, output) == Result::Ok && output[0] == -1.5);
    input[0] = 5.5; input[4] = -2;
    assert(evaluate(registry[62], input, output) == Result::Ok && output[0] == 1.5);
    input[4] = 0;
    assert(evaluate(registry[62], input, output) == Result::DivideByZero);
    input = {}; input[0] = -1.25;
    assert(evaluate(registry[63], input, output) == Result::Ok && output[0] == 0.75);
    assert(evaluate(registry[64], input, output) == Result::Ok && output[0] == -1);
    assert(evaluate(registry[71], input, output) == Result::Ok && output[0] == -1);
    input = {}; input[0] = 0.5; input[4] = 4; // InQuad(0.5) == 0.25
    assert(evaluate(registry[72], input, output) == Result::Ok && output[0] == 0.25);
    input[4] = 8; // OutCubic(0.5) == 0.875
    assert(evaluate(registry[72], input, output) == Result::Ok && std::abs(output[0] - 0.875) < 1e-6);
    input[0] = 0;
    assert(evaluate(registry[65], input, output) == Result::Ok && output[0] == 1);
    input[0] = 3;
    assert(evaluate(registry[66], input, output) == Result::Ok && output[0] == 8);
    input[0] = 10000;
    assert(evaluate(registry[65], input, output) == Result::NonFinite);
    assert(evaluate(registry[66], input, output) == Result::NonFinite);
    input = {}; input[0] = 0.25; input[8] = 1;
    assert(evaluate(registry[67], input, output) == Result::Ok && output[0] == 0.15625);
    input[0] = -1;
    assert(evaluate(registry[67], input, output) == Result::Ok && output[0] == 0);
    input[0] = 2;
    assert(evaluate(registry[67], input, output) == Result::Ok && output[0] == 1);
    input[8] = 0;
    assert(evaluate(registry[67], input, output) == Result::InvalidArgument);
    input[8] = -1;
    assert(evaluate(registry[67], input, output) == Result::InvalidArgument);
    input[0] = 0; input[4] = -std::numeric_limits<float>::max();
    input[8] = std::numeric_limits<float>::max();
    assert(evaluate(registry[67], input, output) == Result::NonFinite);
    input = {}; input[0] = 2; input[4] = 4; input[8] = 0;
    assert(evaluate(registry[68], input, output) == Result::Ok && output[0] == 0.5);
    input[0] = 6;
    assert(evaluate(registry[68], input, output) == Result::Ok && output[0] == -0.5);
    input[8] = 4;
    assert(evaluate(registry[68], input, output) == Result::DivideByZero);
    input[0] = 0; input[4] = -std::numeric_limits<float>::max();
    input[8] = std::numeric_limits<float>::max();
    assert(evaluate(registry[68], input, output) == Result::NonFinite);
    input = {}; input[0] = -2;
    assert(evaluate(registry[69], input, output) == Result::Ok && output[0] == 0);
    input[0] = 2;
    assert(evaluate(registry[69], input, output) == Result::Ok && output[0] == 1);
    input[4] = 2;
    assert(evaluate(registry[70], input, output) == Result::Ok && output[0] == 1);
    input[0] = 1;
    assert(evaluate(registry[70], input, output) == Result::Ok && output[0] == 0);

    // #144: matrix nodes are VM instructions (LbTypedMath); their tests live in TypedMathTests.cpp.
}
