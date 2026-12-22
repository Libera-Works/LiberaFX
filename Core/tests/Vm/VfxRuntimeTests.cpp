#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "ProgramFixture.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Host/LbProfileRecorder.h"

#include "../TestCheck.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <thread>
#include <vector>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif

namespace {

struct Queue {
    liberafx::Job job = nullptr;
    void* data = nullptr;
};

auto enqueue(void* context, liberafx::Job job, void* data) noexcept -> bool
{
    auto queue = static_cast<Queue*>(context);
    if (queue->job != nullptr) return false;
    queue->job = job;
    queue->data = data;
    return true;
}

void run(Queue& queue)
{
    auto job = queue.job;
    auto data = queue.data;
    queue = {};
    LIBERAFX_CHECK(job != nullptr);
    job(data);
}

void write32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
{
    for (auto index = 0u; index < 4; ++index)
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
}

void write16(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint16_t value)
{
    bytes[offset] = static_cast<std::uint8_t>(value);
    bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void writeDouble(std::vector<std::uint8_t>& bytes, std::size_t offset, double value)
{
    auto bits = std::uint64_t{};
    std::memcpy(&bits, &value, sizeof(value));
    for (auto index = 0u; index < 8; ++index)
        bytes[offset + index] = static_cast<std::uint8_t>(bits >> (index * 8));
}

auto curveFixture(std::uint8_t interpolation) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + 256 + 2 * 40);
    std::memcpy(bytes.data(), "LFXB", 4);
    write16(bytes, 4, 4);
    bytes[6] = 1;
    write32(bytes, 8, 1);
    write16(bytes, 12, 256);
    auto instruction = std::size_t{16};
    bytes[instruction + 15] = 1;
    bytes[instruction + 16] = 42;
    bytes[instruction + 17] = 1;
    write32(bytes, instruction + 24, 0xffffffffu);
    write32(bytes, instruction + 28, 0xffffffffu);
    write32(bytes, instruction + 224, 0);
    write32(bytes, instruction + 228, 2);
    auto first = std::size_t{272};
    writeDouble(bytes, first, 0);
    writeDouble(bytes, first + 8, 0);
    writeDouble(bytes, first + 24, 2);
    bytes[first + 32] = interpolation;
    auto second = first + 40;
    writeDouble(bytes, second, 1);
    writeDouble(bytes, second + 8, 1);
    return runtime_test_fixture::promoteSimpleProgram(bytes);
}

void verifyCurve(std::uint8_t interpolation, double time, double expected)
{
    auto bytes = curveFixture(interpolation);
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram && program.nodeCount() == 1 &&
           program.workBytes() >= 4 * sizeof(double) && program.workAlignment() == 16);
    alignas(16) auto work = std::array<double, 128>{};
    auto defaults = std::array<double, 16>{};
    auto instance = liberafx::Instance{};
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) ==
           liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(time, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    auto value = double{};
    LIBERAFX_CHECK(instance.value(runtime_test_fixture::nodeIdAt(bytes, 0), value) == liberafx::Result::Ok);
    LIBERAFX_CHECK(std::abs(value - expected) < 1e-12);
}

void verifyCurveOverrides()
{
    auto bytes = curveFixture(1);
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), program) == liberafx::Result::Ok);
    auto first = liberafx::Instance{};
    auto second = liberafx::Instance{};
    alignas(16) auto firstWork = std::array<double, 128>{};
    alignas(16) auto secondWork = std::array<double, 128>{};
    LIBERAFX_CHECK(first.initialize(program, firstWork.data(), firstWork.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(second.initialize(program, secondWork.data(), secondWork.size()) == liberafx::Result::Ok);
    auto index = std::uint32_t{};
    LIBERAFX_CHECK(liberafx::Instance::findCurve(program, runtime_test_fixture::nodeIdAt(bytes, 0), index) == liberafx::Result::Ok);
    auto keys = std::array<liberafx::CurveKey, 2>{{{0, 10, 0, 0, 1}, {1, 20, 0, 0, 1}}};
    auto view = liberafx::CurveOverrideView{index, keys.data(), keys.size()};
    LIBERAFX_CHECK(first.setCurveOverrides(&view, 1) == liberafx::Result::Ok);
    auto queue = Queue{};
    LIBERAFX_CHECK(first.updateAsync(0.5, enqueue, &queue) == liberafx::Result::Ok);
    LIBERAFX_CHECK(first.setCurveOverrides(nullptr, 0) == liberafx::Result::Busy);
    run(queue);
    auto result = double{};
    LIBERAFX_CHECK(first.value(runtime_test_fixture::nodeIdAt(bytes, 0), result) == liberafx::Result::Ok && result == 15);
    LIBERAFX_CHECK(second.updateAsync(0.5, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(second.value(runtime_test_fixture::nodeIdAt(bytes, 0), result) == liberafx::Result::Ok && result == 0.5);
    auto invalid = keys;
    invalid[1].time = 0;
    auto bad = liberafx::CurveOverrideView{index, invalid.data(), invalid.size()};
    LIBERAFX_CHECK(first.setCurveOverrides(&bad, 1) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(first.setCurveOverrides(nullptr, 0) == liberafx::Result::Ok);
    LIBERAFX_CHECK(first.updateAsync(0.5, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(first.value(runtime_test_fixture::nodeIdAt(bytes, 0), result) == liberafx::Result::Ok && result == 0.5);
}

void verifyCurveBytecode()
{
    verifyCurveOverrides();
    verifyCurve(0, 0.5, 0);
    verifyCurve(1, 0.25, 0.25);
    verifyCurve(2, 0.5, 0.75);
    verifyCurve(1, -1, 0);
    verifyCurve(1, 2, 1);

    auto bytes = curveFixture(1);
    auto program = liberafx::Program{};
    auto malformed = bytes;
    const auto code = runtime_test_fixture::blockPayloadOffset(bytes, "CODE");
    const auto curves = runtime_test_fixture::blockPayloadOffset(bytes, "CURV");
    write32(malformed, code + 20, 3); // Curve key count past the CURV block.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) ==
           liberafx::Result::InvalidBinary);
    malformed = bytes;
    writeDouble(malformed, curves + 40, -1);
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) ==
           liberafx::Result::InvalidBinary);
    malformed = bytes;
    malformed[curves + 32] = 3;
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) ==
           liberafx::Result::InvalidBinary);
}

auto legacyFixture() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(12 + 44 * 3);
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 1;
    bytes[6] = 1;
    write32(bytes, 8, 3);
    for (auto index = 0u; index < 3; ++index)
    {
        auto offset = 12 + index * 44;
        bytes[offset + 15] = static_cast<std::uint8_t>(index + 1);
        bytes[offset + 16] = static_cast<std::uint8_t>(index + 1);
        write32(bytes, offset + 20, 0xffffffffu);
        write32(bytes, offset + 24, 0xffffffffu);
    }
    writeDouble(bytes, 12 + 28, 3);
    write32(bytes, 12 + 2 * 44 + 20, 0);
    write32(bytes, 12 + 2 * 44 + 24, 1);
    return bytes;
}

auto fixture() -> std::vector<std::uint8_t>
{
    return runtime_test_fixture::promoteSimpleProgram(legacyFixture());
}

void verify(const std::vector<std::uint8_t>& bytes)
{
    auto shiftedBytes = std::vector<std::uint8_t>(bytes.size() + 1);
    std::memcpy(shiftedBytes.data() + 1, bytes.data(), bytes.size());
    auto shiftedProgram = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(shiftedBytes.data() + 1, bytes.size(), shiftedProgram) ==
           liberafx::Result::Ok);
    auto required = (shiftedProgram.workBytes() + sizeof(double) - 1) / sizeof(double);
    LIBERAFX_CHECK(required <= 256 && shiftedProgram.workAlignment() <= 16);

    alignas(16) auto misalignedWorkStorage = std::array<std::uint8_t, 2049>{};
    misalignedWorkStorage.fill(0xa5);
    auto misalignedWork = reinterpret_cast<double*>(misalignedWorkStorage.data() + 1);
    auto shiftedInstance = liberafx::Instance{};
    LIBERAFX_CHECK(shiftedInstance.initialize(shiftedProgram, misalignedWork, required) ==
           liberafx::Result::InvalidArgument);
    for (auto byte : misalignedWorkStorage) LIBERAFX_CHECK(byte == 0xa5);
    alignas(16) auto alignedWork = std::array<double, 256>{};
    alignas(16) auto misalignedDefaultsStorage = std::array<std::uint8_t, 385>{};
    misalignedDefaultsStorage.fill(0x5a);
    auto misalignedDefaults = reinterpret_cast<double*>(misalignedDefaultsStorage.data() + 1);
    LIBERAFX_CHECK(shiftedInstance.initialize(shiftedProgram, alignedWork.data(), alignedWork.size(),
                                      misalignedDefaults, 48) == liberafx::Result::InvalidArgument);
    for (auto byte : misalignedDefaultsStorage) LIBERAFX_CHECK(byte == 0x5a);

    auto profileCounters = std::array<liberafx::ProfileCounter, 16>{};
    auto recorder = liberafx::ProfileRecorder{};
    recorder.initialize(profileCounters.data(), profileCounters.size());
    auto profiledProgram = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), profiledProgram, recorder.hooks()) == liberafx::Result::Ok);
    alignas(16) auto profiledWork = std::array<double, 256>{};
    auto profiled = liberafx::Instance{};
    LIBERAFX_CHECK(profiled.setProfiling(recorder.hooks(true, true)) == liberafx::Result::Ok);
    LIBERAFX_CHECK(profiled.initialize(profiledProgram, profiledWork.data(), profiledWork.size()) == liberafx::Result::Ok);
    auto profiledQueue = Queue{};
    LIBERAFX_CHECK(profiled.updateAsync(7, liberafx::JobScheduler{enqueue, &profiledQueue}) == liberafx::Result::Ok);
    LIBERAFX_CHECK(profiled.setProfiling({}) == liberafx::Result::Busy);
    run(profiledQueue);
    auto profile = liberafx::ProfileMeasurement{};
    LIBERAFX_CHECK(profiled.result() == liberafx::Result::Ok);
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Evaluate), profile) && profile.calls == 1);
    LIBERAFX_CHECK(profile.exclusiveNs <= profile.inclusiveNs);
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Count) + 2, profile) && profile.calls == 1);
    auto profiledValue = double{};
    auto profiledId = runtime_test_fixture::nodeIdAt(bytes, 2);
    LIBERAFX_CHECK(profiled.value(profiledId, profiledValue) == liberafx::Result::Ok && profiledValue == 10);
    LIBERAFX_CHECK(profiled.setProfiling({}) == liberafx::Result::Ok);
    LIBERAFX_CHECK(profiled.updateAsync(8, liberafx::JobScheduler{enqueue, &profiledQueue}) == liberafx::Result::Ok);
    run(profiledQueue);
    LIBERAFX_CHECK(profiled.result() == liberafx::Result::Ok);
    LIBERAFX_CHECK(profiled.value(profiledId, profiledValue) == liberafx::Result::Ok && profiledValue == 11);
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Evaluate), profile) && profile.calls == 1);
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Count) + 2, profile) && profile.calls == 1);
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.nodeCount() == 3 && program.workBytes() >= 3 * sizeof(float));
    alignas(16) auto work = std::array<double, 256>{};
    alignas(16) auto workOther = std::array<double, 256>{};
    auto instance = liberafx::Instance{};
    auto other = liberafx::Instance{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), (program.workBytes() + sizeof(double) - 1) / sizeof(double) - 1) == liberafx::Result::InsufficientWork);
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(other.initialize(program, workOther.data(), workOther.size()) == liberafx::Result::Ok);
    auto first = Queue{};
    auto second = Queue{};
    LIBERAFX_CHECK(instance.updateAsync(7, enqueue, &first) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(8, enqueue, &first) == liberafx::Result::Busy);
    LIBERAFX_CHECK(instance.result() == liberafx::Result::NotReady);
    LIBERAFX_CHECK(other.updateAsync(2, enqueue, &second) == liberafx::Result::Ok);
    auto firstWorker = std::thread([&first] { run(first); });
    auto secondWorker = std::thread([&second] { run(second); });
    firstWorker.join();
    secondWorker.join();
    auto value = double{};
    auto id = runtime_test_fixture::nodeIdAt(bytes, 2);
    LIBERAFX_CHECK(instance.value(id, value) == liberafx::Result::Ok && value == 10);
    LIBERAFX_CHECK(other.value(id, value) == liberafx::Result::Ok && value == 5);
    LIBERAFX_CHECK(instance.capacityGrowthCount() == 0);

    alignas(16) auto parameterWork = std::array<double, 256>{};
    auto parameterDefaults = std::array<double, 48>{};
    auto parameterInstance = liberafx::Instance{};
    auto parameterQueue = Queue{};
    LIBERAFX_CHECK(parameterInstance.initialize(program, parameterWork.data(), parameterWork.size(),
                                        parameterDefaults.data(), parameterDefaults.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(parameterInstance.updateAsync(7, enqueue, &parameterQueue) == liberafx::Result::Ok);
    run(parameterQueue);
    auto scalarId = runtime_test_fixture::nodeIdAt(bytes, 0);
    LIBERAFX_CHECK(parameterInstance.setParameter(scalarId, 0, 0, 4) == liberafx::Result::Ok);
    LIBERAFX_CHECK(parameterInstance.updateAsync(7, enqueue, &parameterQueue) == liberafx::Result::Ok);
    run(parameterQueue);
    LIBERAFX_CHECK(parameterInstance.value(id, value) == liberafx::Result::Ok && value == 11);
}

auto typedLegacy() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + 11 * 96);
    std::memcpy(bytes.data(), "LFXB", 4);
    write16(bytes, 4, 2);
    bytes[6] = 1;
    write32(bytes, 8, 11);
    write16(bytes, 12, 96);
    auto writeNode = [&](auto index, auto opcode, auto outputWidth, auto inputAWidth, auto inputBWidth,
                         auto inputA, auto inputB, std::uint8_t typeFlags = 0) {
        auto offset = 16 + index * 96;
        bytes[offset + 15] = static_cast<std::uint8_t>(index + 1);
        bytes[offset + 16] = static_cast<std::uint8_t>(opcode);
        bytes[offset + 17] = static_cast<std::uint8_t>(outputWidth);
        bytes[offset + 18] = static_cast<std::uint8_t>(inputAWidth);
        bytes[offset + 19] = static_cast<std::uint8_t>(inputBWidth);
        bytes[offset + 20] = static_cast<std::uint8_t>(typeFlags);
        write32(bytes, offset + 24, inputA);
        write32(bytes, offset + 28, inputB);
    };
    auto writeLane = [&](auto index, auto base, auto lane, auto value) {
        writeDouble(bytes, 16 + index * 96 + base + lane * 8, value);
    };
    writeNode(0, 9, 4, 0, 0, 0xffffffffu, 0xffffffffu);
    writeLane(0, 32, 0, 2);
    writeLane(0, 32, 1, -3);
    writeLane(0, 32, 2, 4.5);
    writeLane(0, 32, 3, 2.5);
    writeNode(1, 35, 2, 4, 0, 0, 0xffffffffu);
    writeLane(1, 32, 0, 3);
    writeLane(1, 32, 1, 0);
    writeNode(2, 28, 4, 4, 0, 0, 0xffffffffu);
    writeNode(3, 39, 4, 4, 0, 0, 0xffffffffu, 1);
    writeNode(4, 38, 4, 4, 0, 3, 0xffffffffu, 2);
    writeNode(5, 21, 4, 4, 4, 0, 0);
    writeNode(6, 30, 4, 2, 0, 1, 0xffffffffu);
    writeLane(6, 32, 0, 7);
    for (auto component = 0u; component < 4; ++component)
    {
        writeNode(7 + component, 23, 2, 1, 0, 2, 0xffffffffu);
        bytes[16 + (7 + component) * 96 + 21] = static_cast<std::uint8_t>(component);
    }
    return bytes;
}

auto typedFixture() -> std::vector<std::uint8_t>
{
    return runtime_test_fixture::promoteSimpleProgram(typedLegacy());
}

// The byte offset in CNST of an input default (PMAP record of node, slot).
auto parameterConstant(const std::vector<std::uint8_t>& bytes, std::uint32_t node, std::uint8_t slot) -> std::size_t
{
    const auto parameters = runtime_test_fixture::blockPayloadOffset(bytes, "PMAP");
    const auto constants = runtime_test_fixture::blockPayloadOffset(bytes, "CNST");
    const auto size = static_cast<std::size_t>(bytes[parameters - 4]) | (static_cast<std::size_t>(bytes[parameters - 3]) << 8);
    for (auto record = parameters; record < parameters + size; record += 12)
    {
        auto recordNode = std::uint32_t{};
        std::memcpy(&recordNode, bytes.data() + record, 4);
        if (recordNode == node && bytes[record + 4] == slot)
        {
            auto offset = std::uint32_t{};
            std::memcpy(&offset, bytes.data() + record + 8, 4);
            return constants + std::size_t{offset} * 4;
        }
    }
    LIBERAFX_CHECK(false);
    return 0;
}

// The byte offset of node `index`'s instruction in CODE, and of its SMAP record.
auto instructionOffset(const std::vector<std::uint8_t>& bytes, std::uint32_t index) -> std::size_t
{
    auto code = std::uint32_t{};
    std::memcpy(&code, bytes.data() + runtime_test_fixture::blockPayloadOffset(bytes, "SMAP") + index * 16, 4);
    return runtime_test_fixture::blockPayloadOffset(bytes, "CODE") + code;
}

struct CustomCounters {
    std::uint32_t calls = 0;
    double observed = 0;
};

struct StateCounters {
    std::uint32_t initializations = 0;
    std::uint32_t cleanups = 0;
    bool fail = false;
    std::size_t requiredAlignment = 16;
};

auto initializeCustomState(void* state, std::size_t stateBytes, void* context) noexcept -> liberafx::Result
{
    auto counters = static_cast<StateCounters*>(context);
    ++counters->initializations;
    if (reinterpret_cast<std::uintptr_t>(state) % counters->requiredAlignment != 0)
        return liberafx::Result::InvalidArgument;
    if (stateBytes >= sizeof(std::uint64_t)) *static_cast<std::uint64_t*>(state) = 1;
    return counters->fail ? liberafx::Result::InvalidArgument : liberafx::Result::Ok;
}

void cleanupCustomState(void*, std::size_t, void* context) noexcept
{
    ++static_cast<StateCounters*>(context)->cleanups;
}

auto customCopy(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto counters = static_cast<CustomCounters*>(invocation.context);
    ++counters->calls;
    invocation.outputs[0] = invocation.inputs[0];
    return liberafx::Result::Ok;
}

auto customIncrement(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto counters = static_cast<CustomCounters*>(invocation.context);
    ++counters->calls;
    invocation.outputs[0] = invocation.inputs[0] + 1;
    return liberafx::Result::Ok;
}

auto customBranch(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto counters = static_cast<CustomCounters*>(invocation.context);
    ++counters->calls;
    counters->observed = invocation.inputs[0];
    invocation.selectedBranch = invocation.inputs[0] == 0 ? 0 : 1;
    return liberafx::Result::Ok;
}

auto customEnd(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto counters = static_cast<CustomCounters*>(invocation.context);
    ++counters->calls;
    counters->observed = invocation.inputs[0];
    invocation.selectedBranch = 0;
    return liberafx::Result::Ok;
}

struct ReentrantSignalContext {
    liberafx::Instance* instance = nullptr;
    liberafx::SignalHandle entry{};
    liberafx::ParameterHandle parameter{};
    bool visited = false;
};

auto reentrantSignal(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto context = static_cast<ReentrantSignalContext*>(invocation.context);
    auto queue = Queue{};
    LIBERAFX_CHECK(context->instance->dispatchSignal(context->entry, 0, 10) == liberafx::Result::Busy);
    LIBERAFX_CHECK(context->instance->updateAsync(0, enqueue, &queue) == liberafx::Result::Busy);
    LIBERAFX_CHECK(context->instance->setParameter(context->parameter, 2) == liberafx::Result::Busy);
    context->visited = true;
    invocation.selectedBranch = 0;
    return liberafx::Result::Ok;
}

auto customFixture() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + 3 * 256);
    std::memcpy(bytes.data(), "LFXB", 4);
    write16(bytes, 4, 3);
    bytes[6] = 1;
    write32(bytes, 8, 3);
    write16(bytes, 12, 256);
    const auto typeIds = std::array<std::array<std::uint8_t, 16>, 3>{
        std::array<std::uint8_t, 16>{0xa1}, std::array<std::uint8_t, 16>{0xa2},
        std::array<std::uint8_t, 16>{0xa3}};
    auto writeCustom = [&](std::size_t index, std::uint8_t opcode, std::uint8_t width,
                           std::uint8_t inputCount, std::uint8_t branchCount, std::size_t type) {
        auto offset = 16 + index * 256;
        bytes[offset + 15] = static_cast<std::uint8_t>(index + 1);
        bytes[offset + 16] = opcode;
        bytes[offset + 17] = width;
        bytes[offset + 18] = inputCount;
        bytes[offset + 19] = branchCount;
        std::memcpy(bytes.data() + offset + 24, typeIds[type].data(), 16);
        write32(bytes, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input)
            write32(bytes, offset + 48 + input * 8, 0xffffffffu);
        for (auto branch = 0u; branch < 4; ++branch)
            write32(bytes, offset + 208 + branch * 4, 0xffffffffu);
    };
    writeCustom(0, 40, 1, 1, 0, 0);
    writeDouble(bytes, 16 + 80, 5);
    writeCustom(1, 40, 1, 1, 0, 1);
    write32(bytes, 16 + 256 + 48, 0);
    bytes[16 + 256 + 48 + 4] = 1;
    writeCustom(2, 40, 1, 1, 0, 2);
    write32(bytes, 16 + 2 * 256 + 48, 0);
    bytes[16 + 2 * 256 + 48 + 4] = 1;
    return bytes;
}

struct FanoutLog {
    std::array<unsigned, 16> nodes{};
    std::size_t count = 0;
    unsigned failNode = 99;
};

struct FanoutContext {
    FanoutLog* log = nullptr;
    unsigned node = 0;
};

auto recordFanout(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto context = static_cast<FanoutContext*>(invocation.context);
    context->log->nodes[context->log->count++] = context->node;
    if (context->node == context->log->failNode) return liberafx::Result::InvalidArgument;
    invocation.selectedBranch = 0;
    return liberafx::Result::Ok;
}

struct DeferredTestContext {
    FanoutLog* log = nullptr;
    double delay = 0;
};

auto recordDeferred(liberafx::CustomNodeInvocation& invocation) noexcept -> liberafx::Result
{
    auto context = static_cast<DeferredTestContext*>(invocation.context);
    context->log->nodes[context->log->count++] = 0;
    invocation.selectedBranch = 0;
    invocation.deferSignal = true;
    invocation.delaySeconds = context->delay;
    return liberafx::Result::Ok;
}

void verifySignalFanout()
{
    auto bytes = std::vector<std::uint8_t>(16 + 5 * 256 + 8);
    std::memcpy(bytes.data(), "LFXB", 4);
    write16(bytes, 4, 5);
    bytes[6] = 1;
    write32(bytes, 8, 5);
    write16(bytes, 12, 256);
    auto log = FanoutLog{};
    auto contexts = std::array<FanoutContext, 5>{};
    auto descriptors = std::array<liberafx::CustomNodeDescriptor, 5>{};
    for (auto index = 0u; index < 5; ++index)
    {
        auto offset = 16 + index * 256;
        bytes[offset + 15] = static_cast<std::uint8_t>(index + 1);
        bytes[offset + 16] = 41;
        bytes[offset + 19] = 1;
        bytes[offset + 24] = static_cast<std::uint8_t>(0x80 + index);
        write32(bytes, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input)
            write32(bytes, offset + 48 + input * 8, 0xffffffffu);
        for (auto branch = 0u; branch < 4; ++branch)
            write32(bytes, offset + 208 + branch * 4, 0xffffffffu);
        contexts[index] = {&log, index};
        descriptors[index].typeId[0] = static_cast<std::uint8_t>(0x80 + index);
        descriptors[index].abiVersion = 1;
        descriptors[index].execution = liberafx::CustomExecution::Signal;
        descriptors[index].branchCount = 1;
        descriptors[index].function = recordFanout;
        descriptors[index].context = &contexts[index];
    }
    write32(bytes, 16 + 208, 1);
    write32(bytes, 16 + 228, 2);
    write32(bytes, 16 + 256 + 208, 2);
    write32(bytes, 16 + 3 * 256 + 208, 4);
    write32(bytes, 16 + 5 * 256, 3);
    write32(bytes, 16 + 5 * 256 + 4, 4);
    auto legacyFixture = bytes;
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes, descriptors.data(), descriptors.size());
    auto bindings = std::array<liberafx::CustomNodeBinding, 5>{};
    auto program = liberafx::Program{};
    auto load = [&](const auto& data) {
        return liberafx::Program::load(data.data(), data.size(), descriptors.data(),
            descriptors.size(), bindings.data(), bindings.size(), program);
    };
    LIBERAFX_CHECK(load(bytes) == liberafx::Result::Ok && program.workBytes() > 0);
    alignas(16) auto work = std::array<double, 512>{};
    auto instance = liberafx::Instance{};
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 6) == liberafx::Result::Ok);
    LIBERAFX_CHECK(log.count == 6 && (log.nodes == std::array<unsigned, 16>{0, 1, 3, 4, 2, 4}));
    log.count = 0;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 3) == liberafx::Result::InstructionBudgetExceeded);
    LIBERAFX_CHECK(log.count == 3 && log.nodes[0] == 0 && log.nodes[1] == 1 && log.nodes[2] == 3);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(log.count == 6);
    log.count = 0;
    log.failNode = 2;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 10) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(log.count == 5);
    log.failNode = 99;
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::Ok);

    auto delayed = DeferredTestContext{&log, 1};
    descriptors[0].function = recordDeferred;
    descriptors[0].context = &delayed;
    log = {};
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 10) == liberafx::Result::NotReady);
    auto storage = std::array<liberafx::DeferredSignal, 2>{};
    LIBERAFX_CHECK(instance.setDeferredSignalStorage(storage.data(), storage.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::Ok);
    delayed.delay = 0.5;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 10) == liberafx::Result::QueueRejected);
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(instance.setDeferredSignalStorage(storage.data(), storage.size()) == liberafx::Result::Ok);
    delayed.delay = 1;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 10) == liberafx::Result::Ok);
    delayed.delay = 0.5;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 10) == liberafx::Result::Ok);
    auto due = double{};
    auto has = false;
    LIBERAFX_CHECK(instance.nextDeferredSignal(due, has) == liberafx::Result::Ok && has && due == 0.5);
    LIBERAFX_CHECK(instance.setDeferredSignalStorage(nullptr, 0) == liberafx::Result::Busy);
    LIBERAFX_CHECK(instance.dispatchDeferredSignal(0.5, 10) == liberafx::Result::NotReady);
    LIBERAFX_CHECK(instance.updateAsync(0.5, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    log.count = 0;
    LIBERAFX_CHECK(instance.dispatchDeferredSignal(0.5, 10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(log.count == 5 && (log.nodes[0] == 1 && log.nodes[1] == 3 &&
                              log.nodes[2] == 4 && log.nodes[3] == 2 && log.nodes[4] == 4));
    LIBERAFX_CHECK(instance.nextDeferredSignal(due, has) == liberafx::Result::Ok && has && due == 1);
    LIBERAFX_CHECK(instance.updateAsync(1, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    log.count = 0;
    log.failNode = 2;
    LIBERAFX_CHECK(instance.dispatchDeferredSignal(1, 10) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(instance.nextDeferredSignal(due, has) == liberafx::Result::Ok && !has);
    log = {};
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::Ok);
    log = {};
    delayed.delay = -1;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 1, 10) == liberafx::Result::InvalidArgument);
    delayed.delay = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::InvalidArgument);
    delayed.delay = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::InvalidArgument);
    delayed.delay = 0;
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.clearDeferredSignals() == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.nextDeferredSignal(due, has) == liberafx::Result::Ok && !has);
    log = {};
    delayed.delay = 1;
    descriptors[1].function = recordDeferred;
    descriptors[1].context = &delayed;
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 0), 1, 10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.dispatchSignal(runtime_test_fixture::nodeIdAt(bytes, 1), 1, 10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(storage[0].nodeIndex == 0 && storage[1].nodeIndex == 1);
    descriptors[1].function = recordFanout;
    descriptors[1].context = &contexts[1];
    LIBERAFX_CHECK(instance.updateAsync(2, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    log = {};
    LIBERAFX_CHECK(instance.dispatchDeferredSignal(2, 10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.nextDeferredSignal(due, has) == liberafx::Result::Ok && has && due == 2);
    LIBERAFX_CHECK(instance.dispatchDeferredSignal(2, 10) == liberafx::Result::Ok);
    LIBERAFX_CHECK(log.count == 6 && log.nodes[0] == 1 && log.nodes[1] == 3 &&
           log.nodes[2] == 4 && log.nodes[3] == 2 && log.nodes[4] == 4 && log.nodes[5] == 2);
    descriptors[0].function = recordFanout;
    descriptors[0].context = &contexts[0];

    auto oneExtra = legacyFixture;
    write32(oneExtra, 16 + 228, 1);
    oneExtra.resize(oneExtra.size() - 4);
    oneExtra = runtime_test_fixture::promoteSimpleProgram(oneExtra, descriptors.data(), descriptors.size());
    auto alignedProgram = liberafx::Program{};
    auto alignedBindings = std::array<liberafx::CustomNodeBinding, 5>{};
    LIBERAFX_CHECK(liberafx::Program::load(oneExtra.data(), oneExtra.size(), descriptors.data(),
        descriptors.size(), alignedBindings.data(), alignedBindings.size(), alignedProgram) == liberafx::Result::Ok);
    LIBERAFX_CHECK(alignedProgram.workBytes() > 0);

    // LFLE ends the program: header (16 bytes), then 12-byte routes (source, branch, target).
    auto routes = bytes.size();
    while (std::memcmp(bytes.data() + routes, "LFLE", 4) != 0) --routes;
    routes += 16;
    auto malformed = bytes;
    write32(malformed, routes + 8, 0); // A route back to its source.
    LIBERAFX_CHECK(load(malformed) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    write32(malformed, routes + 12 + 8, 99); // A route past the last node.
    LIBERAFX_CHECK(load(malformed) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    malformed.pop_back();
    LIBERAFX_CHECK(load(malformed) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    write16(malformed, 4, 4);
    LIBERAFX_CHECK(load(malformed) == liberafx::Result::UnsupportedBinary);
}

void verifyCustom()
{
    auto bytes = customFixture();
    auto sourceCounters = CustomCounters{};
    auto firstCounters = CustomCounters{};
    auto secondCounters = CustomCounters{};
    auto descriptors = std::array<liberafx::CustomNodeDescriptor, 3>{};
    const auto ids = std::array<std::array<std::uint8_t, 16>, 3>{
        std::array<std::uint8_t, 16>{0xa1}, std::array<std::uint8_t, 16>{0xa2},
        std::array<std::uint8_t, 16>{0xa3}};
    for (auto index = 0u; index < descriptors.size(); ++index)
    {
        std::memcpy(descriptors[index].typeId, ids[index].data(), 16);
        descriptors[index].abiVersion = 1;
        descriptors[index].execution = liberafx::CustomExecution::Parameter;
        descriptors[index].inputCount = 1;
        descriptors[index].inputTypes[0] = 1;
        descriptors[index].outputCount = 1;
        descriptors[index].outputTypes[0] = static_cast<std::uint8_t>(1);
        descriptors[index].function = index == 0 ? customCopy : customIncrement;
        descriptors[index].context = index == 0 ? static_cast<void*>(&sourceCounters) :
            index == 1 ? static_cast<void*>(&firstCounters) : static_cast<void*>(&secondCounters);
    }
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes, descriptors.data(), descriptors.size());
    auto program = liberafx::Program{};
    auto bindings = std::array<liberafx::CustomNodeBinding, 3>{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), descriptors.data(), descriptors.size(),
                                   bindings.data(), bindings.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram && program.workBytes() >= 3 * sizeof(float));
    LIBERAFX_CHECK(program.workAlignment() == 16 && program.defaultsAlignment() == alignof(double));
    alignas(16) auto work = std::array<double, 128>{};
    alignas(16) auto otherWork = std::array<double, 128>{};
    auto defaults = std::array<double, 48>{};
    auto otherDefaults = std::array<double, 48>{};
    {
    auto instance = liberafx::Instance{};
    auto other = liberafx::Instance{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) ==
           liberafx::Result::Ok);
    LIBERAFX_CHECK(other.initialize(program, otherWork.data(), otherWork.size(),
                            otherDefaults.data(), otherDefaults.size()) == liberafx::Result::Ok);
    auto sourceId = runtime_test_fixture::nodeIdAt(bytes, 0);
    auto handle = liberafx::ValueHandle{};
    auto parameter = liberafx::ParameterHandle{};
    LIBERAFX_CHECK(instance.bindValue(sourceId, handle) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.bindParameter(sourceId, 0, 0, parameter) == liberafx::Result::Ok);
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(sourceCounters.calls == 1 && firstCounters.calls == 1 && secondCounters.calls == 1);
    auto values = std::array<double, 4>{};
    LIBERAFX_CHECK(instance.value(handle, values.data()) == liberafx::Result::Ok && values[0] == 5);
    LIBERAFX_CHECK(instance.setParameter(parameter, 8) == liberafx::Result::Ok);
    auto parameterValue = double{};
    LIBERAFX_CHECK(instance.parameter(parameter, parameterValue) == liberafx::Result::Ok && parameterValue == 8);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(instance.value(handle, values.data()) == liberafx::Result::Ok && values[0] == 8);
    LIBERAFX_CHECK(other.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(other.value(sourceId, values[0]) == liberafx::Result::Ok && values[0] == 5);
    LIBERAFX_CHECK(other.value(handle, values.data()) == liberafx::Result::InvalidHandle);
    LIBERAFX_CHECK(other.setParameter(parameter, 99) == liberafx::Result::InvalidHandle);
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) ==
           liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.value(handle, values.data()) == liberafx::Result::InvalidHandle);
    LIBERAFX_CHECK(instance.parameter(parameter, parameterValue) == liberafx::Result::InvalidHandle);
    }

    auto unknown = descriptors;
    unknown[1].abiVersion = 2;
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), unknown.data(), unknown.size(),
                                   bindings.data(), bindings.size(), program) ==
           liberafx::Result::UnsupportedBinary);
    auto unknownType = bytes;
    unknownType[runtime_test_fixture::blockPayloadOffset(bytes, "TYPE") + 56] ^= 0x7f; // Node 1's type id.
    LIBERAFX_CHECK(liberafx::Program::load(unknownType.data(), unknownType.size(), descriptors.data(), descriptors.size(),
                                   bindings.data(), bindings.size(), program) ==
           liberafx::Result::UnknownCustomNode);
    auto malformed = bytes;
    malformed[runtime_test_fixture::blockPayloadOffset(bytes, "SMAP") + 16 + 14] = 1; // Reserved SMAP bytes.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), descriptors.data(), descriptors.size(),
                                   bindings.data(), bindings.size(), program) ==
           liberafx::Result::InvalidBinary);

    auto mixed = customFixture();
    auto customVersionFour = mixed;
    write16(customVersionFour, 4, 4);
    auto customVersionFourBindings = std::array<liberafx::CustomNodeBinding, 3>{};
    auto customVersionFourProgram = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(customVersionFour.data(), customVersionFour.size(),
        descriptors.data(), descriptors.size(), customVersionFourBindings.data(),
        customVersionFourBindings.size(), customVersionFourProgram) == liberafx::Result::UnsupportedBinary);
    mixed.resize(16 + 4 * 256 + 2 * 40);
    write16(mixed, 4, 4);
    write32(mixed, 8, 4);
    auto curveInstruction = std::size_t{16 + 3 * 256};
    mixed[curveInstruction + 15] = 4;
    mixed[curveInstruction + 16] = 42;
    mixed[curveInstruction + 17] = 1;
    write32(mixed, curveInstruction + 24, 0xffffffffu);
    write32(mixed, curveInstruction + 28, 0xffffffffu);
    write32(mixed, curveInstruction + 224, 0);
    write32(mixed, curveInstruction + 228, 2);
    auto curveKeys = 16 + 4 * 256;
    writeDouble(mixed, curveKeys, 0);
    writeDouble(mixed, curveKeys + 8, 3);
    mixed[curveKeys + 32] = 1;
    writeDouble(mixed, curveKeys + 40, 1);
    writeDouble(mixed, curveKeys + 48, 5);
    mixed = runtime_test_fixture::promoteSimpleProgram(mixed, descriptors.data(), descriptors.size());
    auto mixedProgram = liberafx::Program{};
    auto mixedBindings = std::array<liberafx::CustomNodeBinding, 4>{};
    LIBERAFX_CHECK(liberafx::Program::load(mixed.data(), mixed.size(), descriptors.data(), descriptors.size(),
                                   mixedBindings.data(), mixedBindings.size(), mixedProgram) ==
           liberafx::Result::Ok);
    alignas(16) auto mixedWork = std::array<double, 128>{};
    auto mixedDefaults = std::array<double, 64>{};
    auto mixedInstance = liberafx::Instance{};
    auto mixedQueue = Queue{};
    LIBERAFX_CHECK(mixedInstance.initialize(mixedProgram, mixedWork.data(), mixedWork.size(),
                                    mixedDefaults.data(), mixedDefaults.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(mixedInstance.updateAsync(0.5, enqueue, &mixedQueue) == liberafx::Result::Ok);
    run(mixedQueue);
    auto mixedCurveValue = double{};
    LIBERAFX_CHECK(mixedInstance.value(runtime_test_fixture::nodeIdAt(mixed, 3), mixedCurveValue) == liberafx::Result::Ok &&
           mixedCurveValue == 4);
    alignas(16) auto misalignedBindingsStorage =
        std::array<std::uint8_t, sizeof(liberafx::CustomNodeBinding) * 3 + 1>{};
    auto misalignedBindings = reinterpret_cast<liberafx::CustomNodeBinding*>(
        misalignedBindingsStorage.data() + 1);
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), descriptors.data(), descriptors.size(),
                                   misalignedBindings, bindings.size(), program) ==
           liberafx::Result::InvalidArgument);

    auto stateCounters = std::array<StateCounters, 3>{};
    stateCounters[1].fail = true;
    auto stateDescriptors = descriptors;
    for (auto index = 0u; index < stateDescriptors.size(); ++index)
    {
        stateDescriptors[index].stateBytes = sizeof(std::uint64_t);
        stateDescriptors[index].stateAlignment = 64;
        stateCounters[index].requiredAlignment = 64;
        stateDescriptors[index].initialize = initializeCustomState;
        stateDescriptors[index].cleanup = cleanupCustomState;
        stateDescriptors[index].context = &stateCounters[index];
    }
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), stateDescriptors.data(), stateDescriptors.size(),
                                   bindings.data(), bindings.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.workBytes() >= 2 * 64 + sizeof(std::uint64_t) && program.workAlignment() == 64);
    alignas(64) auto stateWork = std::array<double, 128>{};
    auto stateDefaults = std::array<double, 48>{};
    auto failedInstance = liberafx::Instance{};
    LIBERAFX_CHECK(failedInstance.initialize(program, stateWork.data(), stateWork.size(),
                                     stateDefaults.data(), stateDefaults.size()) ==
           liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(stateCounters[0].initializations == 1 && stateCounters[0].cleanups == 1 &&
           stateCounters[1].initializations == 1 && stateCounters[1].cleanups == 1 &&
           stateCounters[2].initializations == 0);
    auto invalidAlignment = stateDescriptors;
    invalidAlignment[0].stateAlignment = 24;
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), invalidAlignment.data(),
                                   invalidAlignment.size(), bindings.data(), bindings.size(), program) ==
           liberafx::Result::InvalidArgument);
}

auto signalFixture() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + 3 * 256);
    std::memcpy(bytes.data(), "LFXB", 4);
    write16(bytes, 4, 3);
    bytes[6] = 1;
    write32(bytes, 8, 3);
    write16(bytes, 12, 256);
    const auto ids = std::array<std::array<std::uint8_t, 16>, 3>{
        std::array<std::uint8_t, 16>{0xb1}, std::array<std::uint8_t, 16>{0xb2},
        std::array<std::uint8_t, 16>{0xb3}};
    auto initNode = [&](std::size_t index, std::uint8_t opcode, std::uint8_t width,
                        std::uint8_t inputCount, std::uint8_t branchCount, std::size_t type) {
        auto offset = 16 + index * 256;
        bytes[offset + 15] = static_cast<std::uint8_t>(index + 1);
        bytes[offset + 16] = opcode;
        bytes[offset + 17] = width;
        bytes[offset + 18] = inputCount;
        bytes[offset + 19] = branchCount;
        std::memcpy(bytes.data() + offset + 24, ids[type].data(), 16);
        write32(bytes, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input)
            write32(bytes, offset + 48 + input * 8, 0xffffffffu);
        for (auto branch = 0u; branch < 4; ++branch)
            write32(bytes, offset + 208 + branch * 4, 0xffffffffu);
    };
    initNode(0, 40, 1, 1, 0, 0);
    writeDouble(bytes, 16 + 80, 1);
    initNode(1, 41, 0, 1, 2, 1);
    write32(bytes, 16 + 256 + 48, 0);
    bytes[16 + 256 + 48 + 4] = 1;
    write32(bytes, 16 + 256 + 208 + 4, 2);
    initNode(2, 41, 0, 1, 1, 2);
    write32(bytes, 16 + 2 * 256 + 48, 0);
    bytes[16 + 2 * 256 + 48 + 4] = 1;
    return bytes;
}

void verifyCustomSignal()
{
    auto bytes = signalFixture();
    auto sourceCounters = CustomCounters{};
    auto branchCounters = CustomCounters{};
    auto endCounters = CustomCounters{};
    auto descriptors = std::array<liberafx::CustomNodeDescriptor, 3>{};
    const auto ids = std::array<std::array<std::uint8_t, 16>, 3>{
        std::array<std::uint8_t, 16>{0xb1}, std::array<std::uint8_t, 16>{0xb2},
        std::array<std::uint8_t, 16>{0xb3}};
    for (auto index = 0u; index < 3; ++index)
    {
        std::memcpy(descriptors[index].typeId, ids[index].data(), 16);
        descriptors[index].abiVersion = 1;
        descriptors[index].inputCount = 1;
        descriptors[index].inputTypes[0] = 1;
        descriptors[index].execution = index == 0 ? liberafx::CustomExecution::Parameter :
            liberafx::CustomExecution::Signal;
        descriptors[index].outputCount = index == 0 ? 1 : 0;
        descriptors[index].outputTypes[0] = static_cast<std::uint8_t>(index == 0 ? 1 : 0);
        descriptors[index].branchCount = index == 1 ? 2 : index == 2 ? 1 : 0;
        descriptors[index].function = index == 0 ? customCopy : index == 1 ? customBranch : customEnd;
        descriptors[index].context = index == 0 ? static_cast<void*>(&sourceCounters) :
            index == 1 ? static_cast<void*>(&branchCounters) : static_cast<void*>(&endCounters);
    }
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes, descriptors.data(), descriptors.size());
    auto program = liberafx::Program{};
    auto bindings = std::array<liberafx::CustomNodeBinding, 3>{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), descriptors.data(), descriptors.size(),
                                   bindings.data(), bindings.size(), program) == liberafx::Result::Ok);
    alignas(16) auto work = std::array<double, 128>{};
    auto defaults = std::array<double, 48>{};
    auto instance = liberafx::Instance{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) ==
           liberafx::Result::Ok);
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    auto entryId = runtime_test_fixture::nodeIdAt(bytes, 1);
    auto entryHandle = liberafx::SignalHandle{};
    LIBERAFX_CHECK(instance.bindSignal(entryId, entryHandle) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.dispatchSignal(entryHandle, 0, 1) == liberafx::Result::InstructionBudgetExceeded);
    LIBERAFX_CHECK(branchCounters.calls == 1 && endCounters.calls == 0);
    LIBERAFX_CHECK(instance.dispatchGeneratedSignals(2) == liberafx::Result::Ok);
    LIBERAFX_CHECK(branchCounters.calls == 1 && endCounters.calls == 1);
    LIBERAFX_CHECK(instance.dispatchSignal(entryHandle, 0, 2) == liberafx::Result::Ok);
    LIBERAFX_CHECK(branchCounters.calls == 2 && endCounters.calls == 2 && endCounters.observed == 1);
    auto context = ReentrantSignalContext{};
    auto reentrantDescriptors = descriptors;
    reentrantDescriptors[1].function = reentrantSignal;
    reentrantDescriptors[1].context = &context;
    auto reentrantBindings = std::array<liberafx::CustomNodeBinding, 3>{};
    auto reentrantProgram = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), reentrantDescriptors.data(),
        reentrantDescriptors.size(), reentrantBindings.data(), reentrantBindings.size(), reentrantProgram) == liberafx::Result::Ok);
    alignas(16) auto reentrantWork = std::array<double, 128>{};
    auto reentrantDefaults = std::array<double, 48>{};
    auto reentrantInstance = liberafx::Instance{};
    context.instance = &reentrantInstance;
    LIBERAFX_CHECK(reentrantInstance.initialize(reentrantProgram, reentrantWork.data(), reentrantWork.size(),
        reentrantDefaults.data(), reentrantDefaults.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(reentrantInstance.bindSignal(entryId, context.entry) == liberafx::Result::Ok);
    LIBERAFX_CHECK(reentrantInstance.bindParameter(runtime_test_fixture::nodeIdAt(bytes, 0), 0, 0, context.parameter) == liberafx::Result::Ok);
    LIBERAFX_CHECK(reentrantInstance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(reentrantInstance.dispatchSignal(context.entry, 0, 2) == liberafx::Result::Ok && context.visited);
}

void verifyTyped(const std::vector<std::uint8_t>& bytes)
{
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram && program.nodeCount() == 11);
    LIBERAFX_CHECK(program.workBytes() >= 11 * sizeof(float));
    alignas(16) auto work = std::array<double, 128>{};
    auto defaults = std::vector<double>(program.parameterValueCount());
    auto instance = liberafx::Instance{};
    auto queue = Queue{};
    auto required = (program.workBytes() + sizeof(double) - 1) / sizeof(double);
    LIBERAFX_CHECK(instance.initialize(program, work.data(), required - 1) == liberafx::Result::InsufficientWork);
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size(), defaults.data(), defaults.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.capacityGrowthCount() == 0);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    auto vectorId = runtime_test_fixture::nodeIdAt(bytes, 0);
    LIBERAFX_CHECK(instance.setParameter(vectorId, 0, 0, 4) == liberafx::Result::Busy);
    run(queue);
    LIBERAFX_CHECK(instance.result() == liberafx::Result::Ok);
    auto values = std::array<double, 4>{};
    auto count = std::uint8_t{};
    auto maskId = runtime_test_fixture::nodeIdAt(bytes, 1);
    LIBERAFX_CHECK(instance.valueComponents(maskId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(count == 2 && values[0] == 2.5 && values[1] == 2);
    auto breakId = runtime_test_fixture::nodeIdAt(bytes, 2);
    LIBERAFX_CHECK(instance.valueComponents(breakId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(count == 1 && values[0] == 2); // #144: Break is an alias; its node value is the X port.
    auto colorId = runtime_test_fixture::nodeIdAt(bytes, 4);
    LIBERAFX_CHECK(instance.valueComponents(colorId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(count == 4 && values[0] == 2 && values[1] == -3 && values[2] == 4.5 && values[3] == 2.5);
    auto multiplyId = runtime_test_fixture::nodeIdAt(bytes, 5);
    LIBERAFX_CHECK(instance.valueComponents(multiplyId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(count == 4 && values[0] == 4 && values[1] == 9 && values[2] == 20.25 && values[3] == 6.25);
    auto extendedId = runtime_test_fixture::nodeIdAt(bytes, 6);
    LIBERAFX_CHECK(instance.valueComponents(extendedId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(count == 4 && values[0] == 2.5 && values[1] == 2 && values[2] == 7 && values[3] == 7);
    auto breakOutputs = std::array<double, 4>{2, -3, 4.5, 2.5};
    for (auto component = 0u; component < 4; ++component)
    {
        auto outputId = runtime_test_fixture::nodeIdAt(bytes, (7 + component));
        LIBERAFX_CHECK(instance.valueComponents(outputId, values.data(), count) == liberafx::Result::Ok);
        LIBERAFX_CHECK(count == 2 && values[0] == breakOutputs[component] && values[1] == breakOutputs[component]);
    }
    auto scalar = double{};
    LIBERAFX_CHECK(instance.value(colorId, scalar) == liberafx::Result::InvalidValueType);
    auto maskNodeId = runtime_test_fixture::nodeIdAt(bytes, 1);
    LIBERAFX_CHECK(instance.setParameter(maskNodeId, 0, 0, 4) == liberafx::Result::InvalidValueType);
    LIBERAFX_CHECK(instance.setParameter(maskNodeId, 0, 0, std::numeric_limits<double>::quiet_NaN()) ==
           liberafx::Result::NonFinite);
    LIBERAFX_CHECK(instance.setParameter(vectorId, 0, 0, 4) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(instance.valueComponents(multiplyId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(values[0] == 16 && values[1] == 9 && values[2] == 20.25 && values[3] == 6.25);
    LIBERAFX_CHECK(instance.valueComponents(extendedId, values.data(), count) == liberafx::Result::Ok);
    LIBERAFX_CHECK(count == 4 && values[0] == 2.5 && values[1] == 4 && values[2] == 7 && values[3] == 7);

    auto malformed = bytes;
    const auto channel = 4.0f;
    std::memcpy(malformed.data() + parameterConstant(bytes, 1, 0), &channel, 4); // Mask channel past W.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    malformed[4] = 2;
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) == liberafx::Result::UnsupportedBinary);
    malformed = bytes;
    write32(malformed, instructionOffset(bytes, 1) + 8, 99999); // Source past the value area.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    malformed[runtime_test_fixture::blockPayloadOffset(bytes, "SMAP") + 3 * 16 + 10] = 0; // Color flag mismatch.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    malformed[runtime_test_fixture::blockPayloadOffset(bytes, "VALS") + 5] = 9; // Unknown value type.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) == liberafx::Result::InvalidBinary);
    malformed = bytes;
    malformed[instructionOffset(bytes, 5)] = 250; // Unknown operation.
    LIBERAFX_CHECK(liberafx::Program::load(malformed.data(), malformed.size(), program) == liberafx::Result::InvalidBinary);

    auto divideLegacy = typedLegacy();
    const auto divide = std::size_t{16 + 5 * 96};
    divideLegacy[divide + 16] = 22;
    divideLegacy[divide + 19] = 4;
    write32(divideLegacy, divide + 28, 0xffffffffu);
    writeDouble(divideLegacy, divide + 64, 1);
    writeDouble(divideLegacy, divide + 72, 0);
    writeDouble(divideLegacy, divide + 80, 1);
    writeDouble(divideLegacy, divide + 88, 1);
    auto divideByZero = runtime_test_fixture::promoteSimpleProgram(divideLegacy);
    LIBERAFX_CHECK(liberafx::Program::load(divideByZero.data(), divideByZero.size(), program) == liberafx::Result::Ok);
    alignas(16) auto divideWork = std::array<double, 128>{};
    auto divideInstance = liberafx::Instance{};
    auto divideQueue = Queue{};
    LIBERAFX_CHECK(divideInstance.initialize(program, divideWork.data(), divideWork.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(divideInstance.updateAsync(0, enqueue, &divideQueue) == liberafx::Result::Ok);
    run(divideQueue);
    LIBERAFX_CHECK(divideInstance.result() == liberafx::Result::DivideByZero);
}

}

auto loadPackageProgram(const char* path) -> std::vector<std::uint8_t>
{
    auto input = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(input);
    auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
    auto package = liberafx::SpawnablePackage{};
    LIBERAFX_CHECK(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == liberafx::Result::Ok);
    return std::move(package.parentBytecode);
}

void verifyGeneratedBreak(const std::vector<std::uint8_t>& bytes)
{
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram && program.nodeCount() == 3);
    auto count = (program.workBytes() + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t);
    auto work = std::vector<std::max_align_t>(count);
    auto otherWork = std::vector<std::max_align_t>(count);
    auto defaults = std::vector<double>(program.parameterValueCount());
    auto instance = liberafx::Instance{};
    auto other = liberafx::Instance{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()),
        work.size() * sizeof(std::max_align_t) / sizeof(double), defaults.data(), defaults.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(other.initialize(program, reinterpret_cast<double*>(otherWork.data()),
        otherWork.size() * sizeof(std::max_align_t) / sizeof(double)) == liberafx::Result::Ok);
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    auto id = std::array<std::uint8_t, 16>{};
    id.back() = 3;
    auto values = std::array<double, 4>{};
    auto width = std::uint8_t{};
    LIBERAFX_CHECK(instance.valueComponents(id.data(), values.data(), width) == liberafx::Result::Ok);
    LIBERAFX_CHECK(width == 2 && values[0] == 4 && values[1] == 4);
    auto sourceId = std::array<std::uint8_t, 16>{};
    sourceId.back() = 1;
    LIBERAFX_CHECK(instance.setParameter(sourceId.data(), 0, 3, 9) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(instance.valueComponents(id.data(), values.data(), width) == liberafx::Result::Ok);
    LIBERAFX_CHECK(width == 2 && values[0] == 9 && values[1] == 9);
    LIBERAFX_CHECK(other.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(other.valueComponents(id.data(), values.data(), width) == liberafx::Result::Ok);
    LIBERAFX_CHECK(width == 2 && values[0] == 4 && values[1] == 4);
}

// #281: a reader keeps where a value lies. The place holds for every instance of the program, follows a parameter written
// later, and is looked up again for an instance of another program; an error leaves it as it was.
void verifyValueSource(const std::vector<std::uint8_t>& bytes)
{
    using liberafx::Result;
    struct One final
    {
        alignas(16) std::array<double, 128> work{};
        std::vector<double> defaults;
        liberafx::Instance instance;
    };
    auto first = liberafx::Program{}, second = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), first) == Result::Ok);
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), second) == Result::Ok);
    auto ones = std::array<One, 3>{};
    auto queue = Queue{};
    const auto vectorId = runtime_test_fixture::nodeIdAt(bytes, 0), multiplyId = runtime_test_fixture::nodeIdAt(bytes, 5);
    auto source = liberafx::ValueSource{};
    double values[4]{}, expected[4]{};
    auto width = std::uint8_t{}, expectedWidth = std::uint8_t{};
    for (auto index = std::size_t{}; index < ones.size(); ++index)
    {
        auto& one = ones[index];
        one.defaults.resize(first.parameterValueCount());
        LIBERAFX_CHECK(one.instance.initialize(index == 2 ? second : first, one.work.data(), one.work.size(),
                                               one.defaults.data(), one.defaults.size()) == Result::Ok);
        LIBERAFX_CHECK(one.instance.valueComponents(multiplyId, 0, source, values, width) == Result::NotReady);
        LIBERAFX_CHECK(one.instance.setParameter(vectorId, 0, 0, 3.0 + static_cast<double>(index)) == Result::Ok);
        LIBERAFX_CHECK(one.instance.updateAsync(0, enqueue, &queue) == Result::Ok);
        run(queue);
    }
    for (const auto index : {0, 1, 2, 0})
    {
        const auto& instance = ones[static_cast<std::size_t>(index)].instance;
        const auto same = source.programGeneration;
        if (index == 2) source.operand = 0xffffffu; // another program: nothing of the old place may be used
        LIBERAFX_CHECK(instance.valueComponents(multiplyId, 0, source, values, width) == Result::Ok);
        LIBERAFX_CHECK((source.programGeneration == same) == (index == 1));
        LIBERAFX_CHECK(instance.valueComponents(multiplyId, expected, expectedWidth) == Result::Ok);
        LIBERAFX_CHECK(width == expectedWidth && std::equal(values, values + 4, expected));
        LIBERAFX_CHECK(values[0] == (3.0 + index) * (3.0 + index));
    }
    LIBERAFX_CHECK(ones[0].instance.setParameter(vectorId, 0, 0, 7) == Result::Ok);
    LIBERAFX_CHECK(ones[0].instance.updateAsync(0, enqueue, &queue) == Result::Ok);
    run(queue);
    LIBERAFX_CHECK(ones[0].instance.valueComponents(multiplyId, 0, source, values, width) == Result::Ok && values[0] == 49);
    auto missing = liberafx::ValueSource{};
    const std::uint8_t unknown[16] = {0xfe, 0xfe};
    LIBERAFX_CHECK(ones[0].instance.valueComponents(unknown, 0, missing, values, width) == Result::NodeNotFound);
    LIBERAFX_CHECK(ones[0].instance.valueComponents(multiplyId, 200, missing, values, width) == Result::InvalidValueType);
    LIBERAFX_CHECK(missing.programGeneration == 0);
}

void verifyGeneratedCurve(const std::vector<std::uint8_t>& bytes)
{
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(bytes.data(), bytes.size(), program) == liberafx::Result::Ok);
    LIBERAFX_CHECK(program.version() == liberafx::formatVersions::kLbVfxProgram && program.nodeCount() == 1);
    auto count = (program.workBytes() + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t);
    auto work = std::vector<std::max_align_t>(count);
    auto defaults = std::vector<double>(program.parameterValueCount());
    auto instance = liberafx::Instance{};
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()),
        work.size() * sizeof(std::max_align_t) / sizeof(double), defaults.data(), defaults.size()) ==
           liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0.5, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    auto value = double{};
    LIBERAFX_CHECK(instance.value(runtime_test_fixture::nodeIdAt(bytes, 0), value) == liberafx::Result::Ok);
    LIBERAFX_CHECK(std::abs(value - 0.50125) < 1e-12);
}

auto main(int argc, char** argv) -> int
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    if (argc == 3 && std::strcmp(argv[1], "--curve") == 0)
    {
        auto generated = loadPackageProgram(argv[2]);
        verifyGeneratedCurve(generated);
        return 0;
    }
    auto bytes = fixture();
    verify(bytes);
    verifyCurveBytecode();
    verifyTyped(typedFixture());
    verifyValueSource(typedFixture());
    verifyCustom();
    verifyCustomSignal();
    verifySignalFanout();
    auto corrupt = bytes;
    corrupt[4] = 2;
    auto program = liberafx::Program{};
    LIBERAFX_CHECK(liberafx::Program::load(corrupt.data(), corrupt.size(), program) == liberafx::Result::UnsupportedBinary);
    corrupt = bytes;
    corrupt[6] = 16;
    LIBERAFX_CHECK(liberafx::Program::load(corrupt.data(), corrupt.size(), program) == liberafx::Result::InvalidBinary);
    const auto nodes = runtime_test_fixture::blockPayloadOffset(bytes, "NODE");
    corrupt = bytes;
    std::memset(corrupt.data() + nodes, 0, 16); // An empty node id.
    LIBERAFX_CHECK(liberafx::Program::load(corrupt.data(), corrupt.size(), program) == liberafx::Result::InvalidBinary);
    corrupt = bytes;
    std::memcpy(corrupt.data() + nodes + 16, corrupt.data() + nodes, 16); // Duplicate node ids.
    LIBERAFX_CHECK(liberafx::Program::load(corrupt.data(), corrupt.size(), program) == liberafx::Result::InvalidBinary);
    auto legacy = legacyFixture();
    legacy[12 + 2 * 44 + 16] = 6; // Divide by an unconnected B of 0.
    write32(legacy, 12 + 2 * 44 + 24, 0xffffffffu);
    corrupt = runtime_test_fixture::promoteSimpleProgram(legacy);
    LIBERAFX_CHECK(liberafx::Program::load(corrupt.data(), corrupt.size(), program) == liberafx::Result::Ok);
    alignas(16) auto work = std::array<double, 128>{};
    auto instance = liberafx::Instance{};
    auto queue = Queue{};
    LIBERAFX_CHECK(instance.initialize(program, work.data(), work.size()) == liberafx::Result::Ok);
    LIBERAFX_CHECK(instance.updateAsync(0, enqueue, &queue) == liberafx::Result::Ok);
    run(queue);
    LIBERAFX_CHECK(instance.result() == liberafx::Result::DivideByZero);
    if (argc > 1)
    {
        auto generated = loadPackageProgram(argv[1]);
        verify(generated);
    }
    if (argc > 2)
    {
        auto generated = loadPackageProgram(argv[2]);
        verifyGeneratedBreak(generated);
    }
    if (argc > 3)
    {
        auto generated = loadPackageProgram(argv[3]);
        verifyGeneratedCurve(generated);
    }
    return 0;
}
