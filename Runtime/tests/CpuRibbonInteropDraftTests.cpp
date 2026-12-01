#include "../Core/LbCpuRibbonInteropDraftInternal.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbSpawnablePackage.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using namespace liberafx;
using namespace liberafx::ribbon_interop_draft;
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
static_assert(sizeof(LibraRibbonDraftLimits) == 88);
static_assert(sizeof(LibraRibbonDraftScope) == 40);
static_assert(sizeof(LibraRibbonDraftKey) == 56);
static_assert(sizeof(LibraRibbonDraftPath) == 16);
static_assert(sizeof(LibraRibbonDraftPacket) == 40);
static_assert(sizeof(LibraRibbonDraftDiagnostic) == 248);
static_assert(offsetof(LibraRibbonDraftPacket, mode) == 24);
static_assert(offsetof(LibraRibbonDraftDiagnostic, available) == 64);
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cout << "SKIP: pass a compiler-produced root CPU fixture with distinct live positions.\n";
        return 77;
    }
    try
    {
        require(libra_ribbon_draft_abi_version() == 1, "Wrong draft ABI version.");
        auto file = std::ifstream(argv[1], std::ios::binary);
        require(file.good(), "Cannot read fixture.");
        const auto bytes = std::vector<std::uint8_t>{
            std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        auto package = SpawnablePackage{};
        require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok &&
            package.cpuPrograms.size() > 24, "No CPU program.");
        auto scope = LibraRibbonDraftScope{};
        std::copy_n(package.cpuPrograms.data() + 8, 16, scope.system);
        package.autoDestroyWhenIdle = false;
        auto options = SpawnableHostOptions{};
        options.cpuTopologyJournal = true;
        options.cpuTopologyJournalCapacityPerSystem = 1024;
        options.cpuTopologyRequireCoordinator = true;
        auto descriptorCount = std::size_t{};
        const auto descriptors = cpuEmitterNodes(descriptorCount);
        auto raw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, options, descriptors, descriptorCount, raw) == Result::Ok,
            "Cannot create host.");
        auto host = std::shared_ptr<SpawnableHost>{std::move(raw)};
        require(host->advance(0, 0) == Result::Ok, "Cannot start host.");
        auto context = std::uint64_t{};
        auto secondContext = std::uint64_t{};
        require(registerHost(host, 1, context) == Result::Ok &&
            registerHost(host, 1, secondContext) == Result::InvalidHandle && !secondContext,
            "Duplicate host context accepted.");
        const auto limits = LibraRibbonDraftLimits{1024, 256, 256, 8, 256, 512, 256, 2048, 6144, 1, 512};
        auto lease = std::uint64_t{}, sameLease = std::uint64_t{};
        require(libra_ribbon_draft_acquire(context, &scope, 7, &limits, &lease) == LIBRA_OK && lease &&
            libra_ribbon_draft_acquire(context, &scope, 7, &limits, &sameLease) == LIBRA_OK &&
            lease == sameLease, "Did not reuse scope lifetime.");
        require(libra_ribbon_draft_close(context) == LIBRA_BUSY &&
            libra_ribbon_draft_retire(context, lease) == LIBRA_BUSY, "Live scope was released.");
        const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
        require(libra_ribbon_draft_update(context, lease, 1, &plane, 0, nullptr, 0, 1, 1) == LIBRA_OK,
            "Update failed.");
        auto first = LibraRibbonDraftPacket{};
        require(libra_ribbon_draft_info(context, lease, &first) == LIBRA_OK &&
            first.vertexCount >= 4 && first.indexCount >= 6, "No fixture geometry.");
        auto paths = std::vector<LibraRibbonDraftPath>(first.pathCount);
        auto vertices = std::vector<LibraSpriteVertex>(first.vertexCount);
        auto indices = std::vector<std::uint32_t>(first.indexCount);
        auto copied = LibraRibbonDraftPacket{};
        copied.epoch = 123;
        vertices[0].x = 321;
        require(libra_ribbon_draft_copy(context, lease, first.epoch, first.revision + 1,
            paths.data(), first.pathCount, vertices.data(), first.vertexCount,
            indices.data(), first.indexCount, &copied) == LIBRA_NOT_READY &&
            copied.epoch == 123 && vertices[0].x == 321, "Stale copy wrote output.");
        require(libra_ribbon_draft_copy(context, lease, first.epoch, first.revision,
            paths.data(), first.pathCount, vertices.data(), 0, indices.data(), first.indexCount, &copied)
            == LIBRA_INSUFFICIENT_WORK && vertices[0].x == 321, "Short copy wrote output.");
        require(libra_ribbon_draft_copy(context, lease, first.epoch, first.revision,
            reinterpret_cast<LibraRibbonDraftPath*>(vertices.data()), first.pathCount,
            vertices.data(), first.vertexCount, indices.data(), first.indexCount, &copied)
            == LIBRA_INVALID_ARGUMENT && vertices[0].x == 321, "Overlapping copy wrote output.");
        auto unaligned = reinterpret_cast<std::uint32_t*>(
            reinterpret_cast<std::uint8_t*>(indices.data()) + 1);
        require(libra_ribbon_draft_copy(context, lease, first.epoch, first.revision,
            paths.data(), first.pathCount, vertices.data(), first.vertexCount,
            unaligned, first.indexCount, &copied) == LIBRA_INVALID_ARGUMENT &&
            vertices[0].x == 321, "Misaligned copy wrote output.");
        require(libra_ribbon_draft_copy(context, lease, first.epoch, first.revision,
            paths.data(), first.pathCount, vertices.data(), first.vertexCount,
            indices.data(), first.indexCount, &copied) == LIBRA_OK &&
            copied.epoch == first.epoch && copied.revision == first.revision, "Copy failed.");
        require(libra_ribbon_draft_update(context, lease, 2, &plane, 1, nullptr, 0, 1, 1) == LIBRA_OK,
            "Cross rebuild failed.");
        auto cross = LibraRibbonDraftPacket{};
        require(libra_ribbon_draft_info(context, lease, &cross) == LIBRA_OK &&
            cross.epoch == first.epoch && cross.revision > first.revision && cross.mode == 1,
            "Same-epoch revision or mode wrong.");
        require(libra_ribbon_draft_update(context, lease, 1, &plane, 9, nullptr, 0, 1, 1)
            == LIBRA_INVALID_ARGUMENT &&
            libra_ribbon_draft_info(context, lease, &cross) == LIBRA_NOT_READY &&
            libra_ribbon_draft_retry(context, lease) == LIBRA_NOT_READY, "Invalid update revived old packet.");
        auto keys = std::array<LibraRibbonDraftKey, 2>{};
        require(libra_ribbon_draft_update(context, lease, 1, &plane, 0, keys.data(), 2, 1, 1)
            == LIBRA_INSUFFICIENT_WORK, "Key storage shortage was not reported.");
        auto diagnostic = LibraRibbonDraftDiagnostic{};
        require(libra_ribbon_draft_diagnostic(context, lease, &diagnostic) == LIBRA_OK &&
            diagnostic.required.profileKeys == 2 && diagnostic.shortages == (1u << 9) &&
            !(diagnostic.flags & 8u), "Key conversion shortage diagnostic is unsafe.");
        require(stopAndRetire(context) == Result::Ok, "Could not stop and retire host.");
        require(libra_ribbon_draft_retire(context, lease) == LIBRA_INVALID_HANDLE,
            "Stopped lease remained usable.");
        require(libra_ribbon_draft_close(context) == LIBRA_OK, "Close failed.");
        require(libra_ribbon_draft_info(context, lease, &first) == LIBRA_INVALID_HANDLE,
            "Stale context was accepted.");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
