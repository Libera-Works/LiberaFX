#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Host/LbEffectLifecycle.h"
#include "liberafx/engine/Host/LbGeneratorPool.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../../Source/Vm/LbLogicalNodes.h"


#include <array>
#include <algorithm>
#include "../TestCheck.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {

using namespace liberafx;

constexpr auto noSlot = std::uint8_t{0xff};
constexpr auto maxExactInteger = std::uint64_t{9007199254740991};
constexpr auto maxFixtureInstructions = std::size_t{10000};

struct alignas(16) StateBuffer final {
    std::array<std::byte, 64> bytes{};
    auto data() noexcept -> void* { return bytes.data(); }
    auto size() const noexcept -> std::size_t { return bytes.size(); }
};

constexpr auto compareId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x01};
constexpr auto andId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x02};
constexpr auto orId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x03};
constexpr auto signalToNumberId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x04};
constexpr auto fixtureNode(std::uint8_t number) noexcept -> std::array<std::uint8_t, 16>
{
    return {0x35, 0x10, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00,
        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, number};
}

auto findDescriptor(const std::array<std::uint8_t, 16>& typeId) -> const LogicalNodeDescriptor&
{
    auto count = std::size_t{};
    auto descriptors = logicalNodes(count);
    for (auto index = std::size_t{}; index < count; ++index)
        if (std::equal(typeId.begin(), typeId.end(), descriptors[index].typeId))
            return descriptors[index];
    LIBERAFX_CHECK(false && "logical node descriptor is missing");
    return descriptors[0];
}

auto invocationFor(const LogicalNodeDescriptor& descriptor, void* state, std::size_t stateBytes,
                   double* output, std::uint8_t inputSlot, std::uint64_t tick,
                   std::uint32_t configuration = 0) -> LogicalNodeInvocation
{
    auto invocation = LogicalNodeInvocation{};
    invocation.state = state;
    invocation.stateBytes = stateBytes;
    invocation.outputs = output;
    invocation.outputWidth = descriptor.outputWidth;
    invocation.eventTick = tick;
    invocation.signalInputSlot = inputSlot;
    invocation.configuration = configuration;
    return invocation;
}

void verifyCompareModes()
{
    auto descriptor = findDescriptor(compareId);
    LIBERAFX_CHECK(descriptor.update != nullptr && descriptor.onSignal == nullptr);
    LIBERAFX_CHECK(descriptor.inputCount == 2 && descriptor.parameterCount == 2 &&
        descriptor.outputWidth == 1 && descriptor.signalBranchCount == 1);
    alignas(16) auto inputs = std::array<double, 8>{};
    inputs[0] = 4;
    inputs[4] = 4;
    auto widths = std::array<std::uint8_t, 2>{1, 1};
    auto state = StateBuffer{};
    alignas(16) auto output = std::array<double, 4>{};
    auto invocation = invocationFor(descriptor, state.data(), state.size(), output.data(), noSlot, 1);
    invocation.inputs = inputs.data();
    invocation.inputCount = 2;
    invocation.inputWidths = widths.data();

    // Exact equality and initial true in edge mode both work on first evaluation.
    invocation.configuration = 2;
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok);
    LIBERAFX_CHECK(output[0] == 1 && invocation.emittedBranches == 1);
    descriptor.commit(invocation);
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok);
    LIBERAFX_CHECK(output[0] == 1 && invocation.emittedBranches == 0);
    descriptor.commit(invocation);

    // Every operator is a direct scalar comparison; no epsilon is introduced.
    inputs[0] = 1;
    inputs[4] = 2;
    auto operationTruth = std::array<bool, 6>{true, true, false, true, false, false};
    for (auto operation = std::uint8_t{}; operation < operationTruth.size(); ++operation)
    {
        invocation.configuration = static_cast<std::uint32_t>(operation);
        LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok);
        LIBERAFX_CHECK((output[0] == 1) == operationTruth[operation]);
        descriptor.commit(invocation);
    }

    // EachUpdate emits for every true evaluation; Edge emits only on false -> true.
    inputs[0] = 3;
    inputs[4] = 2;
    invocation.configuration = 5u | (1u << 8u);
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok && invocation.emittedBranches == 1);
    descriptor.commit(invocation);
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok && invocation.emittedBranches == 1);
    descriptor.commit(invocation);
    invocation.configuration = 5u;
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok && invocation.emittedBranches == 0);
    descriptor.commit(invocation);
    inputs[0] = 1;
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok && invocation.emittedBranches == 0);
    descriptor.commit(invocation);
    inputs[0] = 3;
    LIBERAFX_CHECK(descriptor.update(invocation) == Result::Ok && invocation.emittedBranches == 1);
    descriptor.commit(invocation);

    // A failed whole-program update must not commit an edge transition.
    auto failedState = StateBuffer{};
    alignas(16) auto failedOutput = std::array<double, 4>{};
    auto failedInvocation = invocationFor(descriptor, failedState.data(), failedState.size(),
        failedOutput.data(), noSlot, 4, 5);
    failedInvocation.inputs = inputs.data();
    failedInvocation.inputCount = 2;
    failedInvocation.inputWidths = widths.data();
    LIBERAFX_CHECK(descriptor.update(failedInvocation) == Result::Ok && failedInvocation.emittedBranches == 1);
    // Intentionally skip commit to model a later instruction failing.
    LIBERAFX_CHECK(descriptor.update(failedInvocation) == Result::Ok && failedInvocation.emittedBranches == 1);
    descriptor.commit(failedInvocation);
    LIBERAFX_CHECK(descriptor.update(failedInvocation) == Result::Ok && failedInvocation.emittedBranches == 0);
}

void verifyAndAndOr()
{
    auto andDescriptor = findDescriptor(andId);
    auto orDescriptor = findDescriptor(orId);
    auto andState = StateBuffer{};
    auto orState = StateBuffer{};
    alignas(16) auto andOutput = std::array<double, 4>{};
    alignas(16) auto orOutput = std::array<double, 4>{};
    auto andUpdate = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), noSlot, 7);
    auto orUpdate = invocationFor(orDescriptor, orState.data(), orState.size(), orOutput.data(), noSlot, 7);
    LIBERAFX_CHECK(andDescriptor.update(andUpdate) == Result::Ok);
    andDescriptor.commit(andUpdate);
    LIBERAFX_CHECK(orDescriptor.update(orUpdate) == Result::Ok);

    auto a = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), 0, 7);
    auto b = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), 1, 7);
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 0 && andOutput[0] == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 0 && andOutput[0] == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(b) == Result::Ok && b.emittedBranches == 1 && andOutput[0] == 1);
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 0 && andOutput[0] == 1);

    auto reset = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), 2, 7);
    LIBERAFX_CHECK(andDescriptor.onSignal(reset) == Result::Ok && reset.emittedBranches == 0 && andOutput[0] == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(b) == Result::Ok && b.emittedBranches == 0 &&
        andOutput[0] == 0); // Reset cannot bypass the one-emission-per-tick guard.

    // SameUpdate discards a partial slot mask at the next successful update.
    auto nextUpdate = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), noSlot, 8);
    LIBERAFX_CHECK(andDescriptor.update(nextUpdate) == Result::Ok && andOutput[0] == 0);
    andDescriptor.commit(nextUpdate);
    a.eventTick = 8;
    b.eventTick = 8;
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(b) == Result::Ok && b.emittedBranches == 1 && andOutput[0] == 1);
    auto laterUpdate = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), noSlot, 9);
    LIBERAFX_CHECK(andDescriptor.update(laterUpdate) == Result::Ok && andOutput[0] == 0);
    andDescriptor.commit(laterUpdate);
    a.eventTick = 9;
    b.eventTick = 9;
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 0);
    auto resetBeforeFire = invocationFor(andDescriptor, andState.data(), andState.size(), andOutput.data(), 2, 9);
    LIBERAFX_CHECK(andDescriptor.onSignal(resetBeforeFire) == Result::Ok && andOutput[0] == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(b) == Result::Ok && b.emittedBranches == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(b) == Result::Ok && b.emittedBranches == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok && a.emittedBranches == 1 && andOutput[0] == 1);

    // Accumulating mode keeps the first distinct slot across update ticks.
    auto accumulatedState = StateBuffer{};
    alignas(16) auto accumulatedOutput = std::array<double, 4>{};
    auto accumulatingUpdate = invocationFor(andDescriptor, accumulatedState.data(), accumulatedState.size(),
        accumulatedOutput.data(), noSlot, 1, 1);
    LIBERAFX_CHECK(andDescriptor.update(accumulatingUpdate) == Result::Ok);
    andDescriptor.commit(accumulatingUpdate);
    auto accumulatedA = invocationFor(andDescriptor, accumulatedState.data(), accumulatedState.size(),
        accumulatedOutput.data(), 0, 1, 1);
    auto accumulatedB = invocationFor(andDescriptor, accumulatedState.data(), accumulatedState.size(),
        accumulatedOutput.data(), 1, 2, 1);
    LIBERAFX_CHECK(andDescriptor.onSignal(accumulatedA) == Result::Ok && accumulatedA.emittedBranches == 0);
    LIBERAFX_CHECK(andDescriptor.onSignal(accumulatedA) == Result::Ok && accumulatedA.emittedBranches == 0);
    accumulatingUpdate.eventTick = 2;
    LIBERAFX_CHECK(andDescriptor.update(accumulatingUpdate) == Result::Ok && accumulatedOutput[0] == 0);
    andDescriptor.commit(accumulatingUpdate);
    LIBERAFX_CHECK(andDescriptor.onSignal(accumulatedB) == Result::Ok &&
        accumulatedB.emittedBranches == 1 && accumulatedOutput[0] == 1);

    auto orA = invocationFor(orDescriptor, orState.data(), orState.size(), orOutput.data(), 0, 7);
    auto orB = invocationFor(orDescriptor, orState.data(), orState.size(), orOutput.data(), 1, 7);
    auto orReset = invocationFor(orDescriptor, orState.data(), orState.size(), orOutput.data(), 2, 7);
    LIBERAFX_CHECK(orDescriptor.onSignal(orA) == Result::Ok && orA.emittedBranches == 1 && orOutput[0] == 1);
    LIBERAFX_CHECK(orDescriptor.onSignal(orB) == Result::Ok && orB.emittedBranches == 0 && orOutput[0] == 1);
    LIBERAFX_CHECK(orDescriptor.onSignal(orReset) == Result::Ok && orOutput[0] == 0);
    LIBERAFX_CHECK(orDescriptor.onSignal(orB) == Result::Ok && orB.emittedBranches == 0 && orOutput[0] == 0);

    // Caller-owned state for distinct gates cannot satisfy one another.
    auto isolatedState = StateBuffer{};
    alignas(16) auto isolatedOutput = std::array<double, 4>{};
    auto isolatedB = invocationFor(andDescriptor, isolatedState.data(), isolatedState.size(),
        isolatedOutput.data(), 1, 10);
    auto isolatedUpdate = invocationFor(andDescriptor, andState.data(), andState.size(),
        andOutput.data(), noSlot, 10);
    LIBERAFX_CHECK(andDescriptor.update(isolatedUpdate) == Result::Ok);
    andDescriptor.commit(isolatedUpdate);
    a.eventTick = 10;
    LIBERAFX_CHECK(andDescriptor.onSignal(a) == Result::Ok);
    LIBERAFX_CHECK(andDescriptor.onSignal(isolatedB) == Result::Ok && isolatedOutput[0] == 0);
}

void verifySignalToNumber()
{
    auto descriptor = findDescriptor(signalToNumberId);
    LIBERAFX_CHECK(descriptor.update != nullptr && descriptor.onSignal != nullptr);
    LIBERAFX_CHECK(descriptor.parameterCount == 1 && descriptor.signalInputCount == 2 &&
        descriptor.outputWidth == 1 && descriptor.signalBranchCount == 0);

    auto state = StateBuffer{};
    alignas(16) auto output = std::array<double, 4>{};
    auto pulseUpdate = invocationFor(descriptor, state.data(), state.size(), output.data(), noSlot, 1, 0);
    LIBERAFX_CHECK(descriptor.update(pulseUpdate) == Result::Ok && output[0] == 0);
    auto signal = invocationFor(descriptor, state.data(), state.size(), output.data(), 0, 1, 0);
    LIBERAFX_CHECK(descriptor.onSignal(signal) == Result::Ok && output[0] == 1);
    LIBERAFX_CHECK(descriptor.onSignal(signal) == Result::Ok && output[0] == 1);
    auto reset = invocationFor(descriptor, state.data(), state.size(), output.data(), 1, 1, 0);
    LIBERAFX_CHECK(descriptor.onSignal(reset) == Result::Ok && output[0] == 0);
    pulseUpdate.eventTick = 2;
    LIBERAFX_CHECK(descriptor.update(pulseUpdate) == Result::Ok && output[0] == 0);

    auto latchState = StateBuffer{};
    alignas(16) auto latchOutput = std::array<double, 4>{};
    auto latchUpdate = invocationFor(descriptor, latchState.data(), latchState.size(), latchOutput.data(), noSlot, 1, 1);
    auto latchSignal = invocationFor(descriptor, latchState.data(), latchState.size(), latchOutput.data(), 0, 1, 1);
    auto latchReset = invocationFor(descriptor, latchState.data(), latchState.size(), latchOutput.data(), 1, 2, 1);
    LIBERAFX_CHECK(descriptor.update(latchUpdate) == Result::Ok && latchOutput[0] == 0);
    LIBERAFX_CHECK(descriptor.onSignal(latchSignal) == Result::Ok && latchOutput[0] == 1);
    latchUpdate.eventTick = 2;
    LIBERAFX_CHECK(descriptor.update(latchUpdate) == Result::Ok && latchOutput[0] == 1);
    LIBERAFX_CHECK(descriptor.onSignal(latchReset) == Result::Ok && latchOutput[0] == 0);
    latchUpdate.eventTick = 3;
    LIBERAFX_CHECK(descriptor.update(latchUpdate) == Result::Ok && latchOutput[0] == 0);

    auto counterState = StateBuffer{};
    alignas(16) auto counterOutput = std::array<double, 4>{};
    auto counterUpdate = invocationFor(descriptor, counterState.data(), counterState.size(), counterOutput.data(), noSlot, 1, 2);
    auto counterSignal = invocationFor(descriptor, counterState.data(), counterState.size(), counterOutput.data(), 0, 1, 2);
    auto counterReset = invocationFor(descriptor, counterState.data(), counterState.size(), counterOutput.data(), 1, 1, 2);
    LIBERAFX_CHECK(descriptor.update(counterUpdate) == Result::Ok && counterOutput[0] == 0);
    LIBERAFX_CHECK(descriptor.onSignal(counterSignal) == Result::Ok && counterOutput[0] == 1);
    LIBERAFX_CHECK(descriptor.onSignal(counterSignal) == Result::Ok && counterOutput[0] == 2);
    counterUpdate.eventTick = 2;
    LIBERAFX_CHECK(descriptor.update(counterUpdate) == Result::Ok && counterOutput[0] == 2);
    counterReset.eventTick = 2;
    LIBERAFX_CHECK(descriptor.onSignal(counterReset) == Result::Ok && counterOutput[0] == 0);
    LIBERAFX_CHECK(descriptor.onSignal(counterSignal) == Result::Ok && counterOutput[0] == 1);

    // Exercise the precision boundary without requiring an impractical number of events.
    std::memcpy(counterState.bytes.data(), &maxExactInteger, sizeof(maxExactInteger));
    // The largest number stays, and the effect plays on (#581).
    for (auto again = 0; again < 2; ++again)
        LIBERAFX_CHECK(descriptor.onSignal(counterSignal) == Result::Ok && counterOutput[0] == static_cast<double>(maxExactInteger));
    LIBERAFX_CHECK(descriptor.onSignal(counterReset) == Result::Ok && counterOutput[0] == 0);
}

auto loadFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

auto loadProgramFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto bytes = loadFile(path);
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return std::move(package.parentBytecode);
}

auto runInline(void* context, Job job, void* jobContext) noexcept -> bool
{
    (void)context;
    job(jobContext);
    return true;
}

auto loadLogicalProgram(const std::vector<std::uint8_t>& bytes, Program& program,
                        std::vector<CustomNodeBinding>& bindings) -> Result
{
    bindings.resize(maxFixtureInstructions);
    auto result = Program::load(bytes.data(), bytes.size(), nullptr, 0,
        bindings.data(), bindings.size(), program);
    if (result != Result::Ok)
    {
        std::fprintf(stderr, "Program::load failed: Result=%d bytes=%zu bindings=%zu\n",
            static_cast<int>(result), bytes.size(), bindings.size());
        std::fflush(stderr);
        std::exit(2);
    }
    return result;
}

auto makeDefaults(const Program& program) -> std::vector<std::max_align_t>
{
    auto parameterCount = program.parameterValueCount();
    auto storageCount = std::max(std::size_t{1},
        (parameterCount * sizeof(double) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    return std::vector<std::max_align_t>(storageCount);
}

void verifyCompiledFixture(const std::filesystem::path& directory)
{
    auto bytes = loadProgramFile(directory / "logical-runtime.lfxp");
    auto bindings = std::vector<CustomNodeBinding>{};
    auto program = Program{};
    LIBERAFX_CHECK(loadLogicalProgram(bytes, program, bindings) == Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram);
    auto workWords = (program.workBytes() + sizeof(double) - 1) / sizeof(double);
    auto work = std::vector<std::max_align_t>(
        (workWords * sizeof(double) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto defaults = makeDefaults(program);
    auto instance = Instance{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()), workWords,
        reinterpret_cast<double*>(defaults.data()), program.parameterValueCount()) == Result::Ok);

    auto bindValue = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = ValueHandle{};
        LIBERAFX_CHECK(instance.bindValue(id.data(), handle) == Result::Ok);
        return handle;
    };
    auto value = [&](const ValueHandle& handle)
    {
        auto components = std::array<double, 4>{};
        LIBERAFX_CHECK(instance.value(handle, components.data()) == Result::Ok);
        return components;
    };
    auto dispatch = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = SignalHandle{};
        LIBERAFX_CHECK(instance.bindSignal(id.data(), handle) == Result::Ok);
        LIBERAFX_CHECK(instance.dispatchSignal(handle, 0, 128) == Result::Ok);
        LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    };

    // IDs are shared with Tests/LogicalSignalTests.cs and intentionally fixed so
    // this native fixture exercises compiler-produced bytecode and routes.
    constexpr auto compare = fixtureNode(1);
    constexpr auto compareCounter = fixtureNode(2);
    constexpr auto andNode = fixtureNode(3);
    constexpr auto andCounter = fixtureNode(4);
    constexpr auto andA = fixtureNode(5);
    constexpr auto andB = fixtureNode(6);
    constexpr auto andReset = fixtureNode(7);
    constexpr auto andAdd = fixtureNode(8);
    constexpr auto andVector = fixtureNode(9);
    constexpr auto orNode = fixtureNode(14);
    constexpr auto orA = fixtureNode(15);
    constexpr auto orB = fixtureNode(16);
    constexpr auto orReset = fixtureNode(17);
    constexpr auto orCounter = fixtureNode(18);
    constexpr auto accumulatingAnd = fixtureNode(19);
    constexpr auto accumulatingA = fixtureNode(20);
    constexpr auto accumulatingB = fixtureNode(21);
    constexpr auto accumulatingCounter = fixtureNode(23);
    constexpr auto pulseNode = fixtureNode(24);
    constexpr auto pulseSignal = fixtureNode(25);
    constexpr auto pulseReset = fixtureNode(26);
    constexpr auto latchNode = fixtureNode(27);
    constexpr auto latchSignal = fixtureNode(28);
    constexpr auto latchReset = fixtureNode(29);
    constexpr auto counterNode = fixtureNode(30);
    constexpr auto counterSignal = fixtureNode(31);
    constexpr auto counterReset = fixtureNode(32);
    constexpr auto eachCounter = fixtureNode(36);
    constexpr auto compareLessEqual = fixtureNode(37);
    constexpr auto compareEqual = fixtureNode(38);
    constexpr auto compareNotEqual = fixtureNode(39);
    constexpr auto compareGreaterEqual = fixtureNode(40);
    constexpr auto compareGreater = fixtureNode(41);

    auto condition = bindValue(compare);
    auto compareCount = bindValue(compareCounter);
    auto pulse = bindValue(andNode);
    auto andCount = bindValue(andCounter);
    auto addValue = bindValue(andAdd);
    auto vectorValue = bindValue(andVector);
    auto lessEqualValue = bindValue(compareLessEqual);
    auto equalValue = bindValue(compareEqual);
    auto notEqualValue = bindValue(compareNotEqual);
    auto greaterEqualValue = bindValue(compareGreaterEqual);
    auto greaterValue = bindValue(compareGreater);
    auto eachCount = bindValue(eachCounter);
    auto orPulse = bindValue(orNode);
    auto orCount = bindValue(orCounter);
    auto accumulatedPulse = bindValue(accumulatingAnd);
    auto accumulatedCount = bindValue(accumulatingCounter);
    auto pulseModeValue = bindValue(pulseNode);
    auto latchValue = bindValue(latchNode);
    auto counterValue = bindValue(counterNode);

    LIBERAFX_CHECK(instance.updateAsync(0, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.result() == Result::Ok && value(condition)[0] == 1);
    LIBERAFX_CHECK(value(lessEqualValue)[0] == 1 && value(equalValue)[0] == 1 &&
        value(notEqualValue)[0] == 1 && value(greaterEqualValue)[0] == 1 &&
        value(greaterValue)[0] == 1);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(0) == Result::InvalidArgument);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(value(compareCount)[0] == 1); // Initial true emitted in Edge mode, without a frame delay.
    LIBERAFX_CHECK(value(eachCount)[0] == 1);

    dispatch(andA);
    dispatch(andA);
    LIBERAFX_CHECK(value(pulse)[0] == 0 && value(andCount)[0] == 0);
    dispatch(andB);
    LIBERAFX_CHECK(value(pulse)[0] == 1 && value(andCount)[0] == 1);
    LIBERAFX_CHECK(value(addValue)[0] == 6);
    auto vector = value(vectorValue);
    LIBERAFX_CHECK(vector[0] == 1 && vector[1] == 1 && vector[2] == 1);
    dispatch(andB);
    LIBERAFX_CHECK(value(andCount)[0] == 1 && value(pulse)[0] == 1);
    dispatch(andReset);
    LIBERAFX_CHECK(value(pulse)[0] == 0 && value(addValue)[0] == 5);
    dispatch(andA);
    dispatch(andB);
    LIBERAFX_CHECK(value(andCount)[0] == 1 && value(pulse)[0] == 0);

    // OR coalesces both input slots to one emission for this update.
    dispatch(orA);
    dispatch(orB);
    dispatch(orA);
    LIBERAFX_CHECK(value(orPulse)[0] == 1 && value(orCount)[0] == 1);
    dispatch(orReset);
    LIBERAFX_CHECK(value(orPulse)[0] == 0 && value(orCount)[0] == 1);

    // Accumulating AND retains its first slot across a successful update.
    dispatch(accumulatingA);
    LIBERAFX_CHECK(value(accumulatedPulse)[0] == 0 && value(accumulatedCount)[0] == 0);

    // Signal To Number Pulse, Latch and Counter use ordered Reset events.
    dispatch(pulseSignal);
    dispatch(pulseSignal);
    LIBERAFX_CHECK(value(pulseModeValue)[0] == 1);
    dispatch(pulseReset);
    LIBERAFX_CHECK(value(pulseModeValue)[0] == 0);
    dispatch(latchSignal);
    LIBERAFX_CHECK(value(latchValue)[0] == 1);
    dispatch(latchReset);
    LIBERAFX_CHECK(value(latchValue)[0] == 0);
    dispatch(counterSignal);
    dispatch(counterSignal);
    LIBERAFX_CHECK(value(counterValue)[0] == 2);
    dispatch(counterReset);
    LIBERAFX_CHECK(value(counterValue)[0] == 0);
    dispatch(counterSignal);
    LIBERAFX_CHECK(value(counterValue)[0] == 1);

    auto compareInput = ParameterHandle{};
    LIBERAFX_CHECK(instance.bindParameter(fixtureNode(10).data(), 0, 0, compareInput) == Result::Ok);
    LIBERAFX_CHECK(instance.setParameter(compareInput, 3) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(2, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(value(compareCount)[0] == 1 && value(eachCount)[0] == 2);
    LIBERAFX_CHECK(value(condition)[0] == 0);
    LIBERAFX_CHECK(value(pulseModeValue)[0] == 0 && value(latchValue)[0] == 0 &&
        value(counterValue)[0] == 1);
    LIBERAFX_CHECK(value(accumulatedPulse)[0] == 0);
    LIBERAFX_CHECK(instance.setParameter(compareInput, 1) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(3, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(value(condition)[0] == 1 && value(compareCount)[0] == 2 && value(eachCount)[0] == 3);
    dispatch(accumulatingB);
    LIBERAFX_CHECK(value(accumulatedPulse)[0] == 1 && value(accumulatedCount)[0] == 1);

    // A second Instance uses independent caller-owned logical state.
    auto secondWork = std::vector<std::max_align_t>(
        (workWords * sizeof(double) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto secondDefaults = makeDefaults(program);
    auto second = Instance{};
    LIBERAFX_CHECK(second.initialize(program, reinterpret_cast<double*>(secondWork.data()), workWords,
        reinterpret_cast<double*>(secondDefaults.data()), program.parameterValueCount()) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(4, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(second.updateAsync(4, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(second.dispatchGeneratedSignals(128) == Result::Ok);
    auto firstAndA = SignalHandle{};
    auto firstAndB = SignalHandle{};
    auto secondAndA = SignalHandle{};
    auto secondAndB = SignalHandle{};
    LIBERAFX_CHECK(instance.bindSignal(andA.data(), firstAndA) == Result::Ok);
    LIBERAFX_CHECK(instance.bindSignal(andB.data(), firstAndB) == Result::Ok);
    LIBERAFX_CHECK(second.bindSignal(andA.data(), secondAndA) == Result::Ok);
    LIBERAFX_CHECK(second.bindSignal(andB.data(), secondAndB) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchSignal(firstAndA, 1, 128) == Result::Ok);
    LIBERAFX_CHECK(second.dispatchSignal(secondAndB, 1, 128) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(second.dispatchGeneratedSignals(128) == Result::Ok);
    auto secondPulseHandle = ValueHandle{};
    LIBERAFX_CHECK(second.bindValue(andNode.data(), secondPulseHandle) == Result::Ok);
    auto secondPulse = std::array<double, 4>{};
    auto firstPulse = std::array<double, 4>{};
    LIBERAFX_CHECK(instance.value(pulse, firstPulse.data()) == Result::Ok && firstPulse[0] == 0);
    LIBERAFX_CHECK(second.value(secondPulseHandle, secondPulse.data()) == Result::Ok && secondPulse[0] == 0);
    LIBERAFX_CHECK(instance.dispatchSignal(firstAndB, 1, 128) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(instance.value(pulse, firstPulse.data()) == Result::Ok && firstPulse[0] == 1);
    LIBERAFX_CHECK(second.dispatchSignal(secondAndA, 1, 128) == Result::Ok);
    LIBERAFX_CHECK(second.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(second.value(secondPulseHandle, secondPulse.data()) == Result::Ok && secondPulse[0] == 1);
}

void verifyGroupIsolationFixture(const std::filesystem::path& directory)
{
    auto bytes = loadProgramFile(directory / "logical-groups.lfxp");
    auto bindings = std::vector<CustomNodeBinding>{};
    auto program = Program{};
    LIBERAFX_CHECK(loadLogicalProgram(bytes, program, bindings) == Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram);
    auto workWords = (program.workBytes() + sizeof(double) - 1) / sizeof(double);
    auto work = std::vector<std::max_align_t>(
        (workWords * sizeof(double) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto defaults = makeDefaults(program);
    auto instance = Instance{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()), workWords,
        reinterpret_cast<double*>(defaults.data()), program.parameterValueCount()) == Result::Ok);

    auto bindValue = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = ValueHandle{};
        LIBERAFX_CHECK(instance.bindValue(id.data(), handle) == Result::Ok);
        return handle;
    };
    auto bindSignal = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = SignalHandle{};
        LIBERAFX_CHECK(instance.bindSignal(id.data(), handle) == Result::Ok);
        return handle;
    };
    auto value = [&](const ValueHandle& handle)
    {
        auto components = std::array<double, 4>{};
        LIBERAFX_CHECK(instance.value(handle, components.data()) == Result::Ok);
        return components[0];
    };
    auto dispatch = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = bindSignal(id);
        LIBERAFX_CHECK(instance.dispatchSignal(handle, 0, 128) == Result::Ok);
        LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    };

    auto groupOneCount = bindValue(fixtureNode(90));
    auto groupTwoCount = bindValue(fixtureNode(91));
    auto groupOnePulseConsumer = bindValue(fixtureNode(93));
    auto groupTwoPulseConsumer = bindValue(fixtureNode(95));
    LIBERAFX_CHECK(instance.updateAsync(0, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(value(groupOneCount) == 0 && value(groupTwoCount) == 0);
    LIBERAFX_CHECK(value(groupOnePulseConsumer) == 10 && value(groupTwoPulseConsumer) == 20);

    // Interleaving A from one Group and B from another must not satisfy either gate.
    dispatch(fixtureNode(80));
    dispatch(fixtureNode(84));
    LIBERAFX_CHECK(value(groupOneCount) == 0 && value(groupTwoCount) == 0);
    LIBERAFX_CHECK(value(groupOnePulseConsumer) == 10 && value(groupTwoPulseConsumer) == 20);

    dispatch(fixtureNode(81));
    LIBERAFX_CHECK(value(groupOneCount) == 1 && value(groupTwoCount) == 0);
    LIBERAFX_CHECK(value(groupOnePulseConsumer) == 11 && value(groupTwoPulseConsumer) == 20);
    dispatch(fixtureNode(83));
    LIBERAFX_CHECK(value(groupOneCount) == 1 && value(groupTwoCount) == 1);
    LIBERAFX_CHECK(value(groupOnePulseConsumer) == 11 && value(groupTwoPulseConsumer) == 21);

    LIBERAFX_CHECK(instance.updateAsync(1, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(value(groupOneCount) == 1 && value(groupTwoCount) == 1);
    LIBERAFX_CHECK(value(groupOnePulseConsumer) == 10 && value(groupTwoPulseConsumer) == 20);
}

void verifyGuardedLogicalFixture(const std::filesystem::path& directory)
{
    auto bytes = loadProgramFile(directory / "logical-guards.lfxp");
    auto bindings = std::vector<CustomNodeBinding>{};
    auto program = Program{};
    LIBERAFX_CHECK(loadLogicalProgram(bytes, program, bindings) == Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram);
    auto workWords = (program.workBytes() + sizeof(double) - 1) / sizeof(double);
    auto work = std::vector<std::max_align_t>(
        (workWords * sizeof(double) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto defaults = makeDefaults(program);
    auto instance = Instance{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()), workWords,
        reinterpret_cast<double*>(defaults.data()), program.parameterValueCount()) == Result::Ok);

    auto bindValue = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = ValueHandle{};
        LIBERAFX_CHECK(instance.bindValue(id.data(), handle) == Result::Ok);
        return handle;
    };
    auto readValue = [&](const ValueHandle& handle)
    {
        auto components = std::array<double, 4>{};
        LIBERAFX_CHECK(instance.value(handle, components.data()) == Result::Ok);
        return components[0];
    };
    auto bindParameter = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = ParameterHandle{};
        LIBERAFX_CHECK(instance.bindParameter(id.data(), 0, 0, handle) == Result::Ok);
        return handle;
    };
    auto dispatch = [&](const std::array<std::uint8_t, 16>& id)
    {
        auto handle = SignalHandle{};
        LIBERAFX_CHECK(instance.bindSignal(id.data(), handle) == Result::Ok);
        LIBERAFX_CHECK(instance.dispatchSignal(handle, 0, 128) == Result::Ok);
        LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    };
    auto compareCount = bindValue(fixtureNode(105));
    auto andPulse = bindValue(fixtureNode(106));
    auto andCount = bindValue(fixtureNode(110));
    auto guardedCounter = bindValue(fixtureNode(111));
    auto mode = bindParameter(fixtureNode(100));
    auto compareB = bindParameter(fixtureNode(104));

    // Enum case 1 is active. Compare, AND and their counters are guarded to case 0.
    LIBERAFX_CHECK(instance.updateAsync(0, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(readValue(compareCount) == 0 && readValue(andCount) == 0);
    dispatch(fixtureNode(107)); // Inactive AND arrivals are discarded.
    dispatch(fixtureNode(112));
    LIBERAFX_CHECK(readValue(guardedCounter) == 1);

    // Compare becomes true while inactive; its Edge history must remain untouched.
    LIBERAFX_CHECK(instance.setParameter(compareB, 2) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(1, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(readValue(compareCount) == 0);

    LIBERAFX_CHECK(instance.setParameter(mode, 0) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(2, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(readValue(compareCount) == 1); // First active true condition emits.
    dispatch(fixtureNode(108));
    LIBERAFX_CHECK(readValue(andPulse) == 0 && readValue(andCount) == 0); // Inactive A did not stick.
    dispatch(fixtureNode(107));
    LIBERAFX_CHECK(readValue(andPulse) == 1 && readValue(andCount) == 1);

    // A false condition during an inactive interval must not change Compare's
    // last committed true edge state. The reactivated true value is not a new edge.
    LIBERAFX_CHECK(instance.setParameter(mode, 1) == Result::Ok);
    LIBERAFX_CHECK(instance.setParameter(compareB, 3) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(3, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(readValue(compareCount) == 1);
    dispatch(fixtureNode(112));
    LIBERAFX_CHECK(readValue(guardedCounter) == 2);

    LIBERAFX_CHECK(instance.setParameter(mode, 0) == Result::Ok);
    LIBERAFX_CHECK(instance.setParameter(compareB, 2) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(4, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    LIBERAFX_CHECK(readValue(compareCount) == 1); // Inactive Compare did not commit false.
    dispatch(fixtureNode(112)); // Counter is now inactive and must not mutate.
    LIBERAFX_CHECK(readValue(guardedCounter) == 2);
    dispatch(fixtureNode(107)); // Accumulate A while active.
    LIBERAFX_CHECK(readValue(andPulse) == 0 && readValue(andCount) == 1);

    LIBERAFX_CHECK(instance.setParameter(mode, 1) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(5, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    dispatch(fixtureNode(108)); // B arrives while AND is inactive and is discarded.
    LIBERAFX_CHECK(readValue(andCount) == 1);

    LIBERAFX_CHECK(instance.setParameter(mode, 0) == Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(6, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    dispatch(fixtureNode(108));
    LIBERAFX_CHECK(readValue(andPulse) == 1 && readValue(andCount) == 2);
}

void verifyMatrixLateRefreshFixture(const std::filesystem::path& directory)
{
    auto bytes = loadProgramFile(directory / "logical-matrix.lfxp");
    auto bindings = std::vector<CustomNodeBinding>{};
    auto program = Program{};
    LIBERAFX_CHECK(loadLogicalProgram(bytes, program, bindings) == Result::Ok);
    auto workWords = (program.workBytes() + sizeof(double) - 1) / sizeof(double);
    auto work = std::vector<std::max_align_t>(
        (workWords * sizeof(double) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto defaults = makeDefaults(program);
    auto instance = Instance{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()), workWords,
        reinterpret_cast<double*>(defaults.data()), program.parameterValueCount()) == Result::Ok);
    auto read = [&](std::uint8_t id, std::array<double, 4>& values, std::uint8_t& width)
    {
        auto node = fixtureNode(id);
        LIBERAFX_CHECK(instance.valueComponents(node.data(), values.data(), width) == Result::Ok);
    };

    auto counter = std::array<double, 4>{};
    auto position = std::array<double, 4>{};
    auto counterWidth = std::uint8_t{};
    auto positionWidth = std::uint8_t{};
    LIBERAFX_CHECK(instance.updateAsync(0, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    read(233, counter, counterWidth);
    read(234, position, positionWidth);
    LIBERAFX_CHECK(counterWidth == 1 && counter[0] == 1);
    LIBERAFX_CHECK(positionWidth == 3 && position[0] == 1);

    // The Transform the draw's matrix comes from takes its position from this vector; both values must be visible in
    // their update tick.
    LIBERAFX_CHECK(instance.updateAsync(1, runInline, nullptr) == Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(128) == Result::Ok);
    read(233, counter, counterWidth);
    read(234, position, positionWidth);
    LIBERAFX_CHECK(counterWidth == 1 && counter[0] == 2);
    LIBERAFX_CHECK(positionWidth == 3 && position[0] == 2);
}

// #144: matrix nodes are VM instructions now, so there is no builtin matrix descriptor a registry could shadow.

void verifyHostIntegrationFixture(const std::filesystem::path& directory)
{
    auto bytes = loadProgramFile(directory / "logical-host.lfxp");
    auto bindings = std::vector<CustomNodeBinding>{};
    auto program = Program{};
    LIBERAFX_CHECK(loadLogicalProgram(bytes, program, bindings) == Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram);

    auto initialize = [&](Instance& instance, std::vector<std::max_align_t>& work,
                          std::vector<std::max_align_t>& defaults)
    {
        auto workWords = (program.workBytes() + sizeof(double) - 1) / sizeof(double);
        work.resize((workWords * sizeof(double) + sizeof(std::max_align_t) - 1) /
            sizeof(std::max_align_t));
        defaults = makeDefaults(program);
        LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()), workWords,
            reinterpret_cast<double*>(defaults.data()), program.parameterValueCount()) == Result::Ok);
    };
    auto readValue = [](Instance& instance, std::uint8_t id)
    {
        auto node = fixtureNode(id);
        auto value = 0.0;
        LIBERAFX_CHECK(instance.value(node.data(), value) == Result::Ok);
        return value;
    };

    // NamedIo automatically drains generated events before publishing outputs.
    {
        auto instance = Instance{};
        auto work = std::vector<std::max_align_t>{};
        auto defaults = std::vector<std::max_align_t>{};
        initialize(instance, work, defaults);
        auto ports = std::array<NamedIoPort, 7>{};
        auto setPort = [&](std::size_t index, const char* name, NamedIoKind kind,
                           std::uint8_t id, std::uint8_t width)
        {
            ports[index].name = name;
            ports[index].kind = kind;
            ports[index].width = width;
            auto node = fixtureNode(id);
            std::copy(node.begin(), node.end(), ports[index].nodeId);
        };
        setPort(0, "Threshold", NamedIoKind::InputProperty, 210, 1);
        setPort(1, "Manual", NamedIoKind::InputSignal, 217, 0);
        setPort(2, "StartCount", NamedIoKind::OutputProperty, 221, 1);
        setPort(3, "UpdateCount", NamedIoKind::OutputProperty, 222, 1);
        setPort(4, "ManualCount", NamedIoKind::OutputProperty, 223, 1);
        setPort(5, "StartAdd", NamedIoKind::OutputProperty, 224, 1);
        setPort(6, "UpdateAdd", NamedIoKind::OutputProperty, 225, 1);
        auto io = std::unique_ptr<NamedIo>{};
        LIBERAFX_CHECK(NamedIo::create(instance, ports.data(), ports.size(), 32, io) == Result::Ok);
        auto latest = std::array<double, 5>{};
        auto drain = [&]()
        {
            auto event = NamedIoEvent{};
            while (io->popEvent(event))
            {
                if (event.kind != NamedIoKind::OutputProperty) continue;
                auto name = io->portName(event.portIndex);
                LIBERAFX_CHECK(name != nullptr);
                if (std::strcmp(name, "StartCount") == 0) latest[0] = event.values[0];
                else if (std::strcmp(name, "UpdateCount") == 0) latest[1] = event.values[0];
                else if (std::strcmp(name, "ManualCount") == 0) latest[2] = event.values[0];
                else if (std::strcmp(name, "StartAdd") == 0) latest[3] = event.values[0];
                else if (std::strcmp(name, "UpdateAdd") == 0) latest[4] = event.values[0];
            }
        };
        LIBERAFX_CHECK(io->start(0, nullptr, 128) == Result::Ok);
        drain();
        LIBERAFX_CHECK(latest[0] == 1 && latest[1] == 0 && latest[2] == 0 &&
            latest[3] == 1 && latest[4] == 5);
        LIBERAFX_CHECK(io->fireSignal("Manual", 0, 128) == Result::Ok);
        drain();
        LIBERAFX_CHECK(latest[2] == 1 && latest[3] == 2);
        auto threshold = 2.0;
        LIBERAFX_CHECK(io->setProperty("Threshold", &threshold, 1) == Result::Ok);
        LIBERAFX_CHECK(io->update(1) == Result::Ok);
        drain();
        LIBERAFX_CHECK(latest[0] == 1 && latest[1] == 1 && latest[2] == 1 &&
            latest[3] == 1 && latest[4] == 6);
    }

    // Direct EffectLifecycle calls have the same automatic flush boundary.
    {
        auto instance = Instance{};
        auto work = std::vector<std::max_align_t>{};
        auto defaults = std::vector<std::max_align_t>{};
        initialize(instance, work, defaults);
        auto thresholdNode = fixtureNode(210);
        auto threshold = ParameterHandle{};
        LIBERAFX_CHECK(instance.bindParameter(thresholdNode.data(), 0, 0, threshold) == Result::Ok);
        auto lifecycle = EffectLifecycle(instance);
        auto sample = LifetimeSample{};
        LIBERAFX_CHECK(lifecycle.start(Lifetime::infinite(), nullptr, 128, sample) == Result::Ok);
        LIBERAFX_CHECK(readValue(instance, 207) == 1 && readValue(instance, 215) == 0);
        LIBERAFX_CHECK(readValue(instance, 219) == 1 && readValue(instance, 220) == 5);
        LIBERAFX_CHECK(instance.setParameter(threshold, 2) == Result::Ok);
        LIBERAFX_CHECK(lifecycle.advance(1, sample) == Result::Ok);
        LIBERAFX_CHECK(readValue(instance, 207) == 1 && readValue(instance, 215) == 1);
        LIBERAFX_CHECK(readValue(instance, 219) == 0 && readValue(instance, 220) == 6);
    }

    // GeneratorPool's emitted Signal timestamps use start + local age; no
    // external dispatch call is made between start/evaluate and the assertions.
    {
        auto container = fixtureNode(250);
        auto pool = std::unique_ptr<GeneratorPool>{};
        LIBERAFX_CHECK(GeneratorPool::create(program, container.data(), 1, 1u << 20u, 32, pool) == Result::Ok);
        auto lifecycle = GeneratorLifecycle{};
        lifecycle.instructionBudget = 128;
        LIBERAFX_CHECK(pool->configureLifecycle(lifecycle) == Result::Ok);
        auto outputIds = std::array<std::uint8_t, 2 * 16>{};
        auto outputNodes = std::array<std::array<std::uint8_t, 16>, 2>{
            fixtureNode(207), fixtureNode(215)};
        for (auto index = std::size_t{}; index < outputNodes.size(); ++index)
            std::copy(outputNodes[index].begin(), outputNodes[index].end(), outputIds.begin() + index * 16);
        LIBERAFX_CHECK(pool->setSignalOutputs(outputIds.data(), outputNodes.size()) == Result::Ok);
        auto instanceId = GeneratorInstanceId{};
        LIBERAFX_CHECK(pool->spawn(10, nullptr, 0, instanceId) == Result::Ok);
        LIBERAFX_CHECK(pool->start(instanceId) == Result::Ok);
        auto event = GeneratorSignalEvent{};
        auto startEvents = std::array<std::array<std::uint8_t, 16>, 1>{};
        for (auto index = std::size_t{}; index < startEvents.size(); ++index)
        {
            LIBERAFX_CHECK(pool->popSignalEvent(event));
            std::copy(std::begin(event.nodeId), std::end(event.nodeId), startEvents[index].begin());
            LIBERAFX_CHECK(event.time == 10 && event.instanceId == instanceId);
        }
        LIBERAFX_CHECK((startEvents == std::array<std::array<std::uint8_t, 16>, 1>{
            fixtureNode(207)}));
        auto output = std::array<double, 4>{};
        auto width = std::uint8_t{};
        auto startAdd = fixtureNode(219);
        auto updateAdd = fixtureNode(220);
        LIBERAFX_CHECK(pool->value(instanceId, startAdd.data(), output.data(), width) == Result::Ok &&
            width == 1 && output[0] == 1);
        LIBERAFX_CHECK(pool->value(instanceId, updateAdd.data(), output.data(), width) == Result::Ok &&
            width == 1 && output[0] == 5);

        auto liveThreshold = GeneratorCapture{};
        auto thresholdNode = fixtureNode(210);
        std::copy(thresholdNode.begin(), thresholdNode.end(), liveThreshold.nodeId);
        liveThreshold.value = 2;
        LIBERAFX_CHECK(pool->setLive(instanceId, &liveThreshold, 1) == Result::Ok);
        LIBERAFX_CHECK(pool->evaluate(instanceId, 13) == Result::Ok);
        auto updateEvents = std::array<std::array<std::uint8_t, 16>, 1>{};
        for (auto index = std::size_t{}; index < updateEvents.size(); ++index)
        {
            LIBERAFX_CHECK(pool->popSignalEvent(event));
            std::copy(std::begin(event.nodeId), std::end(event.nodeId), updateEvents[index].begin());
            LIBERAFX_CHECK(event.time == 13 && event.instanceId == instanceId);
        }
        LIBERAFX_CHECK((updateEvents == std::array<std::array<std::uint8_t, 16>, 1>{
            fixtureNode(215)}));
        LIBERAFX_CHECK(pool->value(instanceId, updateAdd.data(), output.data(), width) == Result::Ok &&
            width == 1 && output[0] == 6);
        auto age = 0.0;
        LIBERAFX_CHECK(pool->elapsed(instanceId, age) == Result::Ok && age == 3);
    }
}

void verifyEmissionBurst()
{
    auto id = signalToNumberId;
    id[15] = 8;
    const auto& descriptor = findDescriptor(id);
    auto state = StateBuffer{};
    auto outputs = std::array<double, 4>{};
    auto inputs = std::array<double, 4>{3, 0, 0, 0};
    const auto widths = std::array<std::uint8_t, 1>{1};
    auto call = invocationFor(descriptor, state.data(), state.size(), outputs.data(), 0, 1);
    call.inputs = inputs.data(); call.inputCount = 1; call.inputWidths = widths.data();
    LIBERAFX_CHECK(descriptor.onSignal(call) == Result::Ok && outputs[0] == 3);
    inputs[0] = 8;
    LIBERAFX_CHECK(descriptor.onSignal(call) == Result::Ok && outputs[0] == 11);
    LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && outputs[0] == 11);
    inputs[0] = -1; // #581: 0, rounded down, and a note
    LIBERAFX_CHECK(descriptor.onSignal(call) == Result::ValueReplaced && outputs[0] == 11);
    inputs[0] = 1.5;
    LIBERAFX_CHECK(descriptor.onSignal(call) == Result::ValueReplaced && outputs[0] == 12);
    LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && outputs[0] == 12);
    state = {};
    LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && outputs[0] == 0);
}

// #581: a clock whose loops have no length, or too little to count them, stands still at 0 and tells it. The effect goes on.
void verifyLoopWithoutLength()
{
    auto count = std::size_t{};
    const auto* const nodes = logicalNodes(count);
    const auto* const loop = std::find_if(nodes, nodes + count,
        [](const auto& item) { return item.inputCount == 4 && item.outputWidth == 4 && item.signalBranchCount == 3; });
    LIBERAFX_CHECK(loop != nodes + count);
    const auto widths = std::array<std::uint8_t, 4>{1, 1, 1, 1};
    alignas(16) auto state = std::array<std::byte, 1024>{};
    auto inputs = std::array<double, 16>{};
    auto outputs = std::array<double, 4>{};
    LIBERAFX_CHECK(loop->stateBytes <= state.size());
    auto call = invocationFor(*loop, state.data(), state.size(), outputs.data(), noSlot, 0);
    call.inputs = inputs.data(); call.inputCount = 4; call.inputWidths = widths.data();
    const auto step = [&](double time) {
        inputs[0] = time;
        call.note = nullptr;
        ++call.eventTick;
        const auto result = loop->update(call);
        loop->commit(call);
        return result;
    };
    const auto start = [&](double length, double loops, double bounded) {
        state = {};
        inputs[4] = length; inputs[8] = loops; inputs[12] = bounded;
    };
    const auto still = [&] { return outputs == std::array<double, 4>{} && call.emittedBranches == 0 && call.note != nullptr; };
    start(0, 0, 0);
    for (const auto time : {0.0, 0.5, 100.0, 0.25}) // the last one: rewound
        LIBERAFX_CHECK(step(time) == Result::ValueReplaced && still());
    call.signalInputSlot = 1; // Reset
    LIBERAFX_CHECK(loop->onSignal(call) == Result::ValueReplaced && still());
    call.signalInputSlot = 0; // Arm next boundary: there is none
    LIBERAFX_CHECK(loop->onSignal(call) == Result::ValueReplaced && still());
    call.signalInputSlot = noSlot;
    LIBERAFX_CHECK(step(200) == Result::ValueReplaced && still());
    // Reset with a length again: it runs.
    inputs[4] = 2;
    call.signalInputSlot = 1;
    call.note = nullptr;
    LIBERAFX_CHECK(loop->onSignal(call) == Result::Ok);
    call.signalInputSlot = noSlot;
    LIBERAFX_CHECK(step(205) == Result::Ok && outputs[0] == 1 && outputs[1] == 2 && call.note == nullptr);
    // More loops than 2^53, below and above what 64 bits count.
    for (const auto length : {1e-20, 1e-17})
    {
        start(length, 0, 0);
        LIBERAFX_CHECK(step(0) == Result::Ok);
        LIBERAFX_CHECK(step(1) == Result::ValueReplaced && still());
        LIBERAFX_CHECK(step(2) == Result::ValueReplaced && still());
    }
    start(1e-12, 0, 0);
    LIBERAFX_CHECK(step(0) == Result::Ok && step(1) == Result::Ok && outputs[2] > 9e11 && call.note == nullptr);
    // With a number of loops, a length of 0 is a clock that is complete at once, as before.
    start(0, 3, 1);
    LIBERAFX_CHECK(step(0) == Result::Ok && outputs[2] == 3 && outputs[3] == 1);
}

void verifyTemporalSnapshots()
{
    for (auto lane = 1u; lane <= 5; ++lane)
    {
        auto id = signalToNumberId; id[15] = static_cast<std::uint8_t>(8 + lane);
        const auto& descriptor = findDescriptor(id);
        alignas(16) auto state = std::array<std::byte, 256>{};
        LIBERAFX_CHECK(descriptor.stateBytes <= state.size());
        auto input = std::array<double, 4>{2, 3, 4, 5};
        auto output = std::array<double, 4>{};
        auto width = descriptor.outputWidth;
        auto call = invocationFor(descriptor, state.data(), state.size(), output.data(), noSlot, 1);
        call.inputs = input.data(); call.inputCount = descriptor.inputCount; call.inputWidths = &width;
        LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == (lane == 5 ? 0 : 2));
        descriptor.commit(call);
        input[0] = 8;
        // Re-evaluating the same simulation step freezes both history and the current snapshot.
        LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == (lane == 5 ? 0 : 2));
        descriptor.commit(call);
        call.stepTime = 1;
        LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == (lane == 5 ? 1 : 2));
        // An abandoned numeric pass must not advance the history.
        input[0] = 9;
        LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == (lane == 5 ? 1 : 2));
        descriptor.commit(call);
        call.stepTime = 2;
        LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == (lane == 5 ? 1 : 9));
        descriptor.commit(call);
        call.signalInputSlot = 0; input[0] = 12;
        LIBERAFX_CHECK(descriptor.onSignal(call) == Result::Ok && output[0] == (lane == 5 ? 0 : 12));
        LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == (lane == 5 ? 0 : 12));
        if (lane != 5)
        {
            call.configuration = 1; call.stepTime = 3; input[0] = 24;
            LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == 24);
            descriptor.commit(call); input[0] = 48;
            LIBERAFX_CHECK(descriptor.update(call) == Result::Ok && output[0] == 24);
            call.stepTime = 2;
            LIBERAFX_CHECK(descriptor.update(call) == Result::InvalidArgument);
        }
    }
}

// #359: a variable's value holds for a whole step; a Set changes the next one, and of two Sets the later one counts.
void verifyVariables()
{
    auto id = signalToNumberId; id[14] = 1; id[15] = 0x33;
    const auto& value = findDescriptor(id);
    id[15] = 0x34;
    const auto& set = findDescriptor(id);
    alignas(16) auto state = std::array<std::byte, 256>{};
    LIBERAFX_CHECK(value.stateBytes <= state.size() && set.stateBytes == 0);
    auto initial = std::array<double, 4>{2, 3, 4, 5};
    auto output = std::array<double, 4>{};
    const auto widths = std::array<std::uint8_t, 2>{4, 4};
    auto read = invocationFor(value, state.data(), state.size(), output.data(), noSlot, 0);
    read.inputs = initial.data(); read.inputCount = 1; read.inputWidths = widths.data(); read.outputWidth = 4;
    auto input = std::array<double, 8>{};
    auto done = 1.0;
    auto write = invocationFor(set, nullptr, 0, &done, 0, 1);
    write.inputs = input.data(); write.inputCount = 2; write.inputWidths = widths.data();
    write.targetState = state.data(); write.targetStateBytes = state.size();
    const auto step = [&](double time) {
        read.stepTime = time;
        LIBERAFX_CHECK(value.update(read) == Result::Ok);
        value.commit(read);
        return output;
    };
    const auto fire = [&](double x) {
        input = {x, x + 1, x + 2, x + 3};
        LIBERAFX_CHECK(set.onSignal(write) == Result::Ok && write.emittedBranches == 1);
    };
    LIBERAFX_CHECK(step(0) == initial);
    fire(7); fire(10);
    LIBERAFX_CHECK(step(0) == initial);
    read.stepTime = 1; // a step that is evaluated and thrown away changes nothing
    LIBERAFX_CHECK(value.update(read) == Result::Ok && output[0] == 10);
    LIBERAFX_CHECK(step(0) == initial);
    LIBERAFX_CHECK((step(1) == std::array<double, 4>{10, 11, 12, 13}));
    LIBERAFX_CHECK((step(2) == std::array<double, 4>{10, 11, 12, 13}));
    input[2] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(set.onSignal(write) == Result::NonFinite);
    LIBERAFX_CHECK((step(3) == std::array<double, 4>{10, 11, 12, 13}));
    write.targetState = nullptr;
    LIBERAFX_CHECK(set.onSignal(write) == Result::InvalidArgument);
}

void verifyEmitterContext(const std::filesystem::path& directory)
{
    for (const auto* name : {"CpuFountain", "GpuCurl100k"})
    {
        const auto bytes = loadFile(directory / (std::string(name) + "-context.lfxp"));
        const auto ids = loadFile(directory / (std::string(name) + "-context.ids"));
        LIBERAFX_CHECK(ids.size() == 80);
        auto package = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
        auto host = std::unique_ptr<SpawnableHost>{};
        const auto created = SpawnableHost::create(std::move(package), {}, host);
        if (created != Result::Ok) std::fprintf(stderr, "%s context create: %d\n", name, int(created));
        LIBERAFX_CHECK(created == Result::Ok);
        auto read = [&](int index) {
            auto values = std::array<double, 4>{}; auto width = std::uint8_t{};
            LIBERAFX_CHECK(host->rootValue(ids.data() + index * 16, values.data(), width) == Result::Ok);
            LIBERAFX_CHECK(width == (index >= 3 ? 3 : 1)); return values[0];
        };
        auto advance = [&](double time, double delta, double position, double before, double dt, double frozen) {
            auto matrix = std::array<double, 16>{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
            matrix[3] = position;
            LIBERAFX_CHECK(host->setOwnerMatrix(matrix.data(), matrix.size()) == Result::Ok);
            const auto result = host->advance(time, delta);
            if (result != Result::Ok) std::fprintf(stderr, "%s context advance: %d\n", name, int(result));
            LIBERAFX_CHECK(result == Result::Ok);
            // #144: matrices inside the effect are relative to its origin, which the first owner fixes.
            double origin[3] = {};
            LIBERAFX_CHECK(host->origin(origin) == Result::Ok && origin[0] == 10);
            LIBERAFX_CHECK(read(0) == time && read(1) == time - dt && read(2) == dt);
            if (read(3) + 10 != frozen || read(4) + 10 != before) std::fprintf(stderr, "%s context matrix: %g %g expected %g %g\n", name, read(3), read(4), frozen, before);
            LIBERAFX_CHECK(read(3) + 10 == frozen && read(4) + 10 == before);
        };
        advance(0, 0, 10, 10, 0, 10);
        advance(0.5, 0.5, 20, 10, 0.5, 20);
        advance(0.5, 0, 30, 10, 0.5, 20);
        advance(1, 0.5, 40, 20, 0.5, 40);
        LIBERAFX_CHECK(host->fireGameSignal("Reset") == Result::Ok);
        LIBERAFX_CHECK(read(1) == 1 && read(2) == 0 && read(3) == 30 && read(4) == 30);
        advance(1.5, 0.5, 50, 40, 0.5, 50);
    }
    std::puts("Emitter context: CPU/GPU host matrices, previous time, same-step snapshots and reset passed.");
}

void verifyEmissionPackages(const std::filesystem::path& directory)
{
    for (const auto* name : {"CpuFountain", "GpuCurl100k"})
    {
        const auto bytes = loadFile(directory / (std::string(name) + ".lfxp"));
        const auto ids = loadFile(directory / (std::string(name) + ".ids"));
        LIBERAFX_CHECK(ids.size() == 32);
        auto package = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
        auto host = std::unique_ptr<SpawnableHost>{};
        const auto created = SpawnableHost::create(std::move(package), {}, host);
        if (created != Result::Ok) std::fprintf(stderr, "%s create: %d\n", name, int(created));
        LIBERAFX_CHECK(created == Result::Ok);
        auto previous = 0.0;
        for (const auto time : {0.0, 0.5, 0.5, 1.0})
        {
            const auto result = host->advance(time, time - previous);
            if (result != Result::Ok) std::fprintf(stderr, "%s advance(%g): %d\n", name, time, int(result));
            LIBERAFX_CHECK(result == Result::Ok);
            auto output = std::array<double, 4>{};
            auto width = std::uint8_t{};
            LIBERAFX_CHECK(host->rootValue(ids.data() + 16, output.data(), width) == Result::Ok);
            if (output[0] != 2 + time * 4) std::fprintf(stderr, "%s at %g total %g\n", name, time, output[0]);
            LIBERAFX_CHECK(width == 1 && output[0] == 2 + time * 4);
            if (std::string(name) == "CpuFountain" && time == 0)
            {
                auto count = std::size_t{};
                LIBERAFX_CHECK(host->cpuParticleCount(ids.data(), count) == Result::Ok && count == 2);
            }
            previous = time;
        }
    }
    {
        const auto bytes = loadFile(directory / "initial-only.lfxp");
        const auto ids = loadFile(directory / "CpuFountain.ids");
        auto package = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
        auto host = std::unique_ptr<SpawnableHost>{};
        LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
        LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok);
        auto count = std::size_t{};
        LIBERAFX_CHECK(host->cpuParticleCount(ids.data(), count) == Result::Ok && count == 2);
        LIBERAFX_CHECK(host->advance(100, 100) == Result::Ok);
        LIBERAFX_CHECK(host->rootFinished());
    }
    std::puts("Emission packages: CPU births and CPU/GPU host emission totals passed.");
}

void verifyLogicalPackage(const std::filesystem::path& path)
{
    auto bytes = loadFile(path);
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    package.autoDestroyWhenIdle = false; // The fixture is a bare program: it names no draw that would keep it alive.
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    auto positionId = fixtureNode(234);
    auto previous = 0.0;
    auto count = 0.0;
    for (auto time : {0.0, 0.5, 2.0})
    {
        LIBERAFX_CHECK(host->advance(time, time - previous) == Result::Ok);
        auto position = std::array<double, 4>{};
        auto width = std::uint8_t{};
        LIBERAFX_CHECK(host->rootValue(positionId.data(), position.data(), width) == Result::Ok);
        ++count;
        LIBERAFX_CHECK(width == 3 && position[0] == count && position[1] == count && position[2] == count);
        LIBERAFX_CHECK(!host->rootFinished());
        previous = time;
    }
}

}

int main(int argc, char** argv)
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    verifyCompareModes();
    verifyAndAndOr();
    verifySignalToNumber();
    verifyEmissionBurst();
    verifyLoopWithoutLength();
    verifyTemporalSnapshots();
    verifyVariables();
    if (argc == 3 && std::string(argv[1]) == "--emission")
    {
        verifyEmissionPackages(std::filesystem::path(argv[2]));
        verifyEmitterContext(std::filesystem::path(argv[2]));
        return 0;
    }
    if (argc > 1)
    {
        auto directory = std::filesystem::path(argv[1]);
        verifyCompiledFixture(directory);
        verifyGroupIsolationFixture(directory);
        verifyGuardedLogicalFixture(directory);
        verifyMatrixLateRefreshFixture(directory);
        verifyHostIntegrationFixture(directory);
    }
    if (argc > 2) verifyLogicalPackage(argv[2]);
}
