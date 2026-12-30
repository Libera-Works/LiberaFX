// #290 (docs/design/global-game-io.md §4): a running effect keeps its store. While it advances alone its reader is out of its
// ports and comes back at the end, so another store that was accepted in between would be lost. Game code runs inside an
// advance only as a custom node; Signals to the game are read after it. Below the C ABI, whose lock refuses such calls before.
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace liberafx;

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
auto read(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing fixture " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct Attempts final {
    SpawnableHost* host = nullptr;
    std::shared_ptr<GlobalGameIo> other;
    EffectWorld* world = nullptr;
    std::vector<Result> another, none, joined;
};

auto attempt(CustomNodeInvocation& call) noexcept -> Result
{
    auto& to = *static_cast<Attempts*>(call.context);
    to.another.push_back(to.host->setGlobalGameIo(to.other));
    to.none.push_back(to.host->setGlobalGameIo(nullptr));
    auto frame = EffectFrame{};
    frame.host = to.host;
    to.joined.push_back(to.world->advance(&frame, 1, 0));
    call.selectedBranch = 0;
    return Result::Ok;
}

auto struck(SpawnableHost& host) -> int
{
    auto count = 0;
    for (auto event = NamedIoEvent{}; host.popGameIoEvent(event);) count += event.kind == NamedIoKind::OutputSignal;
    return count;
}

void run(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "Called.lfxp");
    const auto list = read(folder / "list.lfxsettings");
    auto block = std::vector<std::uint8_t>{};
    auto error = std::string{};
    require(convertGlobalList({reinterpret_cast<const char*>(list.data()), list.size()}, block, error), "the list");
    const auto strike = GlobalId{0xb1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x47, 0x89, 0x8a, 0xbc, 0xde, 0xf0, 0x12, 0x34, 0x56, 0x78};
    auto first = std::shared_ptr<GlobalGameIo>{}, second = first, third = first;
    for (auto* store : {&first, &second, &third})
        require(GlobalGameIo::create(*store) == Result::Ok &&
                    (*store)->loadList(block.data(), block.size()) == Result::Ok, "a store");
    auto world = std::unique_ptr<EffectWorld>{};
    require(EffectWorld::create({}, world) == Result::Ok && world->setGlobalGameIo(third) == Result::Ok, "a world");

    auto attempts = Attempts{};
    attempts.other = second;
    attempts.world = world.get();
    auto route = CustomNodeDescriptor{}; // Core/examples/CustomNodes/CustomRoute.json
    constexpr std::uint8_t kLbRoute[16]{0xc3, 0xde, 0x33, 0x77, 0x59, 0xae, 0x4a, 0x2d, 0x89, 0x91, 0x7f, 0x38, 0xe5, 0xd8, 0x21, 0x12};
    std::copy(std::begin(kLbRoute), std::end(kLbRoute), route.typeId);
    route.abiVersion = 1;
    route.execution = CustomExecution::Signal;
    route.inputCount = 1;
    route.inputTypes[0] = 1;
    route.branchCount = 2;
    route.context = &attempts;
    route.function = attempt;
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok, "the package");
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), {}, &route, 1, host) == Result::Ok, "the effect");
    attempts.host = host.get();

    require(host->setGlobalGameIo(first) == Result::Ok && host->advance(0, 0) == Result::Ok, "start");
    require(first->fireSignal(strike, nullptr, 0) == Result::Ok && host->advance(0.1, 0.1) == Result::Ok, "the Signal");
    require(host->advance(0.2, 0.1) == Result::Ok, "a step later");
    require(attempts.another.size() == 2, "both custom nodes ran: " + std::to_string(attempts.another.size()));
    for (auto index = std::size_t{}; index < 2; ++index)
    {
        const auto when = std::string(index ? ", inside the step" : ", while the Signal is taken");
        require(attempts.another[index] == Result::Busy, "another store is refused" + when);
        require(attempts.none[index] == Result::Busy, "no store is refused" + when);
        require(attempts.joined[index] == Result::Busy, "a world with a store is refused" + when);
    }
    require(struck(*host) == 1, "one Signal");
    // It still has the first store and no other.
    require(second->fireSignal(strike, nullptr, 0) == Result::Ok && third->fireSignal(strike, nullptr, 0) == Result::Ok &&
                host->advance(0.3, 0.1) == Result::Ok && struck(*host) == 0, "the refused stores are not heard");
    require(first->fireSignal(strike, nullptr, 0) == Result::Ok && host->advance(0.4, 0.1) == Result::Ok && struck(*host) == 1, "the first one is");
    // Between two advances the store may change.
    require(host->setGlobalGameIo(second) == Result::Ok && second->fireSignal(strike, nullptr, 0) == Result::Ok &&
                first->fireSignal(strike, nullptr, 0) == Result::Ok && host->advance(0.5, 0.1) == Result::Ok && struck(*host) == 1, "then the new one alone");
}
}

int main()
{
    const auto* folder = std::getenv("LIBERAFX_GLOBAL_GAMEIO_FIXTURES");
    if (!folder || !*folder)
    {
        std::cout << "SKIP Global Game I/O from a custom node: LIBERAFX_GLOBAL_GAMEIO_FIXTURES is not set\n";
        return 77;
    }
    try
    {
        run(folder);
        std::cout << "PASS Global Game I/O from a custom node: a running effect keeps its store\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cout << "FAIL " << error.what() << "\n";
        return 1;
    }
}
