#if WITH_DEV_AUTOMATION_TESTS
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "Assets/LibraGpuRibbonAuthority.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Components/LibraEffectComponent.h"
#include "Gpu/LibraGpuEffectRuntime.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonCookedEntrypointTest,
    "Libra.Runtime.GpuRibbon.CookedAssetFormalEntrypointClosedInEditor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonCookedEntrypointTest::RunTest(const FString&)
{
    const auto source = NewObject<ULibraGpuRibbonCookedAsset>();
    auto error = FString{};
    TestNull(TEXT("Import does not infer a production owner"), source->GetAuthority());
    TestFalse(TEXT("Uninitialized source has no valid carrier"), source->ValidateCookedSource(error));
    TestFalse(TEXT("Uninitialized source does not become legacy billboard"), source->ValidateProgram(error));
    const auto owner = NewObject<ULibraGpuRibbonAuthority>();
    TestFalse(TEXT("Cooked host promise defaults closed"), owner->bTrustedImmutableCookedHostApproved);
    TestFalse(TEXT("Native code lifetime promise defaults closed"), owner->bNativeOwnerCodeLifetimeApproved);
    TestTrue(TEXT("No production or diagnostic owner entries are fabricated"),
        owner->Artifacts.IsEmpty() && owner->PreviewArtifacts.IsEmpty());
    const auto component = NewObject<ULibraEffectComponent>();
    TestEqual(TEXT("Existing GpuEffect setter rejects empty typed source without a fake successful import"),
        component->SetGpuEffect(source), ELibraRuntimeResult::InvalidArgument);
    TestNull(TEXT("Failed setter does not attach source"), component->GpuEffect.Get());
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    const auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LibraCookedGpuAdmission")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!world)
    {
        AddError(TEXT("Could not create isolated admission-check world."));
        return false;
    }
    const auto actor = world->SpawnActor<AActor>();
    const auto installed = NewObject<ULibraEffectComponent>(actor);
    installed->bAutoPlay = false;
    actor->AddInstanceComponent(installed);
    installed->RegisterComponent();
    installed->GpuEffect = source; // Deliberately bypass setter to test public entrypoint denial.
    TestTrue(TEXT("This test never pretends that Editor is a cooked host"), GIsEditor);
    TestEqual(TEXT("Formal Play explicitly rejects actual materials in Editor/PIE"),
        installed->Play(), ELibraRuntimeResult::UnsupportedBinary);
    TestTrue(TEXT("Denial distinguishes diagnostic v8 from actual materials"),
        installed->LastError.Contains(TEXT("cooked-only")) && installed->LastError.Contains(TEXT("v8")));
    TestFalse(TEXT("Denial creates no active playback"), installed->bIsPlaying);
    TestEqual(TEXT("No GPU scope is counted"), installed->GetGpuInstanceCount(), 0);
    installed->Pause();
    installed->Stop();
    installed->DestroyComponent();
    world->DestroyWorld(false);
    return true; // No RHI dispatch/readback, cooked-flag forgery or shader compilation.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonCookedCompilerPairTest,
    "Libra.Runtime.GpuRibbon.CookedCompilerPairNotPreviewApproval",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonCookedCompilerPairTest::RunTest(const FString&)
{
    auto filename = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraGpuRibbonCookedFixture="), filename) || filename.IsEmpty())
    {
        AddInfo(TEXT("Requires an explicit C# writer-produced v9 pair. Skipped; synthetic checks do not prove compiler/native compatibility."));
        return true;
    }
    auto bytes = TArray<uint8>{};
    auto manifest = FString{}, error = FString{};
    auto root = TSharedPtr<FJsonObject>{};
    if (!TestTrue(TEXT("Explicit writer v9 fixture pair loads"),
        FFileHelper::LoadFileToArray(bytes, *filename) &&
        FFileHelper::LoadFileToString(manifest, *FPaths::ChangeExtension(filename, TEXT("lfxribbon.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifest), root) && root))
    {
        return false;
    }
    // Routing identities below come from the fixture ONLY for this decoder/
    // negative-preview test. They are NOT an independent owner/project record.
    auto projectId = FGuid{}, system = FGuid{}, renderer = FGuid{};
    const TSharedPtr<FJsonObject>* declaredProject = nullptr;
    auto projectText = FString{}, systemText = FString{}, rendererText = FString{};
    if (!root->TryGetObjectField(TEXT("project"), declaredProject) ||
        !(*declaredProject)->TryGetStringField(TEXT("projectId"), projectText) ||
        !root->TryGetStringField(TEXT("systemId"), systemText) ||
        !root->TryGetStringField(TEXT("rendererId"), rendererText) ||
        !FGuid::Parse(projectText, projectId) || !FGuid::Parse(systemText, system) ||
        !FGuid::Parse(rendererText, renderer))
    {
        AddError(TEXT("Fixture routing IDs invalid."));
        return false;
    }
    const auto source = NewObject<ULibraGpuRibbonCookedAsset>();
    if (!TestTrue(TEXT("Actual C# v9 pair is structurally compatible with Native"),
        source->ImportRibbonCookedPackage(bytes, manifest, projectId, system, error) && source->ValidateCookedSource(error)))
    {
        AddError(error);
        return false;
    }
    const auto component = NewObject<ULibraEffectComponent>();
    TestEqual(TEXT("Typed v9 fits the EXISTING formal GpuEffect slot without legacy SetEffect"),
        component->SetGpuEffect(source), ELibraRuntimeResult::Ok);
    TestNull(TEXT("Successful structural import does not create owner authority"), source->GetAuthority());
    const auto project = NewObject<ULibraRibbonProjectAuthority>();
    project->ProjectId = projectId;
    const auto previewOwner = NewObject<ULibraGpuRibbonAuthority>();
    previewOwner->Project = project;
    previewOwner->bTrustedRestrictedPIEHostApproved = true;
    auto entry = FLibraGpuRibbonPreviewArtifactApproval{};
    entry.Source = source;
    entry.SystemId = system;
    entry.RendererId = renderer;
    entry.MaterialResourceId = source->GetPrivateRibbonDelivery()->MaterialResourceId;
    entry.ApprovedDeliverySha256 = source->GetPrivateRibbonDeliverySha256();
    entry.ApprovedManifestSha256 = source->GetPrivateRibbonManifestSha256();
    previewOwner->PreviewArtifacts.Add(entry); // Deliberate synthetic SELF approval to exercise purpose rejection.
    auto token = FLibraGpuRibbonPreviewApproval{};
    TestFalse(TEXT("Even matching old preview ledger cannot authorize cooked v9 in Editor"),
        previewOwner->IssuePreview(source, token, error));
    TestFalse(TEXT("Wrong-purpose issuance returns no epoch"), bool(token.Epoch));
    RevokePrivateRibbonApprovalEpoch(token.Epoch);
    component->Stop();
    return true; // No actual cooked admission, material draw, GPU readback or provenance proof.
}
#endif
