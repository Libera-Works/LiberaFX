#if WITH_DEV_AUTOMATION_TESTS
#include "Assets/LibraGpuRibbonAuthority.h"
#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "Components/LibraGpuRibbonComponent.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonOwnerAdmissionTest,
    "Libra.Runtime.Assets.PrivateGpuRibbonOwnerAdmission",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonOwnerAdmissionTest::RunTest(const FString&)
{
    // Rejection mechanics ONLY. No synthetic cooked flags, no real material
    // approval, no asset package writes and no RHI/world initialization.
    const auto authority = NewObject<ULibraGpuRibbonAuthority>();
    const auto source = NewObject<ULibraGpuEffectAsset>();
    auto error = FString{};
    TestFalse(TEXT("Cooked trust is never inferred"), authority->bTrustedImmutableCookedHostApproved);
    TestFalse(TEXT("Native code lifetime is never inferred"), authority->bNativeOwnerCodeLifetimeApproved);
    TestFalse(TEXT("Unregistered content fails closed"), authority->ValidateRegistration(source, error));
    TestFalse(TEXT("Registration failure is diagnosed"), error.IsEmpty());
    auto approval = FLibraGpuRibbonMaterialApproval{};
    approval.Revision = 100;
    TestFalse(TEXT("Missing independent approval cannot issue"), authority->Issue(source, approval, error));
    TestFalse(TEXT("Rejected issuance supplies no token"), bool(approval.Epoch));
    TestEqual(TEXT("Rejected issuance clears a stale output revision"), approval.Revision, uint64(0));
    authority->bTrustedImmutableCookedHostApproved = true;
    authority->bNativeOwnerCodeLifetimeApproved = true;
    TestFalse(TEXT("Owner assertions alone do not authorize a play"), authority->Issue(source, approval, error));
    TestFalse(TEXT("Assertions cannot synthesize a GPU epoch"), bool(approval.Epoch));
    if (GIsEditor)
    {
        TestTrue(TEXT("Editor/PIE actual-material rejection is explicit even with cooked assertions"),
            error.Contains(TEXT("Editor/PIE")));
    }
    auto previewApproval = FLibraGpuRibbonPreviewApproval{};
    TestFalse(TEXT("Production cooked assertions do not grant preview trust"),
        authority->bTrustedRestrictedPIEHostApproved);
    TestFalse(TEXT("Unconfigured preview is separately rejected"),
        authority->IssuePreview(source, previewApproval, error));
    TestFalse(TEXT("Denied preview has no epoch"), bool(previewApproval.Epoch));
    const auto component = NewObject<ULibraGpuRibbonComponent>();
    TestFalse(TEXT("Diagnostic host acceptance is independently opt-in"), component->bAcceptRestrictedDiagnosticHost);
    TestTrue(TEXT("No diagnostic source is fabricated"), component->Diagnostic == nullptr);
    TestFalse(TEXT("Unregistered component cannot start diagnostic"),
        component->StartDiagnosticPreview(error));
    TestFalse(TEXT("Limited PIE preview is opt-in"), component->bEnableLimitedPIEPreview);
    TestFalse(TEXT("Preview configuration is not lost through a transient class"),
        component->GetClass()->HasAnyClassFlags(CLASS_Transient));
    TestFalse(TEXT("Limitations are visible to the author"), component->PreviewLimitations.IsEmpty());
    TestFalse(TEXT("Unregistered/disabled component cannot enter preview"),
        component->StartApprovedPreview(source, authority, error));
    TestFalse(TEXT("An unregistered Gameplay component cannot start"),
        component->StartApprovedRibbon(source, authority, error));
    TestFalse(TEXT("Rejected component cannot claim material initialization"), component->IsMaterialInitialized());
    TestFalse(TEXT("Gameplay failure is available to its native caller"), component->GetLastRibbonError().IsEmpty());
    component->StopApprovedRibbon();
    component->StopApprovedRibbon();
    TestFalse(TEXT("Repeated stop never initializes a material"), component->IsMaterialInitialized());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonExplicitPreviewOwnerTest,
    "Libra.Runtime.Assets.ExplicitGpuRibbonPreviewOwnerFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonExplicitPreviewOwnerTest::RunTest(const FString&)
{
    auto path = FString{}, approvedDelivery = FString{}, approvedCompanion = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraRibbonCompilerFixture="), path) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraRibbonApprovedLfgdSha="), approvedDelivery) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraRibbonApprovedCompanionSha="), approvedCompanion))
    {
        AddInfo(TEXT("SKIPPED: explicit writer pair AND independently supplied owner SHA values required; no synthetic approval fallback."));
        return true;
    }
    if (!GIsEditor)
    {
        AddError(TEXT("Limited preview owner fixture is Editor only."));
        return false;
    }
    auto json = FString{}, companion = FString{}, error = FString{};
    if (!FFileHelper::LoadFileToString(json, *path) ||
        !FFileHelper::LoadFileToString(companion, *FPaths::ChangeExtension(path, TEXT("lfxribbon.json"))))
    {
        AddError(TEXT("Explicit writer pair could not be read."));
        return false;
    }
    auto projectId = FGuid{}, system = FGuid{}, renderer = FGuid{}, resource = FGuid{};
    FGuid::Parse(TEXT("11111111-1111-4111-8111-111111111111"), projectId);
    FGuid::Parse(TEXT("22222222-2222-4222-8222-222222222222"), system);
    FGuid::Parse(TEXT("33333333-3333-4333-8333-333333333333"), renderer);
    FGuid::Parse(TEXT("44444444-4444-4444-8444-444444444444"), resource);
    const auto source = NewObject<ULibraGpuEffectAsset>();
    if (!TestTrue(TEXT("Explicit writer pair reaches native source asset"),
        source->ImportPrivateRibbonPair(json, companion, projectId, system, error)))
    {
        AddError(error);
        return false;
    }
    const auto project = NewObject<ULibraRibbonProjectAuthority>();
    project->ProjectId = projectId;
    const auto owner = NewObject<ULibraGpuRibbonAuthority>();
    owner->Project = project;
    owner->bTrustedRestrictedPIEHostApproved = true;
    auto entry = FLibraGpuRibbonPreviewArtifactApproval{};
    entry.Source = source;
    entry.SystemId = system;
    entry.RendererId = renderer;
    entry.MaterialResourceId = resource;
    entry.ApprovedDeliverySha256 = approvedDelivery; // NOT obtained from asset getters.
    entry.ApprovedManifestSha256 = approvedCompanion;
    owner->PreviewArtifacts.Add(entry);
    auto preview = FLibraGpuRibbonPreviewApproval{};
    if (!TestTrue(TEXT("Owner-supplied exact pair approval can issue preview WITHOUT material resolution"),
        owner->IssuePreview(source, preview, error)))
    {
        AddError(error);
        return false;
    }
    const auto oldEpoch = preview.Epoch;
    RevokePrivateRibbonApprovalEpoch(oldEpoch);
    TestTrue(TEXT("Replay requires and receives a fresh close-only token"),
        owner->IssuePreview(source, preview, error) && preview.Epoch != oldEpoch &&
        oldEpoch->GetRevision() == 0 && preview.Epoch->GetRevision() == 1);
    RevokePrivateRibbonApprovalEpoch(preview.Epoch);
    owner->PreviewArtifacts.Add(entry);
    TestFalse(TEXT("Ambiguous preview registration is rejected"), owner->IssuePreview(source, preview, error));
    TestFalse(TEXT("Failed reissue cannot reuse a stale token"), bool(preview.Epoch));
    owner->PreviewArtifacts.Pop();
    owner->PreviewArtifacts[0].ApprovedManifestSha256 = FString::ChrN(64, '0');
    TestFalse(TEXT("A changed companion needs new independent approval"), owner->IssuePreview(source, preview, error));
    auto materialApproval = FLibraGpuRibbonMaterialApproval{};
    TestFalse(TEXT("Preview owner does not authorize actual material playback in Editor"),
        owner->Issue(source, materialApproval, error));
    AddInfo(TEXT("Source/owner/replay-token mechanics ONLY; no actual world, GPU, shader, pixels, fence or performance validation."));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonDiagnosticLifecycleFixtureTest,
    "Libra.Runtime.Assets.ExplicitGpuDiagnosticSnapshotLifecycleFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonDiagnosticLifecycleFixtureTest::RunTest(const FString&)
{
    auto path = FString{}, projectText = FString{}, systemText = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraGpuDiagnosticFixture="), path) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraGpuDiagnosticProject="), projectText) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraGpuDiagnosticSystem="), systemText))
    {
        AddInfo(TEXT("SKIPPED: explicit real diagnostic writer pair and independently selected project/system IDs required."));
        return true;
    }
    auto projectId = FGuid{}, system = FGuid{};
    auto bytes = TArray<uint8>{};
    auto manifest = FString{}, error = FString{};
    if (!FGuid::Parse(projectText, projectId) || !projectId.IsValid() ||
        !FGuid::Parse(systemText, system) || !system.IsValid() ||
        !FFileHelper::LoadFileToArray(bytes, *path) ||
        !FFileHelper::LoadFileToString(manifest, *FPaths::ChangeExtension(path, TEXT("lfxribbon.json"))))
    {
        AddError(TEXT("Missing explicit diagnostic fixture/expected identities."));
        return false;
    }
    const auto project = NewObject<ULibraRibbonProjectAuthority>();
    project->ProjectId = projectId;
    const auto diagnostic = NewObject<ULibraGpuRibbonDiagnosticAsset>();
    if (!TestTrue(TEXT("Actual supplied diagnostic bytes reach a separate snapshot asset"),
        diagnostic->ImportSnapshot(bytes, manifest, project, system, error)))
    {
        AddError(error);
        return false;
    }
    TestFalse(TEXT("Diagnostic import does not approve CPU material host"), project->bCpuDirectImmutableCookedHostApproved);
    TestTrue(TEXT("Diagnostic import does not register artist materials"), project->Materials.IsEmpty());
    TestTrue(TEXT("Diagnostic import does not grant cooked artifact approval"), project->CpuDirectArtifacts.IsEmpty());
    auto preview = FLibraGpuRibbonPreviewApproval{};
    TestFalse(TEXT("Import consent does not infer restricted-host acceptance"),
        diagnostic->IssuePreview(false, preview, error));
    TestFalse(TEXT("Host denial clears output epoch"), bool(preview.Epoch));
    if (!TestTrue(TEXT("Explicit diagnostic host acceptance needs live ready-project validator (no test override)"),
        diagnostic->IssuePreview(true, preview, error)))
    {
        AddError(error);
        return false;
    }
    TestTrue(TEXT("Diagnostic token cannot masquerade as material token"), preview.DiagnosticOnly && !preview.MaterialResourceId.IsValid());
    const auto firstEpoch = preview.Epoch;
    ULibraGpuRibbonDiagnosticAsset::RevokeAllDiagnostics();
    TestEqual(TEXT("Identity mutation closes even issued not-yet-submitted diagnostic tokens"),
        firstEpoch->GetRevision(), uint64(0));
    TestTrue(TEXT("New play requires a fresh diagnostic epoch"),
        diagnostic->IssuePreview(true, preview, error) && preview.Epoch != firstEpoch);
    const auto replacementEpoch = preview.Epoch;
    const auto source = diagnostic->GetSource();
    const auto digest = diagnostic->SnapshotSha256;
    TestFalse(TEXT("Failed replacement rejects, rather than retaining live admission"),
        diagnostic->ImportSnapshot({}, manifest, project, system, error));
    TestEqual(TEXT("Failed replacement closes previous token"), replacementEpoch->GetRevision(), uint64(0));
    TestTrue(TEXT("Failed replacement preserves prior source"), source == diagnostic->GetSource());
    TestEqual(TEXT("Failed replacement preserves prior bytes"), diagnostic->SnapshotSha256, digest);
    TestFalse(TEXT("Failed replacement remains visible"), diagnostic->LastImportError.IsEmpty());
    const auto production = NewObject<ULibraGpuRibbonAuthority>();
    production->Project = project;
    auto material = FLibraGpuRibbonMaterialApproval{};
    TestFalse(TEXT("Diagnostic source cannot obtain actual material/cooked approval"),
        production->Issue(source, material, error));
    TestFalse(TEXT("No production epoch is minted"), bool(material.Epoch));
    diagnostic->RevokeDiagnosticApprovals();
    return true; // Real bytes and GT leases, NOT a PIE world/draw/fence test.
}
#endif
