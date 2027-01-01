#include "LiberaAssetOverride.h"
#include "LiberaSpawnableAsset.h"

FLiberaPlayedPackage LiberaPlayedPackage(const ULiberaSpawnableAsset& asset)
{
    auto played = FLiberaPlayedPackage{asset.GetPackageBytes(), nullptr};
#if !UE_BUILD_SHIPPING
    auto& overrides = liberafx::host::processAssetOverrides();
    if (overrides.size() == 0 || played.Bytes.IsEmpty()) return played;
    if (auto found = overrides.find(played.Bytes.GetData(), static_cast<std::size_t>(played.Bytes.Num())))
    {
        played.Bytes = TConstArrayView<uint8>(found->bytes.data(), static_cast<int32>(found->bytes.size()));
        played.Override = MoveTemp(found);
    }
#endif
    return played;
}

liberafx::Result LiberaReadPlayedPackage(const ULiberaSpawnableAsset& asset, const FLiberaPlayedPackage& played,
    std::shared_ptr<const liberafx::host::EffectPlan>& plan, FString& problem)
{
    auto& plans = liberafx::host::processEffectPlans();
    const auto name = std::string(TCHAR_TO_UTF8(*asset.GetName()));
    auto said = std::string{};
    const auto reading = liberafx::PackageReading{name, &said};
    const auto* bytes = played.Bytes.GetData();
    const auto count = static_cast<std::size_t>(played.Bytes.Num());
    const auto result = played.Override ? plans.get(bytes, count, plan, reading) : plans.getImported(bytes, count, plan, reading);
    problem = UTF8_TO_TCHAR(said.c_str());
    return result;
}
