// #143: Program::load treats bytecode as untrusted. A custom node record whose input count, output count, operand
// list or value records do not match the node's real layout (its descriptor) is rejected with a result code, never
// run; whatever a corrupted program does load runs inside its own buffers. Every Parameter built-in, the Collide
// nodes (7-8 inputs, 3 outputs) included, also loads and runs in its real shape.
#include "CustomNodeProgramFixture.h"
#include "../TestCheck.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace liberafx::program_layout_validation_tests
{
using runtime_test_fixture::ProgramLayoutPatch;

constexpr auto kLbGuardWords = std::size_t{64};
constexpr auto kLbGuardValue = 1234.5;

auto enqueue(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}

void put32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
{
    for (auto byte = 0u; byte < 4; ++byte) bytes[offset + byte] = static_cast<std::uint8_t>(value >> (byte * 8));
}

auto load(const std::vector<std::uint8_t>& bytes, CustomNodeBinding& binding, Program& program) -> Result
{
    return Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program);
}

// Loads and, when that succeeds, runs a few frames with guard words around the work buffer: a program that loads
// must stay inside workBytes().
auto loadAndRun(const std::vector<std::uint8_t>& bytes) -> Result
{
    auto binding = CustomNodeBinding{};
    auto program = Program{};
    auto result = load(bytes, binding, program);
    if (result != Result::Ok) return result;
    auto words = (program.workBytes() + 7) / 8;
    auto storage = std::vector<double>(words + 2 * kLbGuardWords + 8, kLbGuardValue);
    auto alignment = program.workAlignment();
    auto address = reinterpret_cast<std::uintptr_t>(storage.data() + kLbGuardWords);
    auto skip = alignment > 8 ? ((alignment - address % alignment) % alignment) / 8 : 0;
    auto work = storage.data() + kLbGuardWords + skip;
    auto instance = Instance{};
    if (instance.initialize(program, work, words) == Result::Ok)
    {
        for (auto frame = 0; frame < 3; ++frame)
        {
            if (instance.updateAsync(frame * 0.25, enqueue, nullptr) != Result::Ok) break;
            (void)instance.result();
        }
        (void)instance.deinitialize();
    }
    for (auto index = std::size_t{}; index < kLbGuardWords + skip; ++index)
        LIBERAFX_CHECK(storage[index] == kLbGuardValue);
    for (auto index = kLbGuardWords + skip + words; index < storage.size(); ++index)
        LIBERAFX_CHECK(storage[index] == kLbGuardValue);
    return Result::Ok;
}

auto builtin(std::uint8_t lastIdByte, std::uint8_t inputCount, std::uint8_t outputCount) -> const CustomNodeDescriptor*
{
    auto count = std::size_t{};
    auto nodes = builtinNodes(count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& node = nodes[index];
        if (node.execution == CustomExecution::Parameter && node.inputCount == inputCount &&
            node.outputCount == outputCount && (lastIdByte == 0 || node.typeId[15] == lastIdByte))
            return &node;
    }
    return nullptr;
}

void everyParameterBuiltinRunsInItsShape()
{
    auto count = std::size_t{};
    auto nodes = builtinNodes(count);
    auto collide = 0u;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        if (nodes[index].execution != CustomExecution::Parameter) continue;
        auto bytes = runtime_test_fixture::customNodeProgram(nodes[index]);
        auto binding = CustomNodeBinding{};
        auto program = Program{};
        LIBERAFX_CHECK(load(bytes, binding, program) == Result::Ok);
        LIBERAFX_CHECK(binding.descriptor == &nodes[index]);
        LIBERAFX_CHECK(loadAndRun(bytes) == Result::Ok);
        if (nodes[index].inputCount > 4 || nodes[index].outputCount > 1) ++collide;
    }
    LIBERAFX_CHECK(collide >= 3); // Collide Plane, Sphere and Box at least.
}

// A record whose shape disagrees with the descriptor of the same type id and ABI: consistent within itself, so
// only the descriptor check can catch it.
void selfConsistentWrongShapesAreRejected(const CustomNodeDescriptor& real)
{
    auto fewerInputs = real;
    fewerInputs.inputCount = 4;
    LIBERAFX_CHECK(loadAndRun(runtime_test_fixture::customNodeProgram(fewerInputs)) == Result::UnsupportedBinary);

    auto moreInputs = real;
    moreInputs.inputCount = kLbCustomMaxInputs;
    for (auto input = real.inputCount; input < kLbCustomMaxInputs; ++input) moreInputs.inputTypes[input] = 1;
    LIBERAFX_CHECK(loadAndRun(runtime_test_fixture::customNodeProgram(moreInputs)) == Result::UnsupportedBinary);

    auto oneOutput = real;
    oneOutput.outputCount = 1;
    LIBERAFX_CHECK(loadAndRun(runtime_test_fixture::customNodeProgram(oneOutput)) == Result::UnsupportedBinary);

    auto moreOutputs = real;
    moreOutputs.outputCount = kLbCustomMaxOutputs;
    for (auto output = real.outputCount; output < kLbCustomMaxOutputs; ++output) moreOutputs.outputTypes[output] = 4;
    LIBERAFX_CHECK(loadAndRun(runtime_test_fixture::customNodeProgram(moreOutputs)) == Result::UnsupportedBinary);

    auto otherType = real;
    otherType.inputTypes[real.inputCount - 1] = 8; // A 16-word matrix where the node reads a few words.
    LIBERAFX_CHECK(loadAndRun(runtime_test_fixture::customNodeProgram(otherType)) == Result::UnsupportedBinary);
}

// Single fields of a correct program changed so that the record no longer agrees with itself.
void inconsistentRecordsAreRejected(const CustomNodeDescriptor& real)
{
    auto patch = ProgramLayoutPatch{};
    const auto good = runtime_test_fixture::customNodeProgram(real, &patch);
    LIBERAFX_CHECK(loadAndRun(good) == Result::Ok);
    auto caseIndex = 0;
    auto expectRejected = [&](auto change) {
        const auto line = ++caseIndex;
        auto bytes = good;
        change(bytes);
        auto result = loadAndRun(bytes);
        if (result == Result::Ok) std::fprintf(stderr, "accepted mismatched record case %d (node with %u inputs)\n", line, unsigned{real.inputCount});
        LIBERAFX_CHECK(result != Result::Ok);
    };
    const auto typeRecord = patch.typeRecord;
    const auto code = patch.instruction;
    expectRejected([&](auto& bytes) { bytes[typeRecord + 21] = 4; });                    // TYPE input count short
    expectRejected([&](auto& bytes) { bytes[typeRecord + 21] = static_cast<std::uint8_t>(real.inputCount + 1); });  // TYPE input count long
    expectRejected([&](auto& bytes) { bytes[typeRecord + 21] = 200; });                  // past kLbCustomMaxInputs
    expectRejected([&](auto& bytes) { bytes[typeRecord + 22] = real.outputCount == 1 ? 2 : 1; }); // TYPE output count
    expectRejected([&](auto& bytes) { bytes[typeRecord + 22] = 9; });                    // past kLbCustomMaxOutputs
    expectRejected([&](auto& bytes) { bytes[typeRecord + 22] = 255; });
    expectRejected([&](auto& bytes) { bytes[code + 3] = 3 + 4; });                       // operand count short
    expectRejected([&](auto& bytes) { bytes[code + 3] = 255; });                         // operand count past CODE
    expectRejected([&](auto& bytes) { put32(bytes, code + 4, 1); });                     // other node index
    expectRejected([&](auto& bytes) { put32(bytes, code + 8, 1); });                     // TYPE index past the table
    expectRejected([&](auto& bytes) { put32(bytes, code + 8, 0xffffffffu); });
    expectRejected([&](auto& bytes) { put32(bytes, code + 12, 0x7ffffff0u); });          // destination past values
    expectRejected([&](auto& bytes) { put32(bytes, code + 12, 2); });                    // destination misaligned
    expectRejected([&](auto& bytes) { put32(bytes, code + 16, 0x8000fff0u); });          // input past constants
    expectRejected([&](auto& bytes) { put32(bytes, code + 16 + (real.inputCount - 1) * 4u, 0x0000fff0u); });
    expectRejected([&](auto& bytes) { bytes[patch.nodeRecord + 8] = real.outputCount == 1 ? 2 : 1; }); // SMAP values
    expectRejected([&](auto& bytes) { bytes[patch.nodeRecord + 8] = 255; });
    expectRejected([&](auto& bytes) { bytes[patch.nodeRecord + 11] = 2; });              // branches on a Parameter node
    expectRejected([&](auto& bytes) { bytes[patch.firstValue + 5] = 8; });               // VALS type != output type
    expectRejected([&](auto& bytes) { put32(bytes, patch.firstValue + 8, 0x0000fff0u); }); // VALS offset past values
    expectRejected([&](auto& bytes) { put32(bytes, patch.firstParameter + 8, 0x0000fff0u); }); // PMAP past constants
    expectRejected([&](auto& bytes) { put32(bytes, patch.firstParameter, 7); });         // PMAP node past the program
}

// Every byte set to a few values, and every truncation: nothing may crash, and whatever loads stays in its buffers
// (loadAndRun checks the guard words; a Debug build also checks the heap).
void mutationsNeverEscapeTheirBuffers(const CustomNodeDescriptor& real)
{
    const auto good = runtime_test_fixture::customNodeProgram(real);
    auto loaded = 0u;
    for (auto offset = std::size_t{}; offset < good.size(); ++offset)
    {
        const std::uint8_t candidates[] = {0x00, 0xff, 0x7f, 0x80, static_cast<std::uint8_t>(good[offset] + 1),
                                           static_cast<std::uint8_t>(good[offset] - 1),
                                           static_cast<std::uint8_t>(good[offset] ^ 0x10)};
        for (auto value : candidates)
        {
            if (value == good[offset]) continue;
            auto bytes = good;
            bytes[offset] = value;
            if (loadAndRun(bytes) == Result::Ok) ++loaded;
        }
    }
    for (auto size = std::size_t{}; size < good.size(); ++size)
    {
        auto bytes = std::vector<std::uint8_t>(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size));
        LIBERAFX_CHECK(loadAndRun(bytes) != Result::Ok);
    }
    // Constants and ids may change freely; most other changes are refused.
    LIBERAFX_CHECK(loaded > 0);
}

// #359, #581: flag bit 0 (only a Select reads the result) is allowed and changes no value; a wrong result does not stop the
// evaluation. Every other flag is refused.
void onlyTheSelectFlagIsAllowed()
{
    auto descriptor = CustomNodeDescriptor{};
    descriptor.typeId[0] = 0x59;
    descriptor.abiVersion = 1;
    descriptor.inputCount = 1;
    descriptor.inputTypes[0] = 1;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = 1;
    descriptor.function = [](CustomNodeInvocation& call) noexcept -> Result {
        call.outputs[0] = 1.0f / call.inputs[0];
        return call.inputs[0] == 0.0f ? Result::DivideByZero : Result::Ok;
    };
    for (const auto divisor : {0.0, 2.0})
        for (const auto flags : {0u, 1u, 2u, 3u, 128u})
        {
            auto patch = ProgramLayoutPatch{};
            auto bytes = runtime_test_fixture::customNodeProgram(descriptor, [&](unsigned, unsigned) { return divisor; }, &patch);
            bytes[patch.instruction + 2] = static_cast<std::uint8_t>(flags);
            auto binding = CustomNodeBinding{};
            auto program = Program{};
            const auto loaded = Program::load(bytes.data(), bytes.size(), &descriptor, 1, &binding, 1, program);
            LIBERAFX_CHECK((loaded == Result::Ok) == (flags <= 1));
            if (loaded != Result::Ok) continue;
            alignas(64) double work[256]{};
            LIBERAFX_CHECK(program.workBytes() <= sizeof(work));
            auto instance = Instance{};
            LIBERAFX_CHECK(instance.initialize(program, work, 256) == Result::Ok);
            const auto started = instance.updateAsync(0.0, enqueue, nullptr);
            const auto status = started == Result::Ok ? instance.result() : started;
            LIBERAFX_CHECK(status == Result::Ok);
            (void)instance.deinitialize();
        }
}

// #581: a node without its memory still ends the evaluation, and says which it was.
void anErrorThatIsNoValueStops()
{
    auto descriptor = CustomNodeDescriptor{};
    descriptor.typeId[0] = 0x5a;
    descriptor.abiVersion = 1;
    descriptor.inputCount = 1;
    descriptor.inputTypes[0] = 1;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = 1;
    descriptor.function = [](CustomNodeInvocation&) noexcept -> Result { return Result::InsufficientWork; };
    const auto bytes = runtime_test_fixture::customNodeProgram(descriptor, [](unsigned, unsigned) { return 1.0; });
    auto binding = CustomNodeBinding{};
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), &descriptor, 1, &binding, 1, program) == Result::Ok);
    alignas(64) double work[256]{};
    auto instance = Instance{};
    LIBERAFX_CHECK(program.workBytes() <= sizeof(work) && instance.initialize(program, work, 256) == Result::Ok);
    const auto started = instance.updateAsync(0.0, enqueue, nullptr);
    const auto status = started == Result::Ok ? instance.result() : started;
    LIBERAFX_CHECK(status == Result::InsufficientWork && instance.failedNode(status) != Instance::kLbNoFailedNode);
    (void)instance.deinitialize();
}
} // namespace liberafx::program_layout_validation_tests

int main()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetDbgFlag(_CrtSetDbgFlag(_CRTDBG_REPORT_FLAG) | _CRTDBG_CHECK_EVERY_128_DF);
#endif
    using namespace liberafx;
    using namespace liberafx::program_layout_validation_tests;
    everyParameterBuiltinRunsInItsShape();
    onlyTheSelectFlagIsAllowed();
    anErrorThatIsNoValueStops();
    const auto* box = builtin(0, 8, 3);
    const auto* sphere = builtin(0, 7, 3);
    LIBERAFX_CHECK(box != nullptr && sphere != nullptr);
    auto count = std::size_t{};
    auto nodes = builtinNodes(count);
    const CustomNodeDescriptor* small = nullptr;
    for (auto index = std::size_t{}; index < count && small == nullptr; ++index)
        if (nodes[index].execution == CustomExecution::Parameter && nodes[index].inputCount == 2 &&
            nodes[index].outputCount == 1)
            small = &nodes[index];
    LIBERAFX_CHECK(small != nullptr);
    for (const auto* node : {box, sphere})
    {
        selfConsistentWrongShapesAreRejected(*node);
        inconsistentRecordsAreRejected(*node);
    }
    inconsistentRecordsAreRejected(*small);
    mutationsNeverEscapeTheirBuffers(*box);
    mutationsNeverEscapeTheirBuffers(*small);
    std::puts("program layout validation tests passed");
    return 0;
}
