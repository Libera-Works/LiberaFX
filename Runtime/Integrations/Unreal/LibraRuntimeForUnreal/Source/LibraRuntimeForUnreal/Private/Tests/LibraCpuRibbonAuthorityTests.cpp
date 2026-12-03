#if WITH_DEV_AUTOMATION_TESTS

#include "LibraRibbonMaterialAuthority.h"
#include "LibraCpuRibbonMaterialContract.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableAsset.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonAuthorityTest,
    "Libra.Runtime.Assets.CpuRibbonAuthority",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonAuthorityTest::RunTest(const FString&)
{
    auto* authority = NewObject<ULibraRibbonMaterialAuthority>();
    auto error = FString{};
    TestFalse(TEXT("Unconfigured authority fails closed"), authority->Validate(error));
    TestFalse(TEXT("Invalid authority returns a diagnostic"), error.IsEmpty());
    auto* project = NewObject<ULibraRibbonProjectAuthority>();
    TestFalse(TEXT("Immutable cooked host is not approved by default"),
        project->bCpuDirectImmutableCookedHostApproved);
    auto projectId = FGuid::NewGuid();
    auto materialId = FGuid::NewGuid();
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    descriptor.schemaVersion = 1;
    descriptor.materialContract = "cpu-ribbon-translucent-vertex-rgba-uv-v1";
    TestTrue(TEXT("LFRD v1 maps only to the legacy CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("LFRD v1 cannot silently acquire the direct CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 2;
    descriptor.materialContract = "unreal.cpu-unlit-translucent-rgba-uv0-v1";
    TestTrue(TEXT("LFRD v2 names the direct CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("LFRD v2 is not a legacy CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("LFRD v2 cannot authorize the GPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 4;
    TestFalse(TEXT("Cross schema cannot be interpreted as Single"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.mode = liberafx::topology::RibbonMode::Cross;
    TestTrue(TEXT("Cross schema uses the same explicit direct material contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("Cross schema does not authorize legacy material"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 2;
    TestFalse(TEXT("Single schema cannot carry Cross mode"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 6;
    TestFalse(TEXT("Profile schema cannot silently omit its curve"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.profileKeys.push_back({});
    TestTrue(TEXT("Profile schema keeps the independent CPU material contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("Profile schema does not authorize GPU material"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 8;
    TestFalse(TEXT("Wave schema cannot silently disable its wave"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.waveEnabled = true;
    TestTrue(TEXT("Explicit CPU wave retains the CPU material contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 6;
    TestFalse(TEXT("Static profile schema cannot hide an enabled wave"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.waveEnabled = false;
    descriptor.profileKeys.clear();
    descriptor.schemaVersion = 10;
    TestFalse(TEXT("Trail contract requires explicit Trail identity"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.trailEnabled = true;
    TestTrue(TEXT("Trail without profile uses the explicit CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.waveEnabled = true;
    TestFalse(TEXT("Trail wave cannot omit profile"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.waveEnabled = false;
    descriptor.trailEnabled = false;
    descriptor.schemaVersion = 2;
    descriptor.mode = liberafx::topology::RibbonMode::Single;
    descriptor.sharedSprite = true;
    descriptor.spriteScene = "{}";
    descriptor.relation = 1;
    TestFalse(TEXT("A Ribbon-only schema cannot carry a shared Sprite consumer"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.schemaVersion = 16;
    TestTrue(TEXT("LFRD 16 maps only an explicit shared white Sprite to the direct CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("LFRD 16 is not a legacy CPU contract"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1));
    descriptor.sharedSprite = false;
    TestFalse(TEXT("LFRD 16 cannot silently drop its Sprite consumer"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.sharedSprite = true;
    descriptor.spriteScene.clear();
    TestFalse(TEXT("LFRD 16 requires a Sprite scene"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.spriteScene = "{}";
    descriptor.mode = liberafx::topology::RibbonMode::Cross;
    TestFalse(TEXT("LFRD 16 is Single only"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.mode = liberafx::topology::RibbonMode::Single;
    descriptor.trailEnabled = true;
    TestFalse(TEXT("LFRD 16 cannot carry Trail history"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.trailEnabled = false;
    descriptor.profileKeys.push_back({});
    TestFalse(TEXT("LFRD 16 cannot carry a distance profile"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.profileKeys.clear();
    descriptor.relation = 2;
    TestFalse(TEXT("LFRD 16 requires the sequential Chain relation"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    descriptor.relation = 0;
    descriptor.sharedSprite = false;
    descriptor.spriteScene.clear();
    descriptor.schemaVersion = 2;
    descriptor.materialContract += "-unknown";
    TestFalse(TEXT("Unknown LFRD v2 contract is rejected"),
        LibraCpuRibbonContractMatches(descriptor, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1));
    TestFalse(TEXT("A missing project trust anchor rejects an approval"),
        project->AuthorizesCpu(projectId, materialId, authority, error));
    auto* package = CreatePackage(TEXT("/Game/LibraRibbonAuthorityTransientTest"));
    auto* material = NewObject<UMaterial>(package, TEXT("TestMaterial"), RF_Transient);
    material->BlendMode = BLEND_Translucent;
    material->StateId = FGuid::NewGuid();
    authority->ProjectId = projectId;
    authority->MaterialResourceId = materialId;
    authority->Material = material;
    authority->ObjectPath = FSoftObjectPath(material);
    authority->Contract = ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1;
    project->ProjectId = projectId;
    project->Materials.Add(authority);
    TestTrue(TEXT("Independent project registry accepts its CPU material approval"),
        project->AuthorizesCpu(projectId, materialId, authority, error));
    TestFalse(TEXT("Legacy CPU approval does not grant the direct-pass contract"),
        project->AuthorizesCpuDirectMaterial(projectId, materialId, authority, error));
    authority->Contract = ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    material->SetShadingModel(MSM_DefaultLit);
    TestFalse(TEXT("Direct-pass approval rejects a lit material"), authority->Validate(error));
    material->SetShadingModel(MSM_Unlit);
    TestTrue(TEXT("Explicit unlit CPU direct-pass mapping is recognized"),
        project->AuthorizesCpuDirectMaterial(projectId, materialId, authority, error));
    TestFalse(TEXT("Direct-pass approval is not legacy CPU approval"),
        project->AuthorizesCpu(projectId, materialId, authority, error));
    TestFalse(TEXT("CPU direct-pass approval is not GPU approval"),
        project->AuthorizesGpuMaterial(projectId, materialId, authority, error));
    auto* artifact = NewObject<ULibraSpawnableAsset>();
    auto systemId = FGuid::NewGuid();
    auto rendererId = FGuid::NewGuid();
    const auto approvedSha = FString(TEXT("0000000000000000000000000000000000000000000000000000000000000000"));
    auto resultSha = FString{};
    TestFalse(TEXT("Unapproved host and artifact fail closed"),
        project->AuthorizesCpuDirectArtifact(projectId, systemId, rendererId, materialId,
            artifact, approvedSha, resultSha, error));
    project->bCpuDirectImmutableCookedHostApproved = true;
    auto entry = FLibraCpuRibbonArtifactApproval{};
    entry.Source = artifact;
    entry.SystemId = systemId;
    entry.RendererId = rendererId;
    entry.MaterialResourceId = materialId;
    entry.ApprovedSha256 = approvedSha;
    project->CpuDirectArtifacts.Add(entry);
    TestTrue(TEXT("Independent artifact registration matches the exact source"),
        project->AuthorizesCpuDirectArtifact(projectId, systemId, rendererId, materialId,
            artifact, approvedSha, resultSha, error));
    TestEqual(TEXT("The returned digest comes from owner registration"), resultSha, approvedSha);
    TestFalse(TEXT("Changed artifact digest cannot self-authorize"),
        project->AuthorizesCpuDirectArtifact(projectId, systemId, rendererId, materialId,
            artifact, TEXT("1111111111111111111111111111111111111111111111111111111111111111"), resultSha, error));
    TestTrue(TEXT("Rejected authorization does not return a digest"), resultSha.IsEmpty());
    project->CpuDirectArtifacts.Add(entry);
    TestFalse(TEXT("Duplicate artifact registrations fail closed"),
        project->AuthorizesCpuDirectArtifact(projectId, systemId, rendererId, materialId,
            artifact, approvedSha, resultSha, error));
    project->CpuDirectArtifacts.Reset();
    project->bCpuDirectImmutableCookedHostApproved = false;
#if WITH_EDITOR
    auto* packageAsset = NewObject<ULibraSpawnableAsset>();
    auto previewPackage = liberafx::SpawnablePackage{};
    auto previewDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    TestFalse(TEXT("Color-only preview rejects an unimported source"),
        packageAsset->LoadPrivateCpuRibbonColorPreview(projectId, previewPackage, previewDescriptor, error));
    const uint8 dummyPackage[] = {1};
    TestFalse(TEXT("Legacy importer refuses direct-pass authority before package decoding"),
        packageAsset->SetPrivateCpuRibbon(MakeArrayView(dummyPackage), projectId,
            TEXT("0000000000000000000000000000000000000000000000000000000000000000"),
            ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1, *authority, error));
    TestEqual(TEXT("Contract mismatch is an authority failure"), error,
        FString(TEXT("CPU Ribbon import authority or project is invalid.")));
#endif
    project->Materials.Add(authority);
    TestFalse(TEXT("Duplicate CPU direct-pass approvals are ambiguous"),
        project->AuthorizesCpuDirectMaterial(projectId, materialId, authority, error));
    project->Materials.Pop();
    material->MaterialDomain = MD_DeferredDecal;
    TestFalse(TEXT("Direct-pass approval rejects non-surface materials"), authority->Validate(error));
    material->MaterialDomain = MD_Surface;
    authority->Contract = ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1;
    TestFalse(TEXT("Another project cannot reuse the approval"),
        project->AuthorizesCpu(FGuid::NewGuid(), materialId, authority, error));
    project->Materials.Add(authority);
    TestFalse(TEXT("Duplicate CPU approval is ambiguous"),
        project->AuthorizesCpu(projectId, materialId, authority, error));
    project->Materials.Pop();
    project->Materials.Reset();
    TestFalse(TEXT("Removing the approval revokes the project authorization"),
        project->AuthorizesCpu(projectId, materialId, authority, error));
    auto digest = FString{};
    TestFalse(TEXT("Empty private delivery is rejected"),
        ULibraSpawnableAsset::TryComputePrivateRibbonSha256({}, digest));
    const uint8 bytes[] = {'a', 'b', 'c'};
#if LIBRA_WITH_EDITOR_TRANSPORT && WITH_SSL
    TestTrue(TEXT("Computes a private delivery digest"),
        ULibraSpawnableAsset::TryComputePrivateRibbonSha256(MakeArrayView(bytes), digest));
    TestEqual(TEXT("SHA-256 uses canonical lowercase hex"), digest,
        FString(TEXT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")));
#else
    TestFalse(TEXT("Missing digest provider fails closed"),
        ULibraSpawnableAsset::TryComputePrivateRibbonSha256(MakeArrayView(bytes), digest));
#endif
    return true;
}

#endif
