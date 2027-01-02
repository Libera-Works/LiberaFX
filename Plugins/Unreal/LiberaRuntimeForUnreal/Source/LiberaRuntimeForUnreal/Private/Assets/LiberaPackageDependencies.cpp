#include "LiberaPackageDependencies.h"
#include "LiberaEditorServices.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/PackageName.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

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

// The package as the plays read it, so that it is read once for all. Null: it is broken.
std::shared_ptr<const liberafx::host::EffectPlan> LiberaDependencyPlan(const ULiberaSpawnableAsset &asset)
{
    const auto bytes = asset.GetPackageBytes();
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    if (!bytes.IsEmpty()) (void)liberafx::host::processEffectPlans().getImported(bytes.GetData(), static_cast<std::size_t>(bytes.Num()), plan);
    return plan;
}

bool LiberaZeroId(const std::array<std::uint8_t, 16> &id)
{
    for (const auto byte : id)
        if (byte != 0) return false;
    return true;
}

FString LiberaDependencyId(const std::array<std::uint8_t, 16> &id)
{
    return FString::Printf(TEXT("%08x-%04x-%04x-%04x-%02x%02x%02x%02x%02x%02x"),
                           (uint32(id[0]) << 24) | (uint32(id[1]) << 16) | (uint32(id[2]) << 8) | id[3], (uint32(id[4]) << 8) | id[5],
                           (uint32(id[6]) << 8) | id[7], (uint32(id[8]) << 8) | id[9], id[10], id[11], id[12], id[13], id[14], id[15]);
}

// An object path that names no package, that no override replaces and whose asset the import did not find either (it can have moved).
bool LiberaMissingObject(const ULiberaSpawnableAsset &asset, const FString &identity)
{
    if (asset.HasResourceOverride(identity) || asset.FindNamedResource(identity)) return false;
    return !FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(identity));
}

FString LiberaMissingText(const ULiberaSpawnableAsset &asset, const FString &identity)
{
    return FString::Printf(TEXT("%s needs %s, which does not exist. Restore it, export the effect for this project again, or set a resource override on the asset."),
                           *asset.GetPathName(), *identity);
}
} // namespace

TArray<FString> LiberaCheckPackageDependencies(const ULiberaSpawnableAsset &asset)
{
    TArray<FString> problems;
    const auto plan = LiberaDependencyPlan(asset);
    if (!plan) return problems;
    const auto &package = plan->package();
    TSet<FString> checked;
    // #217: the table's hard resources. An Unreal export names each by its object path; a display name means the
    // resource has no Unreal asset in this package. A path fallback (no id) that is not an object path is the
    // game's own (a built-in or a name it binds), so it is not checked.
    for (const auto &item : package.dependencies)
    {
        if (item.kind != 2 || item.strength != 0) continue;
        const auto name = FString(UTF8_TO_TCHAR(item.name.c_str()));
        if (FPackageName::IsValidObjectPath(name))
        {
            if (checked.Contains(name)) continue;
            checked.Add(name);
            if (LiberaMissingObject(asset, name)) problems.Add(LiberaMissingText(asset, name));
        }
        else if (!LiberaZeroId(item.id) && !name.StartsWith(TEXT("builtin:")))
            problems.Add(FString::Printf(TEXT("%s references the resource '%s' (%s), but the package names no Unreal asset for it. Bind the resource to an Unreal asset in the editor and export the effect for Unreal again."),
                                         *asset.GetPathName(), *name, *LiberaDependencyId(item.id)));
    }
    // The renderers' resource keys (#203 stage C), for what the table does not list: in the editor.
    TArray<FLiberaPackageResourceOverride> keys;
    FString error;
    if (auto* editor = ILiberaEditorServices::Get(); editor && editor->GetPackageResourceKeys(asset, keys, error))
        for (const auto &key : keys)
        {
            if (!FPackageName::IsValidObjectPath(key.Identity) || checked.Contains(key.Identity)) continue;
            checked.Add(key.Identity);
            if (asset.FindResourceOverride(key.Identity, key.Kind) == nullptr && LiberaMissingObject(asset, key.Identity))
                problems.Add(LiberaMissingText(asset, key.Identity));
        }
    return problems;
}

TArray<FString> LiberaNamedObjects(const ULiberaSpawnableAsset &asset)
{
    auto names = TArray<FString>{};
    const auto plan = LiberaDependencyPlan(asset);
    if (!plan) return names;
    const auto &package = plan->package();
    for (const auto &item : package.dependencies)
        if (const auto name = FString(UTF8_TO_TCHAR(item.name.c_str())); item.kind == 2 && item.strength == 0 && FPackageName::IsValidObjectPath(name))
            names.AddUnique(name);
    auto keys = TArray<FLiberaPackageResourceOverride>{};
    auto error = FString{};
    if (auto* editor = ILiberaEditorServices::Get(); editor && editor->GetPackageResourceKeys(asset, keys, error))
        for (const auto &key : keys)
            if (FPackageName::IsValidObjectPath(key.Identity)) names.AddUnique(key.Identity);
    return names;
}

int32 LiberaReportPackageDependencies(const ULiberaSpawnableAsset &asset)
{
    const auto plan = LiberaDependencyPlan(asset); // held here, so the check below does not read it again
    if (!plan) return 0;
    const auto &package = plan->package();
    TArray<FString> embedded, reads, publishes, libraries;
    auto resources = 0;
    for (const auto &item : package.dependencies)
    {
        const auto name = FString(UTF8_TO_TCHAR(item.name.c_str()));
        if (item.kind == 1) embedded.Add(name);
        else if (item.kind == 2) ++resources;
        else if (item.kind == 3) reads.Add(FString::Printf(TEXT("%s %s"), LiberaDependencyCategory(item.category), *name));
        else if (item.kind == 4) publishes.Add(FString::Printf(TEXT("%s %s"), LiberaDependencyCategory(item.category), *name));
        else if (item.kind == 5) libraries.Add(name); // #215/#227: a library asset (a hard one is inside the package)
    }
    if (!package.dependencies.empty())
        UE_LOG(LogLiberaDependencies, Log, TEXT("LIBERA FX: %s depends on %d: embedded effects [%s], %d resource(s), libraries [%s]; reads [%s]; publishes [%s]"),
               *asset.GetPathName(), static_cast<int32>(package.dependencies.size()), *FString::Join(embedded, TEXT(", ")), resources,
               *FString::Join(libraries, TEXT(", ")), *FString::Join(reads, TEXT(", ")), *FString::Join(publishes, TEXT(", ")));
    const auto problems = LiberaCheckPackageDependencies(asset);
    for (const auto &problem : problems) UE_LOG(LogLiberaDependencies, Warning, TEXT("LIBERA FX: %s"), *problem);
    return problems.Num();
}
