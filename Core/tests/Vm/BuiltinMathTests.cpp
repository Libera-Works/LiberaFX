#include "ProgramFixture.h"
#include "CustomInvocationFixture.h"
#include "CustomNodeProgramFixture.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "../../Source/Math/LbMatrixMath.h"
#include <array>
#include "../TestCheck.h"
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
    LIBERAFX_CHECK(registry != nullptr && count == 111); // Includes the three real-time clock primitives, the two quality nodes (#109), the three Finish State nodes (#290), Point Set Count (#101), the four noise nodes (#166), the three Collide nodes (#167) and the seven Fast math nodes (#144).
    const std::uint8_t expectedPrefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44};
    LIBERAFX_CHECK(std::memcmp(registry[0].typeId, expectedPrefix, sizeof(expectedPrefix)) == 0);
    if (argc >= 2)
    {
        auto file = std::ifstream(argv[1], std::ios::binary);
        auto packageBytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
        auto package = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(packageBytes.data(), packageBytes.size(), package) == Result::Ok);
        auto& compiled = package.parentBytecode;
        auto compiledBinding = CustomNodeBinding{};
        auto compiledProgram = Program{};
        LIBERAFX_CHECK(Program::load(compiled.data(), compiled.size(), nullptr, 0, &compiledBinding, 1, compiledProgram) == Result::Ok);
        alignas(16) auto compiledWork = std::array<double, 128>{};
        auto compiledInstance = Instance{};
        LIBERAFX_CHECK(compiledInstance.initialize(compiledProgram, compiledWork.data(), compiledWork.size()) == Result::Ok);
        LIBERAFX_CHECK(compiledInstance.updateAsync(0, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(compiledInstance.result() == Result::Ok && runtime_test_fixture::workFloat(compiledWork, 0) == 1);
    }
    if (argc >= 3)
    {
        auto file = std::ifstream(argv[2], std::ios::binary);
        auto packageBytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
        auto package = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(packageBytes.data(), packageBytes.size(), package) == Result::Ok);
        auto& compiled = package.parentBytecode;
        auto bindings = std::array<CustomNodeBinding, 3>{};
        auto program = Program{};
        LIBERAFX_CHECK(Program::load(compiled.data(), compiled.size(), nullptr, 0, bindings.data(), bindings.size(), program) == Result::Ok);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(1.5707963267948966, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(instance.result() == Result::Ok && std::abs(runtime_test_fixture::workFloat(work, 8) - 1) < 1e-6f &&
               runtime_test_fixture::workFloat(work, 9) == 0.25 && runtime_test_fixture::workFloat(work, 10) == 0 && runtime_test_fixture::workFloat(work, 11) == 1);
    }
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (registry[i].execution != CustomExecution::Parameter) continue;
        // Every Parameter node in its real shape (the Collide nodes have 7-8 inputs and 3 outputs, #143), each input
        // a default of 1 (input 2 of nodes 53 and 54 is 2).
        auto special = registry[i].typeId[15] == 53 || registry[i].typeId[15] == 54;
        auto bytes = runtime_test_fixture::customNodeProgram(
            registry[i], [special](unsigned input, unsigned word) { return special && input == 2 && word == 0 ? 2.0 : 1.0; });
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        LIBERAFX_CHECK(binding.descriptor == &registry[i]);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        LIBERAFX_CHECK(instance.setTimeContext(0, 0) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(0, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(instance.result() == Result::Ok);
    }

    for (auto index = std::size_t{51}; index < 53; ++index)
    {
        auto bytes = fixture(registry[index]);
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        alignas(16) auto work = std::array<double, 128>{};
        auto instance = Instance{};
        LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(0, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(instance.result() == Result::NotReady);
        LIBERAFX_CHECK(instance.setTimeContext(-1, 0) == Result::InvalidArgument);
        LIBERAFX_CHECK(instance.setTimeContext(3, -1) == Result::InvalidArgument);
        LIBERAFX_CHECK(instance.setTimeContext(3, 0.125) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(1, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(instance.result() == Result::Ok && runtime_test_fixture::workFloat(work, 0) == (index == 51 ? 3 : 0.125));
        LIBERAFX_CHECK(instance.updateAsync(2, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(instance.result() == Result::NotReady);
        LIBERAFX_CHECK(instance.setTimeContext(4, 0.125) == Result::Ok);
        LIBERAFX_CHECK(instance.clearTimeContext() == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(2, enqueue, nullptr) == Result::Ok);
        LIBERAFX_CHECK(instance.result() == Result::NotReady);
    }

    for (auto index = std::size_t{49}; index < 51; ++index)
    {
        auto raw = rawFixture(registry[index]);
        writeDouble(raw, 96, 2);
        auto bytes = promote(raw, registry[index]);
        const auto nodeId = bytes.data() + runtime_test_fixture::blockPayloadOffset(bytes, "NODE");
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
        alignas(16) auto work = std::array<double, 128>{};
        auto defaults = std::array<double, 16>{};
        auto instance = Instance{};
        LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        LIBERAFX_CHECK(runtime_test_fixture::workFloat(work, 0) == (index == 49 ? 2 : 0));
        LIBERAFX_CHECK(instance.setParameter(nodeId, 0, 0, 10) == Result::Ok);
        LIBERAFX_CHECK(instance.updateAsync(1, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        LIBERAFX_CHECK(runtime_test_fixture::workFloat(work, 0) == (index == 49 ? 1 : 0.5));
        LIBERAFX_CHECK(instance.updateAsync(3, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
        LIBERAFX_CHECK(runtime_test_fixture::workFloat(work, 0) == (index == 49 ? 0 : 1));
        auto zeroRaw = raw;
        writeDouble(zeroRaw, 96, 0);
        auto zeroBytes = promote(zeroRaw, registry[index]);
        auto zeroProgram = Program{};
        auto zeroBinding = CustomNodeBinding{};
        LIBERAFX_CHECK(Program::load(zeroBytes.data(), zeroBytes.size(), nullptr, 0, &zeroBinding, 1, zeroProgram) == Result::Ok);
        alignas(16) auto zeroWork = std::array<double, 128>{};
        auto zero = Instance{};
        LIBERAFX_CHECK(zero.initialize(zeroProgram, zeroWork.data(), zeroWork.size()) == Result::Ok);
        LIBERAFX_CHECK(zero.updateAsync(0, enqueue, nullptr) == Result::Ok && zero.result() == Result::Ok);
        LIBERAFX_CHECK(runtime_test_fixture::workFloat(zeroWork, 0) == (index == 49 ? 0 : 1));
    }

    auto raw = rawFixture(registry[0]);
    writeDouble(raw, 96, -8);
    auto bytes = promote(raw, registry[0]);
    auto binding = CustomNodeBinding{};
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
    alignas(16) auto work = std::array<double, 128>{};
    auto defaults = std::array<double, 16>{};
    auto instance = Instance{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && instance.result() == Result::Ok);
    LIBERAFX_CHECK(runtime_test_fixture::workFloat(work, 0) == 8);
    LIBERAFX_CHECK(instance.setParameter(bytes.data() + runtime_test_fixture::blockPayloadOffset(bytes, "NODE"), 0, 0, -3) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, nullptr) == Result::Ok && runtime_test_fixture::workFloat(work, 0) == 3);
    auto overrideDescriptor = registry[0];
    overrideDescriptor.function = overrideNode;
    auto overrideProgram = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), &overrideDescriptor, 1, &binding, 1, overrideProgram) == Result::Ok);
    LIBERAFX_CHECK(binding.descriptor == &overrideDescriptor);
    overrideDescriptor.abiVersion = 2;
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), &overrideDescriptor, 1, &binding, 1, overrideProgram) == Result::UnsupportedBinary);
    bytes[runtime_test_fixture::blockPayloadOffset(bytes, "TYPE")] ^= 0xff;
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, overrideProgram) == Result::UnknownCustomNode);

    auto input = std::array<double, 16>{};
    auto output = std::array<double, 4>{};
    input[0] = -1.5;
    LIBERAFX_CHECK(evaluate(registry[2], input, output) == Result::Ok && output[0] == -2);
    input[0] = -2.1; input[4] = 2;
    LIBERAFX_CHECK(evaluate(registry[1], input, output) == Result::Ok && output[0] == -4);
    input[4] = 0;
    LIBERAFX_CHECK(evaluate(registry[1], input, output) == Result::DivideByZero);
    LIBERAFX_CHECK(evaluate(registry[4], input, output) == Result::NonFinite);
    input[0] = 180;
    LIBERAFX_CHECK(evaluate(registry[16], input, output) == Result::Ok && output[0] == -180);
    input = {}; input[0] = std::numeric_limits<float>::max(); input[1] = input[0];
    LIBERAFX_CHECK(evaluate(registry[24], input, output) == Result::NonFinite);
    LIBERAFX_CHECK(evaluate(registry[26], input, output) == Result::Ok &&
           std::abs(output[0] - std::sqrt(0.5)) < 1e-6 && output[1] == output[0]);
    input = {};
    LIBERAFX_CHECK(evaluate(registry[26], input, output) == Result::Ok && output[0] == 0 && output[1] == 0);
    input[0] = 1; input[5] = 1;
    LIBERAFX_CHECK(evaluate(registry[33], input, output) == Result::Ok && output[2] == 1);
    input = {}; input[0] = 4; input[4] = 2; input[8] = 1;
    LIBERAFX_CHECK(evaluate(registry[19], input, output) == Result::InvalidArgument);
    input = {}; input[0] = 2; input[1] = 4; input[4] = 6; input[5] = 8; input[8] = 0.25;
    LIBERAFX_CHECK(evaluate(registry[37], input, output) == Result::Ok && output[0] == 3 && output[1] == 5);
    input = {}; input[0] = 0.25; input[4] = 0.5; input[8] = 0.75; input[12] = 1;
    LIBERAFX_CHECK(evaluate(registry[46], input, output) == Result::Ok &&
           output[0] == 0.25 && output[1] == 0.5 && output[2] == 0.75 && output[3] == 1);

    for (auto i = 0u; i < 11; ++i)
    {
        auto& descriptor = registry[62 + i];
        LIBERAFX_CHECK(std::memcmp(descriptor.typeId, expectedPrefix, sizeof(expectedPrefix)) == 0);
        LIBERAFX_CHECK(descriptor.typeId[15] == 48 + i && descriptor.abiVersion == 1 &&
               descriptor.outputCount == 1 && descriptor.outputTypes[0] == 1);
        input = {};
        input[0] = std::numeric_limits<double>::infinity();
        LIBERAFX_CHECK(evaluate(descriptor, input, output) == Result::NonFinite);
        input[0] = std::numeric_limits<double>::quiet_NaN();
        LIBERAFX_CHECK(evaluate(descriptor, input, output) == Result::NonFinite);
    }
    input = {}; input[0] = -5.5; input[4] = 2;
    LIBERAFX_CHECK(evaluate(registry[62], input, output) == Result::Ok && output[0] == -1.5);
    input[0] = 5.5; input[4] = -2;
    LIBERAFX_CHECK(evaluate(registry[62], input, output) == Result::Ok && output[0] == 1.5);
    input[4] = 0;
    LIBERAFX_CHECK(evaluate(registry[62], input, output) == Result::DivideByZero);
    input = {}; input[0] = -1.25;
    LIBERAFX_CHECK(evaluate(registry[63], input, output) == Result::Ok && output[0] == 0.75);
    LIBERAFX_CHECK(evaluate(registry[64], input, output) == Result::Ok && output[0] == -1);
    LIBERAFX_CHECK(evaluate(registry[71], input, output) == Result::Ok && output[0] == -1);
    input = {}; input[0] = 0.5; input[4] = 4; // InQuad(0.5) == 0.25
    LIBERAFX_CHECK(evaluate(registry[72], input, output) == Result::Ok && output[0] == 0.25);
    input[4] = 8; // OutCubic(0.5) == 0.875
    LIBERAFX_CHECK(evaluate(registry[72], input, output) == Result::Ok && std::abs(output[0] - 0.875) < 1e-6);
    input[0] = 0;
    LIBERAFX_CHECK(evaluate(registry[65], input, output) == Result::Ok && output[0] == 1);
    input[0] = 3;
    LIBERAFX_CHECK(evaluate(registry[66], input, output) == Result::Ok && output[0] == 8);
    input[0] = 10000;
    LIBERAFX_CHECK(evaluate(registry[65], input, output) == Result::NonFinite);
    LIBERAFX_CHECK(evaluate(registry[66], input, output) == Result::NonFinite);
    input = {}; input[0] = 0.25; input[8] = 1;
    LIBERAFX_CHECK(evaluate(registry[67], input, output) == Result::Ok && output[0] == 0.15625);
    input[0] = -1;
    LIBERAFX_CHECK(evaluate(registry[67], input, output) == Result::Ok && output[0] == 0);
    input[0] = 2;
    LIBERAFX_CHECK(evaluate(registry[67], input, output) == Result::Ok && output[0] == 1);
    input[8] = 0;
    LIBERAFX_CHECK(evaluate(registry[67], input, output) == Result::InvalidArgument);
    input[8] = -1;
    LIBERAFX_CHECK(evaluate(registry[67], input, output) == Result::InvalidArgument);
    input[0] = 0; input[4] = -std::numeric_limits<float>::max();
    input[8] = std::numeric_limits<float>::max();
    LIBERAFX_CHECK(evaluate(registry[67], input, output) == Result::NonFinite);
    input = {}; input[0] = 2; input[4] = 4; input[8] = 0;
    LIBERAFX_CHECK(evaluate(registry[68], input, output) == Result::Ok && output[0] == 0.5);
    input[0] = 6;
    LIBERAFX_CHECK(evaluate(registry[68], input, output) == Result::Ok && output[0] == -0.5);
    input[8] = 4;
    LIBERAFX_CHECK(evaluate(registry[68], input, output) == Result::DivideByZero);
    input[0] = 0; input[4] = -std::numeric_limits<float>::max();
    input[8] = std::numeric_limits<float>::max();
    LIBERAFX_CHECK(evaluate(registry[68], input, output) == Result::NonFinite);
    input = {}; input[0] = -2;
    LIBERAFX_CHECK(evaluate(registry[69], input, output) == Result::Ok && output[0] == 0);
    input[0] = 2;
    LIBERAFX_CHECK(evaluate(registry[69], input, output) == Result::Ok && output[0] == 1);
    input[4] = 2;
    LIBERAFX_CHECK(evaluate(registry[70], input, output) == Result::Ok && output[0] == 1);
    input[0] = 1;
    LIBERAFX_CHECK(evaluate(registry[70], input, output) == Result::Ok && output[0] == 0);

    // #144: matrix nodes are VM instructions (LbTypedMath); their tests live in TypedMathTests.cpp.
}
