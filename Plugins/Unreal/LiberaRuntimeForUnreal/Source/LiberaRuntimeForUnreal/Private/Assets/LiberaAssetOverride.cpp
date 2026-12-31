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
