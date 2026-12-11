#include "LiberaAssetOverride.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaAssetOverride, Log, All);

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

bool LiberaGameHasAsset(liberafx::host::EngineAssetKind kind, const FString& identity,
    TConstArrayView<FLiberaSpawnableAssetBinding> bindings)
{
    check(IsInGameThread());
    // Same order as the renderer resolves: endpoint bindings, a loaded asset's resource overrides, then the path.
    for (const auto& binding : bindings)
        if (binding.Identity == identity && binding.Asset) return true;
    const auto resourceKind = kind == liberafx::host::EngineAssetKind::Model ? ELiberaPackageResourceKind::Model
        : kind == liberafx::host::EngineAssetKind::Texture ? ELiberaPackageResourceKind::Texture
        : ELiberaPackageResourceKind::Material;
    for (TObjectIterator<ULiberaSpawnableAsset> asset; asset; ++asset)
        if (asset->FindResourceOverride(identity, resourceKind)) return true;
    if (!FPackageName::IsValidObjectPath(identity)) return false;
    switch (kind)
    {
    case liberafx::host::EngineAssetKind::Model:
        return LoadObject<UStaticMesh>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    case liberafx::host::EngineAssetKind::Texture:
        return LoadObject<UTexture>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    default:
        return LoadObject<UMaterialInterface>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    }
}

#if !UE_BUILD_SHIPPING
namespace
{
// The "override active" marker: an on-screen line while any transferred package is in force, and a log line on
// every change. Development builds only; the registry lives until the game exits.
class FLiberaAssetOverrideMarker
{
public:
    FLiberaAssetOverrideMarker()
    {
        Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FLiberaAssetOverrideMarker::Tick), 0.5f);
    }
    ~FLiberaAssetOverrideMarker() { FTSTicker::RemoveTicker(Handle); }

private:
    bool Tick(float)
    {
        auto& overrides = liberafx::host::processAssetOverrides();
        const auto revision = overrides.revision();
        if (revision != Revision)
        {
            Revision = revision;
            auto names = FString{};
            for (const auto& info : overrides.list())
                names += FString::Printf(TEXT("%s%s"), names.IsEmpty() ? TEXT("") : TEXT(", "), UTF8_TO_TCHAR(info.label.c_str()));
            UE_LOG(LogLiberaAssetOverride, Display, TEXT("LIBERA FX: %d transferred asset override(s) active%s%s"),
                static_cast<int32>(overrides.size()), names.IsEmpty() ? TEXT("") : TEXT(": "), *names);
        }
        if (overrides.size() != 0 && GEngine)
            GEngine->AddOnScreenDebugMessage(static_cast<uint64>(0x4C46583134310000ull), 0.75f, FColor::Orange,
                FString::Printf(TEXT("LIBERA FX: %d transferred asset override(s) active (development build)"),
                    static_cast<int32>(overrides.size())));
        return true;
    }

    FTSTicker::FDelegateHandle Handle;
    uint64 Revision = 0;
};
}

void LiberaStartAssetOverrideMarker();
void LiberaStopAssetOverrideMarker();
static TUniquePtr<FLiberaAssetOverrideMarker> GLiberaAssetOverrideMarker;
void LiberaStartAssetOverrideMarker() { GLiberaAssetOverrideMarker = MakeUnique<FLiberaAssetOverrideMarker>(); }
void LiberaStopAssetOverrideMarker() { GLiberaAssetOverrideMarker.Reset(); }
#else
void LiberaStartAssetOverrideMarker() {}
void LiberaStopAssetOverrideMarker() {}
#endif
