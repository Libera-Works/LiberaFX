#if WITH_DEV_AUTOMATION_TESTS

#include "LibraSpawnableComponent.h"
#include "LibraSpawnableRenderState.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonMaterialResolutionTest,
    "Libra.Runtime.Rendering.CpuRibbonMaterialResolution",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonMaterialResolutionTest::RunTest(const FString&)
{
    auto* owner = NewObject<ULibraSpawnableComponent>();
    auto* expected = NewObject<UMaterial>(owner);
    auto state = FLibraSpawnableRenderState(*owner);
    const auto path = FString(TEXT("/Game/LibraFixture/Material.Material"));
    auto binding = FLibraSpawnableAssetBinding{};
    binding.Identity = path;
    binding.Asset = expected;
    owner->AssetBindings.Add(binding);
    auto* result = static_cast<UMaterialInterface*>(nullptr);
    TestTrue(TEXT("Material uses the existing component binding resolver"),
        state.ResolvePrivateRibbonMaterial(path, result));
    TestTrue(TEXT("Resolved material is the bound object"), result == expected);
    owner->AssetBindings.Add(binding);
    TestFalse(TEXT("Duplicate identity fails rather than selecting a material"),
        state.ResolvePrivateRibbonMaterial(path, result));
    TestTrue(TEXT("Failure leaves output unchanged"), result == expected);
    owner->AssetBindings.Pop();
    owner->AssetBindings[0].Asset = owner;
    TestFalse(TEXT("Wrong asset type does not fall back"),
        state.ResolvePrivateRibbonMaterial(path, result));
    TestFalse(TEXT("Non-object-path format is rejected"),
        state.ResolvePrivateRibbonMaterial(TEXT("builtin:white"), result));
    owner->AssetBindings.Reset();
    auto* materialPackage = CreatePackage(TEXT("/Game/LibraCpuRibbonResolutionTransient"));
    auto* approved = NewObject<UMaterial>(materialPackage, TEXT("Approved"), RF_Transient);
    const auto approvedPath = approved->GetPathName();
    result = nullptr;
    TestTrue(TEXT("Approved exact-path material needs no duplicate component binding"),
        state.ResolvePrivateRibbonMaterial(approvedPath, result, approved));
    TestTrue(TEXT("The pinned approved material is used"), result == approved);
    TestFalse(TEXT("A mismatched approved path cannot be substituted"),
        state.ResolvePrivateRibbonMaterial(path, result, approved));
    auto conflict = FLibraSpawnableAssetBinding{};
    conflict.Identity = approvedPath;
    conflict.Asset = owner;
    owner->AssetBindings.Add(conflict);
    TestFalse(TEXT("A wrong-type explicit binding never falls back to the approved material"),
        state.ResolvePrivateRibbonMaterial(approvedPath, result, approved));
    return true;
}

#endif
