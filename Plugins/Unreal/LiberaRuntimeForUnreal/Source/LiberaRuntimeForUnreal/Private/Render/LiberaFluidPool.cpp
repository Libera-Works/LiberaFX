// Fluid grid preallocation from a package (#123, docs/design/fluid-prealloc.md).
#include "LiberaFluidPool.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaAssetOverride.h"
#include "LiberaGpuFluidPool.h"
#include "LiberaQualityContext.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

namespace
{
using liberafx::gpu::FluidGridKey;

void AddKey(TArray<FLiberaFluidGridRequest>& requests, const FluidGridKey& key, uint32 copies)
{
    for (auto& request : requests)
        if (request.Key == key)
        {
            request.Count += copies;
            return;
        }
    requests.Add({key, copies});
}

// The grid sizes of one scope's fluids, read by Core (liberafx::gpu_payload::readGpuPayload).
bool ReadFluidKeys(const std::vector<std::uint8_t>& containers, const std::vector<std::uint8_t>& programs,
    const std::vector<std::uint8_t>& renderConfiguration, uint32 copies, TArray<FLiberaFluidGridRequest>& requests)
{
    auto payload = liberafx::gpu_payload::ScopePayload{};
    const auto scope = liberafx::gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(),
        renderConfiguration.data(), renderConfiguration.size()};
    if (liberafx::gpu_payload::readGpuPayload(scope, payload) != liberafx::Result::Ok) return false;
    for (const auto& fluid : payload.fluids2D) AddKey(requests, liberafx::gpu::fluidGridKey(fluid.settings), copies);
    for (const auto& volume : payload.fluids3D) AddKey(requests, liberafx::gpu::fluidGridKey(volume.settings), copies);
    return true;
}
}

int32 ULiberaFluidPoolLibrary::PrewarmFluids(ULiberaSpawnableAsset* Package, int32 Copies)
{
    check(IsInGameThread());
    if (!Package || Copies < 1) return -1;
    const auto played = LiberaPlayedPackage(*Package); // #141: the package the next effect will play
    const auto bytes = played.Bytes;
    auto package = liberafx::SpawnablePackage{};
    if (bytes.IsEmpty() || liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok)
        return -1;
    const auto copies = uint32(FMath::Min(Copies, 64));
    auto requests = TArray<FLiberaFluidGridRequest>{};
    if (!ReadFluidKeys(package.rootGpuContainersJson, package.rootGpuProgramsJson, package.rootRenderConfiguration, copies,
            requests)) return -1;
    for (const auto& entry : package.templates)
        if (!ReadFluidKeys(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration, copies, requests))
            return -1;
    auto total = int32{};
    for (const auto& request : requests) total += int32(request.Count);
    ApplyLiberaFluidPoolProfile();
    LiberaPrewarmFluidGrids(MoveTemp(requests));
    return total;
}

void ULiberaFluidPoolLibrary::TrimFluidPool()
{
    LiberaTrimFluidPool();
}

FLiberaFluidPoolStatistics ULiberaFluidPoolLibrary::GetFluidPoolStatistics()
{
    const auto source = LiberaReadFluidPoolStatistics();
    auto result = FLiberaFluidPoolStatistics{};
    result.Allocations = int64(source.allocations);
    result.Reuses = int64(source.reuses);
    result.Drops = int64(source.drops);
    result.Evictions = int64(source.evictions);
    result.Live = int32(source.live);
    result.Idle = int32(source.idle);
    result.LiveBytes = int64(source.liveBytes);
    result.IdleBytes = int64(source.idleBytes);
    return result;
}

void ApplyLiberaFluidPoolProfile()
{
    // Without the key the capacity is left as it is (unlimited, or what the game set).
    const auto mebibytes = LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::FluidMemoryMiB), MAX_uint64);
    if (mebibytes == MAX_uint64) return;
    LiberaSetFluidPoolCapacity(mebibytes > MAX_uint64 / (1024ull * 1024) ? MAX_uint64 : mebibytes * 1024ull * 1024);
}
