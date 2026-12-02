#if WITH_DEV_AUTOMATION_TESTS
#include "LibraGpuRibbonFactory.h"
#include "LibraGpuRibbonDiagnosticFactory.h"
#include "LibraGpuRibbonCookedFactory.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "Assets/LibraRibbonMaterialAuthority.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonImportBoundaryTest,
    "Libra.Editor.Assets.PrivateGpuRibbonImportBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonImportBoundaryTest::RunTest(const FString&)
{
    const auto factory = NewObject<ULibraGpuRibbonFactory>();
    TestFalse(TEXT("Internal LFGD source fixture has no automatic artist importer"), factory->FactoryCanImport(TEXT("explicit.lfgd")));
    TestFalse(TEXT("CPU package is not routed to GPU importer"), factory->FactoryCanImport(TEXT("explicit.lfxp")));
    TestFalse(TEXT("Companion alone is not a GPU payload"), factory->FactoryCanImport(TEXT("explicit.lfxribbon.json")));
    TestFalse(TEXT("Legacy GPU input is not silently upgraded"), factory->FactoryCanImport(TEXT("explicit.lfxgpu")));
    TestFalse(TEXT("Project anchor is not inferred"), bool(factory->ProjectAuthority));
    TestFalse(TEXT("System UUID is not inferred"), factory->ExpectedSystemId.IsValid());
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    auto error = FString{};
    TestFalse(TEXT("Missing independent expectations reject before filesystem/project writes"),
        factory->ImportPairInto(*asset, TEXT("not-read.lfgd"), {}, {}, error));
    TestFalse(TEXT("Rejected import has a diagnostic"), error.IsEmpty());
    TestTrue(TEXT("Rejected import creates no delivery identity"), asset->GetPrivateRibbonDelivery() == nullptr);
    TestTrue(TEXT("Rejected import supplies no fake import provenance"), asset->ImportedRibbonDeliverySha256.IsEmpty());
    const auto diagnosticFactory = NewObject<ULibraGpuRibbonDiagnosticFactory>();
    TestFalse(TEXT("Ordinary .lfxp automatic import never selects GPU diagnostic"), diagnosticFactory->FactoryCanImport(TEXT("explicit.lfxp")));
    TestFalse(TEXT("Old LFGD never selects GPU diagnostic"), diagnosticFactory->FactoryCanImport(TEXT("explicit.lfgd")));
    const auto diagnostic = NewObject<ULibraGpuRibbonDiagnosticAsset>();
    TestFalse(TEXT("Reimport without accepted diagnostic rejects without reading project/files"),
        diagnosticFactory->ReimportFromFile(*diagnostic, TEXT("missing.lfxp"), error));
    TestFalse(TEXT("Diagnostic reimport failure remains visible"), diagnostic->LastImportError.IsEmpty());
    TestTrue(TEXT("Rejected diagnostic reimport fabricates no raw source"), diagnostic->GetSource() == nullptr);
    TestTrue(TEXT("Rejected diagnostic reimport does not change saved import path"), diagnostic->AssetImportData == nullptr);
    const auto cookedFactory = NewObject<ULibraGpuRibbonCookedFactory>();
    cookedFactory->Material = NewObject<UMaterialInstanceConstant>();
    TestTrue(TEXT("Existing cooked owner form accepts an exact constant-instance reference"),
        cookedFactory->Material->IsA<UMaterialInstanceConstant>());
    cookedFactory->Material = nullptr;
    TestFalse(TEXT("Automatic .lfxp import never selects cooked GPU v9"), cookedFactory->FactoryCanImport(TEXT("explicit.lfxp")));
    TestFalse(TEXT("Trusted source is not inferred from incoming file"), cookedFactory->bOwnerIndependentlyReviewedTrustedArtifact);
    TestFalse(TEXT("Material contract is not inferred from imported binding"), cookedFactory->bOwnerApprovesRestrictedMaterialContract);
    TestFalse(TEXT("Immutable host is not inferred"), cookedFactory->bTrustedImmutableCookedHostApproved);
    TestFalse(TEXT("Code lifetime is not inferred"), cookedFactory->bNativeOwnerCodeLifetimeApproved);
    const auto cooked = NewObject<ULibraGpuRibbonCookedAsset>();
    const auto limitations = cooked->GetClass()->FindPropertyByName(
        GET_MEMBER_NAME_CHECKED(ULibraGpuRibbonCookedAsset, Limitations));
    TestTrue(TEXT("Saved old assets cannot restore obsolete GPU precision/placement claims"),
        limitations && limitations->HasAnyPropertyFlags(CPF_Transient));
    TestFalse(TEXT("Cooked reimport rejects missing source before file reads"),
        cookedFactory->ReimportFromFile(*cooked, TEXT("not-read.lfxp"), error));
    TestTrue(TEXT("Failed cooked reimport changes neither bytes nor saved path"),
        cooked->GetPrivateRibbonDelivery() == nullptr && cooked->AssetImportData == nullptr);
    TestNull(TEXT("Failed cooked import creates no authority"), cooked->GetAuthority());
    TestFalse(TEXT("Cooked registration cannot turn self consistency into owner approval"),
        cookedFactory->RegisterTrustedArtifact(*cooked, error));
    TestNull(TEXT("Rejected owner registration remains disarmed"), cooked->GetAuthority());
    return true; // No application, world, settings or RHI initialization.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialContractBoundaryTest,
    "Libra.Editor.Assets.GpuConstantMaterialContractBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialContractBoundaryTest::RunTest(const FString&)
{
    const auto base = NewObject<UMaterial>();
    base->StateId = FGuid::NewGuid();
    base->MaterialDomain = MD_Surface;
    base->BlendMode = BLEND_Translucent;
    base->SetShadingModel(MSM_Unlit);
    const auto instance = NewObject<UMaterialInstanceConstant>();
    instance->Parent = base;
    instance->UpdateOverridableBaseProperties(); // Metadata only, not a render-resource capture.
    const auto authority = NewObject<ULibraRibbonMaterialAuthority>();
    authority->ProjectId = FGuid::NewGuid();
    authority->MaterialResourceId = FGuid::NewGuid();
    authority->Material = instance;
    authority->ObjectPath = FSoftObjectPath(instance);
    auto error = FString{};
    authority->Contract = ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1;
    TestTrue(TEXT("GPU-specific contract accepts a uniform-only constant instance"), authority->Validate(error));
    authority->ObjectPath = FSoftObjectPath(base);
    TestFalse(TEXT("Exact instance binding is not substituted with its base path"), authority->Validate(error));
    authority->ObjectPath = FSoftObjectPath(instance);
    for (const auto contract : {ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1,
        ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1})
    {
        authority->Contract = contract;
        TestFalse(TEXT("GPU support does not widen either CPU contract"), authority->Validate(error));
        authority->Material = base;
        authority->ObjectPath = FSoftObjectPath(base);
        TestTrue(TEXT("Existing CPU base-material contract stays valid"), authority->Validate(error));
        authority->Material = instance;
        authority->ObjectPath = FSoftObjectPath(instance);
    }
    return !HasAnyErrors(); // Transient metadata, not imported/cooked/material draw acceptance.
}
#endif
