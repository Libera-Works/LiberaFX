#include "LiberaRendererCheck.h"

#include "HAL/IConsoleManager.h"
#include "LiberaSpawnableAsset.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "MaterialShared.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRendererCheck, Log, All);

namespace LiberaRendererCheck
{
FSettings FSettings::OfProject()
{
    const auto value = [](const TCHAR* name)
    {
        const auto* variable = IConsoleManager::Get().FindConsoleVariable(name);
        return variable ? variable->GetInt() : 0;
    };
    auto settings = FSettings{};
    settings.Forward = value(TEXT("r.ForwardShading")) != 0;
    settings.DBuffer = value(TEXT("r.DBuffer")) != 0;
    settings.MobileDeferred = value(TEXT("r.Mobile.ShadingPath")) == 1;
    return settings;
}

TArray<FString> GBufferTextures(const UMaterialInterface& material)
{
    auto names = TArray<FString>{};
    const auto* base = material.GetMaterial();
    if (!base) return names;
    auto nodes = TArray<UMaterialExpressionSceneTexture*>{};
    base->GetAllExpressionsInMaterialAndFunctionsOfType(nodes);
    // The list by which Unreal itself refuses the material.
    const auto mask = static_cast<uint64>(FMaterialCompilationOutput::GetGBufferMask());
    for (const auto* node : nodes)
    {
        const auto id = static_cast<int32>(node->SceneTextureId.GetValue());
        if (((mask >> id) & 1) != 0) names.AddUnique(StaticEnum<ESceneTextureId>()->GetDisplayNameTextByValue(id).ToString());
    }
    return names;
}

TArray<FString> Problems(TConstArrayView<uint8> bytes, const FSettings& settings)
{
    auto problems = TArray<FString>{};
    auto package = liberafx::SpawnablePackage{};
    const auto count = static_cast<std::size_t>(bytes.Num());
    if (liberafx::loadSpawnablePackage(bytes.GetData(), count, package) != liberafx::Result::Ok) return problems;
    auto needs = std::uint32_t{};
    liberafx::readPackageNeeds(bytes.GetData(), count, settings.Forward ? "forward" : "deferred", needs);
    if (settings.Forward && !settings.DBuffer && (needs & liberafx::kLbNeedsDecals) != 0)
        problems.Add(TEXT("Decals: with Forward Shading, Unreal draws decals only while DBuffer Decals is on (Project Settings > Rendering)."));

    const auto checked = [&](const char* renderer) { return liberafx::checksRenderer(package, renderer); };
    auto without = TArray<FString>{};
    if (settings.Forward || checked("forward")) without.Add(TEXT("Unreal Forward"));
    if (!settings.MobileDeferred && checked("mobile")) without.Add(TEXT("Unreal Mobile"));
    auto assets = std::vector<liberafx::host::EngineAssetReference>{};
    if (without.IsEmpty() || liberafx::host::packageEngineAssets(bytes.GetData(), count, assets) != liberafx::Result::Ok) return problems;
    for (const auto& asset : assets)
    {
        if (asset.kind != liberafx::host::EngineAssetKind::Material) continue;
        const auto* material = LoadObject<UMaterialInterface>(nullptr, UTF8_TO_TCHAR(asset.path.c_str()), nullptr, LOAD_NoWarn | LOAD_Quiet);
        const auto textures = material ? GBufferTextures(*material) : TArray<FString>{};
        if (textures.IsEmpty()) continue;
        problems.Add(FString::Printf(TEXT("the material %s reads the scene's %s (Scene Texture). %s none; Unreal draws its default material there."),
            *material->GetName(), *FString::Join(textures, TEXT(", ")),
            without.Num() == 1 ? *(without[0] + TEXT(" has")) : *(without[0] + TEXT(" and ") + without[1] + TEXT(" have"))));
    }
    return problems;
}

void Report(const ULiberaSpawnableAsset& asset)
{
    const auto bytes = asset.GetPackageBytes();
    for (const auto& problem : Problems(MakeArrayView(bytes), FSettings::OfProject()))
        UE_LOG(LogLiberaRendererCheck, Warning, TEXT("LIBERA FX: %s: %s"), *asset.GetName(), *problem);
}
}
