// #384: instances that read the constants of their program together (Program::giveInputs). Each instance is compared with one
// that has a copy of all constants, as every instance had before: the same writes give the same values, whichever way a
// value comes in (an input of its own, one that nobody named, an edit for the whole group), and no instance changes another.
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"

#include "../TestCheck.h"
#include "CustomNodeProgramFixture.h"
#include "ProgramFixture.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace liberafx::program_inputs_tests
{
using Id = std::array<std::uint8_t, 16>;

auto idOf(std::uint8_t last) -> Id
{
    auto id = Id{};
    id[15] = last;
    return id;
}

void write32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
{
    for (auto index = 0u; index < 4; ++index) bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
}

// 1: the number 3. 2: the number 5. 3: 1 + 2. 4: 3 + 10, where the 10 is an input that is not connected.
auto sums() -> std::vector<std::uint8_t>
{
    constexpr auto kLbNone = 0xffffffffu;
    struct Node final { std::uint8_t op; std::uint32_t a, b; double first, second; };
    const Node nodes[] = {{1, kLbNone, kLbNone, 3, 0}, {1, kLbNone, kLbNone, 5, 0}, {3, 0, 1, 0, 0}, {3, 2, kLbNone, 0, 10}};
    auto bytes = std::vector<std::uint8_t>(12 + 44 * std::size(nodes));
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = bytes[6] = 1;
    write32(bytes, 8, static_cast<std::uint32_t>(std::size(nodes)));
    for (auto index = std::size_t{}; index < std::size(nodes); ++index)
    {
        const auto offset = 12 + index * 44;
        bytes[offset + 15] = static_cast<std::uint8_t>(index + 1);
        bytes[offset + 16] = nodes[index].op;
        write32(bytes, offset + 20, nodes[index].a);
        write32(bytes, offset + 24, nodes[index].b);
        std::memcpy(bytes.data() + offset + 28, &nodes[index].first, 8);
        std::memcpy(bytes.data() + offset + 36, &nodes[index].second, 8);
    }
    return runtime_test_fixture::promoteSimpleProgram(bytes);
}

auto now(void*, Job job, void* data) noexcept -> bool
{
    job(data);
    return true;
}

// The work of a program wants 16; std::max_align_t has 8 on the web.
struct alignas(16) Block final { double values[2]; };

struct Running final
{
    std::vector<Block> work, defaults;
    Instance instance;

    Running(const Program& program, bool copies)
        : work(program.workBytes() / sizeof(Block) + 1),
          defaults(program.parameterValueCount() * sizeof(double) / sizeof(Block) + 1)
    {
        LIBERAFX_CHECK(instance.initialize(program, reinterpret_cast<double*>(work.data()), (program.workBytes() + 7) / 8,
            copies ? reinterpret_cast<double*>(defaults.data()) : nullptr, copies ? program.parameterValueCount() : 0) == Result::Ok);
    }
    auto result(std::uint8_t node, double at = 0) -> double
    {
        LIBERAFX_CHECK(instance.updateAsync(at, now, nullptr) == Result::Ok);
        auto value = double{};
        LIBERAFX_CHECK(instance.value(idOf(node).data(), value) == Result::Ok);
        return value;
    }
    auto parameter(std::uint8_t node, std::uint8_t slot) -> ParameterHandle
    {
        auto handle = ParameterHandle{};
        LIBERAFX_CHECK(instance.bindParameter(idOf(node).data(), slot, 0, handle) == Result::Ok);
        return handle;
    }
};

void eachInstanceHasItsOwn()
{
    const auto bytes = sums();
    auto together = Program{}, alone = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), together) == Result::Ok);
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), alone) == Result::Ok);
    const auto own = idOf(1), unknown = idOf(99);
    const std::array<Id, 2> named{own, unknown}; // a node that the graph does not have is no error
    LIBERAFX_CHECK(together.giveInputs(reinterpret_cast<const std::uint8_t(*)[16]>(named.data()), named.size()) == Result::Ok);
    LIBERAFX_CHECK(together.sharesConstants() && !alone.sharesConstants());
    LIBERAFX_CHECK(together.workBytes() == (alone.workBytes() + 3) / 4 * 4 + 4); // one word for the one input
    LIBERAFX_CHECK(together.giveInputs(nullptr, 0) == Result::Busy);

    Running a(together, false), b(together, false), c(alone, true);
    LIBERAFX_CHECK(a.result(4) == 18 && b.result(4) == 18 && c.result(4) == 18);

    // Its own input: only this instance.
    for (auto* one : {&a, &c}) LIBERAFX_CHECK(one->instance.setParameter(one->parameter(1, 0), 30) == Result::Ok);
    LIBERAFX_CHECK(a.result(4) == 45 && c.result(4) == 45 && b.result(4) == 18);

    // An input that nobody named: this instance gets a copy, the other reads on with the group.
    for (auto* one : {&a, &c}) LIBERAFX_CHECK(one->instance.setParameter(one->parameter(4, 1), 100) == Result::Ok);
    LIBERAFX_CHECK(a.result(4) == 135 && c.result(4) == 135 && b.result(4) == 18);
    auto read = double{};
    LIBERAFX_CHECK(a.instance.parameter(a.parameter(4, 1), read) == Result::Ok && read == 100);
    LIBERAFX_CHECK(b.instance.parameter(b.parameter(4, 1), read) == Result::Ok && read == 10);
    // A value that is not allowed changes nothing.
    LIBERAFX_CHECK(b.instance.setParameter(b.parameter(4, 1), std::numeric_limits<double>::infinity()) == Result::NonFinite);
    LIBERAFX_CHECK(b.result(4) == 18);

    // The next use of the same place starts fresh.
    LIBERAFX_CHECK(a.instance.initialize(together, reinterpret_cast<double*>(a.work.data()), (together.workBytes() + 7) / 8) == Result::Ok);
    LIBERAFX_CHECK(a.result(4) == 18);
}

void oneEditForTheGroup()
{
    const auto bytes = sums();
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), program) == Result::Ok);
    const auto own = idOf(1);
    LIBERAFX_CHECK(program.giveInputs(reinterpret_cast<const std::uint8_t(*)[16]>(own.data()), 1) == Result::Ok);
    Running shares(program, false), copied(program, false);
    LIBERAFX_CHECK(copied.instance.setParameter(copied.parameter(2, 0), 50) == Result::Ok); // it has a copy of all from here on
    LIBERAFX_CHECK(shares.result(4) == 18 && copied.result(4) == 63);

    auto edits = std::array<ProgramInputValue, 2>{};
    edits[0].nodeId = idOf(4);
    edits[0].inputSlot = 1;
    edits[0].floatValue = 1000;
    edits[1].nodeId = own;
    edits[1].floatValue = 7;
    auto constants = std::shared_ptr<float[]>{};
    auto bad = edits;
    bad[1].inputSlot = 3;
    LIBERAFX_CHECK(program.makeConstants(bad.data(), bad.size(), constants) != Result::Ok && constants == nullptr);
    LIBERAFX_CHECK(program.makeConstants(edits.data(), edits.size(), constants) == Result::Ok);
    program.takeConstants(constants);
    LIBERAFX_CHECK(constants == nullptr);
    for (auto* one : {&shares, &copied})
    {
        LIBERAFX_CHECK(one->instance.followInput(one->parameter(4, 1), 1000) == Result::Ok);
        LIBERAFX_CHECK(one->instance.followInput(one->parameter(1, 0), 7) == Result::Ok);
    }
    LIBERAFX_CHECK(shares.result(4) == 1012 && copied.result(4) == 1057);
    // One that starts after the edit has it from the start.
    Running later(program, false);
    LIBERAFX_CHECK(later.result(4) == 1012);
    // What the graph says is still known, so an edit can be taken back.
    auto first = double{};
    LIBERAFX_CHECK(Instance::defaultParameter(program, idOf(4).data(), 1, 0, first) == Result::Ok && first == 10);
    LIBERAFX_CHECK(Instance::defaultParameter(program, own.data(), 0, 0, first) == Result::Ok && first == 3);
    program.takeConstants(constants);
    Running fresh(program, false);
    LIBERAFX_CHECK(fresh.result(4) == 18);
}

struct Seen final { bool connected = true; double value = 0; int visits = 0; };

// The debugger shows an input of the instance's own as not connected, as before, and only the instance it is attached to stops.
void theDebuggerSeesTheGraph()
{
    auto count = std::size_t{};
    const auto* nodes = builtinNodes(count);
    const CustomNodeDescriptor* chosen = nullptr;
    for (auto index = std::size_t{}; index < count && !chosen; ++index)
        if (nodes[index].execution == CustomExecution::Parameter && nodes[index].inputCount != 0 && nodes[index].inputTypes[0] == 1 &&
            nodes[index].stateBytes == 0)
            chosen = &nodes[index];
    LIBERAFX_CHECK(chosen != nullptr);
    const auto bytes = runtime_test_fixture::customNodeProgram(*chosen, [](auto, auto) { return 0.25; });
    auto binding = CustomNodeBinding{};
    auto program = Program{};
    LIBERAFX_CHECK(Program::load(bytes.data(), bytes.size(), nullptr, 0, &binding, 1, program) == Result::Ok);
    const auto* node = runtime_test_fixture::nodeIdAt(bytes, 0);
    LIBERAFX_CHECK(program.giveInputs(reinterpret_cast<const std::uint8_t(*)[16]>(node), 1) == Result::Ok);
    Running watched(program, false), sibling(program, false);
    auto handle = ParameterHandle{};
    LIBERAFX_CHECK(watched.instance.bindParameter(node, 0, 0, handle) == Result::Ok);
    LIBERAFX_CHECK(watched.instance.setParameter(handle, 0.5) == Result::Ok);
    auto seen = Seen{};
    auto hooks = ExecutionDebugHooks{};
    hooks.context = &seen;
    hooks.beforeNode = [](void* context, const DebugNodeVisit& visit) noexcept -> Result {
        auto& out = *static_cast<Seen*>(context);
        ++out.visits;
        out.connected = visit.inputs[0].connected;
        out.value = visit.inputs[0].components[0];
        return Result::Ok;
    };
    LIBERAFX_CHECK(watched.instance.setDebugHooks(hooks) == Result::Ok);
    LIBERAFX_CHECK(watched.instance.updateAsync(0, now, nullptr) == Result::Ok && sibling.instance.updateAsync(0, now, nullptr) == Result::Ok);
    LIBERAFX_CHECK(seen.visits == 1 && !seen.connected && seen.value == 0.5);
    LIBERAFX_CHECK(watched.instance.setDebugHooks({}) == Result::Ok);
}

// A package: an edit of an input that instances are spawned with holds for the ones that live and for the ones born after it.
void anEditWinsOverTheSpawnValue(const char* path)
{
    auto file = std::ifstream(path, std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(package, SpawnableHostOptions{}, host) == Result::Ok);
    constexpr auto kLbEdited = 0.75;
    struct Edit final { Id container, node; };
    auto edits = std::vector<Edit>{};
    auto live = std::vector<std::pair<Id, GeneratorInstanceId>>{};
    auto later = 0, checked = 0;
    for (auto frame = 0; frame < 45; ++frame)
    {
        if (frame % 9 == 4)
        {
            const double at[4]{1, 2, 3, 1};
            for (const auto& port : package.gameIoPorts) (void)host->fireGameSignal(port.name.c_str(), at, 3); // a hit starts a group
        }
        if (frame == 30)
        {
            for (const auto& group : package.templates)
            {
                auto nodes = std::vector<Id>{};
                for (const auto& input : group.inputs) nodes.push_back(input.templateNodeId);
                if (group.capturedInputs)
                    for (const auto& input : *group.capturedInputs) nodes.push_back(input.targetNodeId);
                for (const auto& node : nodes)
                {
                    auto update = host::ParameterDeltaUpdate{};
                    update.containerId = group.containerId;
                    update.nodeId = node;
                    update.floatValue = kLbEdited;
                    if (host->setNodeParameters(&update, 1) == Result::Ok) edits.push_back({update.containerId, update.nodeId});
                }
            }
            LIBERAFX_CHECK(!edits.empty() && !live.empty());
        }
        LIBERAFX_CHECK(host->advance(frame / 60.0, frame != 0 ? 1 / 60.0 : 0) == Result::Ok);
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
        {
            if (event.kind != SpawnableHostEventKind::Spawn) continue;
            auto container = Id{};
            std::memcpy(container.data(), &event.containerId[0], 16);
            live.push_back({container, event.instanceId});
            later += frame > 30;
        }
        for (const auto& edit : edits)
        {
            for (const auto& [container, instance] : live)
            {
                double value[4]{};
                auto width = std::uint8_t{};
                if (container != edit.container || host->childValue(container.data(), instance, edit.node.data(), value, width) != Result::Ok)
                    continue;
                LIBERAFX_CHECK(value[0] == kLbEdited);
                ++checked;
            }
        }
    }
    LIBERAFX_CHECK(later != 0 && checked != 0);
}
} // namespace liberafx::program_inputs_tests

int main(int argc, char** argv)
{
    using namespace liberafx::program_inputs_tests;
    eachInstanceHasItsOwn();
    oneEditForTheGroup();
    theDebuggerSeesTheGraph();
    for (auto package = 1; package < argc; ++package) anEditWinsOverTheSpawnValue(argv[package]);
    std::cout << "Instances share their constants, and each keeps its own inputs.\n";
    return 0;
}
