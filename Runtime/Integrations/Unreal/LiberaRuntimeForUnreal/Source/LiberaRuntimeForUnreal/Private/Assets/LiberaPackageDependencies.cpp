#include "LiberaPackageDependencies.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/PackageName.h"
#include "liberafx/LbSpawnablePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaDependencies, Log, All);

namespace
{
const TCHAR *LiberaDependencyCategory(uint8 category)
{
    switch (category)
    {
    case 1: return TEXT("particles");
    case 2: return TEXT("fields");
    case 3: return TEXT("fluids");
    case 4: return TEXT("game");
    case 5: return TEXT("points");
    default: return TEXT("");
    }
}
} // namespace

int32 LiberaReportPackageDependencies(const ULiberaSpawnableAsset &asset)
{
    const auto bytes = asset.GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    if (bytes.IsEmpty() || liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok) return 0;
    auto embedded = 0, resources = 0;
    TArray<FString> reads, publishes;
    for (const auto &item : package.dependencies)
    {
        const auto name = FString(UTF8_TO_TCHAR(item.name.c_str()));
        if (item.kind == 1) ++embedded;
        else if (item.kind == 2) ++resources;
        else if (item.kind == 3) reads.Add(FString::Printf(TEXT("%s %s"), LiberaDependencyCategory(item.category), *name));
        else if (item.kind == 4) publishes.Add(FString::Printf(TEXT("%s %s"), LiberaDependencyCategory(item.category), *name));
    }
    if (!package.dependencies.empty())
        UE_LOG(LogLiberaDependencies, Log, TEXT("LIBERA FX: %s depends on %d: %d embedded effect(s), %d resource(s); reads [%s]; publishes [%s]"),
               *asset.GetPathName(), static_cast<int32>(package.dependencies.size()), embedded, resources,
               *FString::Join(reads, TEXT(", ")), *FString::Join(publishes, TEXT(", ")));
    // Hard: the engine resources its renderers use. Unresolved: an object path with no package and no override.
    auto unresolved = 0;
    TArray<FLiberaPackageResourceOverride> keys;
    FString error;
    if (!asset.GetPackageResourceKeys(keys, error)) return 0;
    for (const auto &key : keys)
    {
        if (!FPackageName::IsValidObjectPath(key.Identity) || asset.FindResourceOverride(key.Identity, key.Kind)) continue;
        if (FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(key.Identity))) continue;
        ++unresolved;
        UE_LOG(LogLiberaDependencies, Warning,
               TEXT("LIBERA FX: %s needs %s, which does not exist. Restore it, export the effect for this project again, or set a resource override on the asset."),
               *asset.GetPathName(), *key.Identity);
    }
    return unresolved;
}
