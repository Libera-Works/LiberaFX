#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Vm/LbExecutionDebugProtocol.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <thread>
#include <vector>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

auto read(const std::string& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing compiler-produced LFXP fixture.");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
}

// #394: the plan of an effect in use, found by the bytes of its package.
void plans(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b)
{
    using liberafx::Result;
    using Plan = std::shared_ptr<const liberafx::host::EffectPlan>;
    auto known = liberafx::host::EffectPlans{};
    auto first = Plan{}, again = Plan{}, other = Plan{};
    auto edited = a; // the buffer of an asset that is loaded again in place
    require(known.get(a.data(), a.size(), first) == Result::Ok && known.get(edited.data(), edited.size(), again) == Result::Ok &&
        first && again == first && known.size() == 1, "The same bytes must give the same plan.");
    require(known.programIdentity(*first) == liberafx::host::ExecutionDebugProtocol::programIdentity(a.data(), a.size()) &&
        liberafx::host::processEffectPlans().programIdentity(*first) == 0, "A plan must tell the debugger the identity of its own bytes.");
    edited = b;
    require(known.get(edited.data(), edited.size(), other) == Result::Ok && other != first && known.size() == 2 &&
        other->package().parentBytecode != first->package().parentBytecode, "A changed package must not keep the old plan.");
    require(known.get(a.data(), a.size() / 2, again) == Result::InvalidBinary && !again && known.size() == 2, "Cut bytes must be refused.");
    const auto gone = std::weak_ptr<const liberafx::host::EffectPlan>(first);
    first.reset();
    require(gone.expired() && known.size() == 1, "A plan must go with its last user.");
    other.reset();
    require(known.size() == 0, "Nothing may stay without a user.");

    // Many threads start the same two effects at the same time, again and again.
    for (auto round = 0; round < 20; ++round)
    {
        auto got = std::vector<Plan>(8);
        auto threads = std::vector<std::thread>{};
        for (auto i = std::size_t{}; i < got.size(); ++i)
            threads.emplace_back([&, i] {
                const auto& bytes = i % 2 ? b : a;
                if (known.get(bytes.data(), bytes.size(), got[i]) != Result::Ok) got[i].reset();
            });
        for (auto& thread : threads) thread.join();
        for (auto i = std::size_t{}; i < got.size(); ++i)
            require(got[i] && got[i] == got[i % 2], "Threads that ask at the same time must get one plan.");
        require(known.size() == 2, "One plan for each effect.");
        threads.clear();
        for (auto& plan : got) threads.emplace_back([&plan] { plan.reset(); });
        for (auto& thread : threads) thread.join();
        require(known.size() == 0, "Nothing may stay after the last thread.");
    }
    // A plan may outlive the place that found it.
    {
        auto place = liberafx::host::EffectPlans{};
        require(place.get(a.data(), a.size(), first) == Result::Ok, "Load the plan.");
    }
    require(first && !first->package().parentBytecode.empty(), "The plan must stay with its user.");
}

auto main(int argc, char** argv) -> int
{
    try {
        require(argc == 7, "Usage: liberafx_spawnable_package_tests <compiler-produced .lfxp> <metadata .lfxp> <legacy .lfxp> <legacy-tail .lfxp> <gpu-programs .lfxp> <template-gameio .lfxp>");
        const auto bytes = read(argv[1]);
        auto package = liberafx::SpawnablePackage{};
        require(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == liberafx::Result::Ok,
            "Could not decode compiler-produced LFXP.");
        plans(bytes, read(argv[2]));
        require(package.packageVersion == liberafx::formatVersions::kLbSpawnablePackage && package.parentBytecode.size() > 0 &&
            package.templates.size() == 2 && package.destroyRoutes.size() == 1 &&
            package.onStartNodeId.has_value() && package.autoDestroyWhenIdle &&
            !package.rootRenderConfiguration.empty() &&
            package.rootGpuBlock.empty(),
            "Decoded LFXP lifecycle metadata is incomplete.");
        // Every input of the group a Destroy spawns is captured from the instance that ends.
        const auto target = std::find_if(package.templates.begin(), package.templates.end(), [&](const auto& item) {
            return package.destroyRoutes[0].targetContainerId == item.containerId;
        });
        require(target != package.templates.end() && !target->inputs.empty() &&
            package.destroyRoutes[0].captures.size() == target->inputs.size() &&
            std::any_of(package.templates.begin(), package.templates.end(), [&](const auto& item) {
                return package.destroyRoutes[0].sourceContainerId == item.containerId;
            }),
            "Decoded LFXP Destroy capture route is incorrect.");

        const auto rendered = [](const std::vector<std::uint8_t>& bytes) {
            auto block = liberafx::blocks::Block{};
            auto message = std::string{};
            return block.open(liberafx::blocks::kLbDrawBlock, bytes.data(), bytes.size(), message) == liberafx::blocks::BlockFault::None;
        };
        const auto metadataBytes = read(argv[2]);
        auto metadata = liberafx::SpawnablePackage{};
        require(liberafx::loadSpawnablePackage(metadataBytes.data(), metadataBytes.size(), metadata) ==
            liberafx::Result::Ok, "Could not decode LFXP metadata fixture.");
        require(!metadata.autoDestroyWhenIdle && metadata.hasDeferredSignals &&
            metadata.hasChildDeferredSignals && metadata.gameIoPorts.size() == 2 &&
            metadata.gameIoPorts[0].kind == 1 && metadata.gameIoPorts[0].width == 0 &&
            metadata.gameIoPorts[0].runtimeNodeIds.has_value() &&
            metadata.templates.size() == 1 && metadata.templates[0].inputs.size() == 1 &&
            metadata.templates[0].inputs[0].isLive &&
            metadata.templates[0].liveInputs.has_value() &&
            metadata.templates[0].capturedInputs.has_value() &&
            metadata.templates[0].signalInputs.has_value() &&
            metadata.templates[0].signalOutputs.has_value() &&
            metadata.templates[0].lifecycle.has_value() &&
            metadata.destroyRoutes.size() == 1 && metadata.destroyRoutes[0].delayNodeId.has_value() &&
            metadata.signalRoutes.size() == 1 &&
            rendered(metadata.rootRenderConfiguration) && rendered(metadata.templates[0].renderConfiguration) &&
            metadata.rootGpuBlock.empty(),
            "Decoded LFXP optional/runtime metadata is incomplete.");

        for (auto index : {3, 4})
        {
            auto legacyBytes = read(argv[index]);
            auto legacy = liberafx::SpawnablePackage{};
            require(liberafx::loadSpawnablePackage(legacyBytes.data(), legacyBytes.size(), legacy) ==
                liberafx::Result::UnsupportedBinary, "Legacy package version was accepted.");
        }

        const auto gpuBytes = read(argv[5]);
        auto gpu = liberafx::SpawnablePackage{};
        require(liberafx::loadSpawnablePackage(gpuBytes.data(), gpuBytes.size(), gpu) ==
            liberafx::Result::Ok && gpu.packageVersion == liberafx::formatVersions::kLbSpawnablePackage && gpu.templates.size() == 1 &&
            !gpu.rootGpuBlock.empty() && !gpu.templates[0].gpuBlock.empty(),
            "Could not decode the executable GPU package fixture.");
        const auto programs = [](const std::vector<std::uint8_t>& bytes) {
            auto block = liberafx::blocks::Block{};
            auto message = std::string{};
            require(block.open(liberafx::blocks::kLbGpuBlock, bytes.data(), bytes.size(), message) == liberafx::blocks::BlockFault::None, message.c_str());
            return block.table<liberafx::blocks::GpuProgramRecord>().size() != 0 && !block.table<liberafx::blocks::GpuContainerRecord>().empty()
                ? block.table<liberafx::blocks::GpuProgramRecord>()[0].nodeId : liberafx::blocks::Id{};
        };
        require(programs(gpu.rootGpuBlock) != liberafx::blocks::Id{} && programs(gpu.templates[0].gpuBlock) != liberafx::blocks::Id{} &&
            programs(gpu.rootGpuBlock) != programs(gpu.templates[0].gpuBlock),
            "Executable GPU programs were not kept separate by root/template scope.");

        const auto templateGameIoBytes = read(argv[6]);
        auto templateGameIoPackage = liberafx::SpawnablePackage{};
        require(liberafx::loadSpawnablePackage(templateGameIoBytes.data(), templateGameIoBytes.size(),
            templateGameIoPackage) == liberafx::Result::Ok,
            "Could not decode the intentionally malformed template Game I/O fixture.");
        auto rejectedHost = std::unique_ptr<liberafx::SpawnableHost>{};
        require(liberafx::SpawnableHost::create(std::move(templateGameIoPackage), {}, rejectedHost) ==
                liberafx::Result::InvalidBinary && !rejectedHost,
            "Native Spawnable host accepted named Game I/O inside a template program.");

        auto previous = package;
        auto truncated = bytes;
        truncated.pop_back();
        require(liberafx::loadSpawnablePackage(truncated.data(), truncated.size(), package) ==
            liberafx::Result::InvalidBinary && package.parentBytecode == previous.parentBytecode &&
            package.rootRenderConfiguration == previous.rootRenderConfiguration,
            "Truncated LFXP was accepted or changed the output package.");
        auto truncatedRoot = bytes;
        truncatedRoot.pop_back();
        for (auto index = 0; index < 8; ++index)
            truncatedRoot[8 + index] = static_cast<std::uint8_t>(
                static_cast<std::uint64_t>(truncatedRoot.size()) >> (8 * index));
        require(liberafx::loadSpawnablePackage(truncatedRoot.data(), truncatedRoot.size(), package) ==
            liberafx::Result::InvalidBinary && package.rootRenderConfiguration == previous.rootRenderConfiguration,
            "Truncated root payload changed the output package.");
        auto unsupported = bytes;
        unsupported[4] = 255;
        require(liberafx::loadSpawnablePackage(unsupported.data(), unsupported.size(), package) ==
            liberafx::Result::UnsupportedBinary && package.parentBytecode == previous.parentBytecode,
            "Unknown LFXP version was accepted or changed the output package.");
        // A block is checked when the package is loaded: the root's and the template's, wherever they stand in it.
        for (const auto* block : {&gpu.rootGpuBlock, &gpu.templates[0].gpuBlock, &gpu.rootRenderConfiguration, &gpu.templates[0].renderConfiguration})
        {
            const auto at = static_cast<std::size_t>(std::search(gpuBytes.begin(), gpuBytes.end(), block->begin(), block->end()) - gpuBytes.begin());
            require(at + block->size() <= gpuBytes.size(), "A block does not stand in its package as it was read.");
            const auto with = [&](std::size_t place, std::uint8_t value) {
                auto changed = gpuBytes;
                changed[at + place] = value;
                return liberafx::loadSpawnablePackage(changed.data(), changed.size(), package);
            };
            require(with(16, 0xff) == liberafx::Result::InvalidBinary && with(24, 1) == liberafx::Result::InvalidBinary &&
                with(0, 'X') == liberafx::Result::InvalidBinary && package.rootGpuBlock == previous.rootGpuBlock && package.rootRenderConfiguration == previous.rootRenderConfiguration,
                "A damaged block was accepted or changed the output package.");
            require(with(4, 2) == liberafx::Result::UnsupportedBinary && with(0, '{') == liberafx::Result::UnsupportedBinary &&
                package.rootGpuBlock == previous.rootGpuBlock && package.rootRenderConfiguration == previous.rootRenderConfiguration, "A block of another tool was accepted or changed the output package.");
        }
        auto mixed = bytes;
        mixed[4] = static_cast<std::uint8_t>(liberafx::formatVersions::kLbSpawnablePackage + 1);
        require(liberafx::loadSpawnablePackage(mixed.data(), mixed.size(), package) ==
            liberafx::Result::UnsupportedBinary, "Mismatched container/package versions were accepted.");
        std::cout << "Compiler-produced LFXP decode and malformed-input checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
