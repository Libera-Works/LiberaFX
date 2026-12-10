// Fluid grid preallocation from a package (#123, docs/design/fluid-prealloc.md).
#include "LiberaFluidPool.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaGpuFluidPool.h"
#include "LiberaQualityContext.h"
#include "LiberaFluid3DJson.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "liberafx/LbRuntimeProfile.h"
#include "liberafx/LbSpawnablePackage.h"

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

// The grid sizes of one GPU manifest: fluidPrograms[].settings width/height, fluid3DPrograms[].settings.
bool ReadFluidKeys(const std::vector<std::uint8_t>& bytes, uint32 copies, TArray<FLiberaFluidGridRequest>& requests)
{
    if (bytes.empty()) return true;
    const auto converted = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    auto reader = TJsonReaderFactory<>::Create(FString(converted.Length(), converted.Get()));
    auto root = TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(reader, root) || !root.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>>* fluids = nullptr;
    if (root->TryGetArrayField(TEXT("fluidPrograms"), fluids))
        for (const auto& value : *fluids)
        {
            const auto program = value.IsValid() ? value->AsObject() : nullptr;
            const TSharedPtr<FJsonObject>* settings = nullptr;
            auto width = uint32{}, height = uint32{};
            if (!program || !program->TryGetObjectField(TEXT("settings"), settings) ||
                !LiberaReadFluid3DInteger(*settings, TEXT("width"), 8, 1024, width) ||
                !LiberaReadFluid3DInteger(*settings, TEXT("height"), 8, 1024, height)) return false;
            AddKey(requests, {liberafx::gpu::FluidGridKind::Fluid2D, width, height, 1}, copies);
        }
    const TArray<TSharedPtr<FJsonValue>>* volumes = nullptr;
    if (root->TryGetArrayField(TEXT("fluid3DPrograms"), volumes))
        for (const auto& value : *volumes)
        {
            const auto program = value.IsValid() ? value->AsObject() : nullptr;
            const TSharedPtr<FJsonObject>* settings = nullptr;
            auto indices = TArray<int32>{};
            auto parsed = liberafx::gpu::Fluid3DSettings{};
            if (!program || !program->TryGetObjectField(TEXT("settings"), settings) ||
                !LiberaReadFluid3DWorldFieldIndices(program, indices) ||
                !LiberaReadFluid3DSettings(*settings, indices.IsEmpty() ? nullptr : &indices, parsed)) return false;
            AddKey(requests, liberafx::gpu::fluidGridKey(parsed), copies);
        }
    return true;
}
}

int32 ULiberaFluidPoolLibrary::PrewarmFluids(ULiberaSpawnableAsset* Package, int32 Copies)
{
    check(IsInGameThread());
    if (!Package || Copies < 1) return -1;
    const auto bytes = Package->GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    if (bytes.IsEmpty() || liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok)
        return -1;
    const auto copies = uint32(FMath::Min(Copies, 64));
    auto requests = TArray<FLiberaFluidGridRequest>{};
    if (!ReadFluidKeys(package.rootGpuProgramsJson, copies, requests)) return -1;
    for (const auto& entry : package.templates)
        if (!ReadFluidKeys(entry.gpuProgramsJson, copies, requests)) return -1;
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
