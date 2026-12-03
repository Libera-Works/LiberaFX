#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuDirectAdmissionMechanicsTest,
    "Libra.CPU.Ribbon.DirectSceneAdmissionMechanics",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuDirectAdmissionMechanicsTest::RunTest(const FString&)
{
    using namespace LibraCpuDirect;
    // Pure mechanics/shared implementation helpers, NOT trusted cooked-host
    // approval, actual shader capture, GPU execution, fences or pixel evidence.
    if (GIsEditor)
    {
        auto error = FString{};
        auto approval = FLibraPrivateCpuRibbonMaterialApproval{};
        approval.HostAdmission = ELibraPrivateCpuRibbonHostAdmission::TrustedImmutableCookedV1;
        const auto rejected = BeginPrivateCpuRibbonScene(nullptr, approval, error);
        TestFalse(TEXT("Cooked-host assertion cannot bypass Editor/PIE admission"), rejected.IsValid());
        TestTrue(TEXT("Editor rejection is visible"), error.Contains(TEXT("Editor/PIE")));
    }
    TestTrue(TEXT("Separate CPU direct contract accepted by exact classifier"),
        supportedContract(TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1")));
    TestFalse(TEXT("GPU contract never upgrades to CPU direct"),
        supportedContract(TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1")));
    TestFalse(TEXT("Older CPU translucent assertion does not upgrade"),
        supportedContract(TEXT("unreal.translucent-rgba-uv0-v1")));
    TestTrue(TEXT("Initializing permits first time-zero geometry with serial 1"),
        checkAdmission(FPhase::Initializing, true, true, 1, 0, 0) == FFailure::None);
    TestTrue(TEXT("Presentation serial zero rejected independently of time zero"),
        checkAdmission(FPhase::Initializing, true, true, 0, 0, 0) == FFailure::NonMonotonicFrame);
    TestTrue(TEXT("Increasing serial accepted"),
        checkAdmission(FPhase::Ready, true, true, 2, 1, 0) == FFailure::None);
    TestTrue(TEXT("Duplicate serial rejected"),
        checkAdmission(FPhase::Ready, true, true, 2, 2, 0) == FFailure::NonMonotonicFrame);
    TestTrue(TEXT("Reversed serial rejected"),
        checkAdmission(FPhase::Ready, true, true, 1, 2, 0) == FFailure::NonMonotonicFrame);
    TestTrue(TEXT("Pending budget failure classified terminal"),
        checkAdmission(FPhase::Ready, true, true, 3, 2, 2) == FFailure::BudgetExceeded);
    TestTrue(TEXT("Revoked admission rejected"),
        checkAdmission(FPhase::Ready, true, false, 3, 2, 0) == FFailure::Revoked);
    const auto shaderFailureScope = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
    completeInitialization(shaderFailureScope, FFailure::MissingShader);
    const auto failed = GetPrivateCpuRibbonSceneStatus(shaderFailureScope);
    TestTrue(TEXT("Actual init-result transition makes missing shader observable as Failed"),
        failed.Phase == FPhase::Failed && failed.Failure == FFailure::MissingShader && !failed.Error.IsEmpty());
    TestFalse(TEXT("Missing shader closes display admission"), shaderFailureScope->live.load());

    auto matrix = FMatrix::Identity;
    matrix.M[0][0] = -2;
    matrix.M[1][0] = 3; // Keep shear/reflection, do not decompose through TRS.
    matrix.M[3][0] = 1234;
    TestTrue(TEXT("Explicit affine reflection/shear accepted unchanged"), validTransform(matrix));
    auto bad = matrix;
    bad.M[0][3] = 1;
    TestFalse(TEXT("Perspective placement is not an affine source transform"), validTransform(bad));
    bad = matrix;
    bad.M[2][1] = std::numeric_limits<double>::infinity();
    TestFalse(TEXT("Non-finite affine input rejected"), validTransform(bad));

    auto vertices = TArray<FLibraPrivateCpuRibbonSceneVertex>{};
    vertices.SetNum(3);
    vertices[0].Position = FVector3f(1, 2, 3);
    vertices[1].Position = FVector3f(4, 5, 6);
    vertices[2].Position = FVector3f(7, 8, 9);
    vertices[0].Color = FVector4f(0.1f, 0.2f, 0.3f, 0.4f);
    vertices[0].UV0 = FVector2f(0.25f, 0.75f);
    const auto indices = TArray<uint32>{0, 1, 2};
    TestTrue(TEXT("Valid finite triangle list"), validGeometry(vertices, indices));
    TestTrue(TEXT("Explicit empty clears geometry"), validGeometry({}, {}));
    TestFalse(TEXT("Half-empty geometry never clears silently"), validGeometry(vertices, {}));
    TestFalse(TEXT("Out-of-range index rejected"), validGeometry(vertices, TArray<uint32>{0, 1, 3}));
    TestFalse(TEXT("Non-triangle index count rejected"), validGeometry(vertices, TArray<uint32>{0, 1}));
    const auto geometry = copyGeometry(vertices, indices);
    vertices[0].Position = FVector3f(99, 99, 99);
    TestTrue(TEXT("GT-owned copy preserves exact effect-local xyz; no implicit basis"),
        geometry->packed[0] == FVector4f(1, 2, 3, 0.25f));
    TestTrue(TEXT("Linear RGBA and UV0 retained"),
        geometry->packed[1] == FVector4f(0.1f, 0.2f, 0.3f, 0.4f) && geometry->packed[2].X == 0.75f);
    const auto first = makeFrame(geometry, {}, {}, FMatrix::Identity, true, 1);
    const auto paused = makeFrame(first->geometry, {}, {}, matrix, false, 2);
    TestTrue(TEXT("Paused update reuses same immutable CPU geometry without Core advance"),
        paused->geometry == first->geometry && first->visible && !paused->visible);
    TestTrue(TEXT("Paused presentation retains exact new matrix and independent serial"),
        paused->localToWorld == matrix && paused->serial == 2 && first->serial == 1);
    const auto empty = copyGeometry({}, {});
    TestTrue(TEXT("Explicit empty CPU geometry stays empty"), empty->packed.IsEmpty());
    vertices[1].UV0.X = std::numeric_limits<float>::quiet_NaN();
    TestFalse(TEXT("Non-finite UV rejected before publication"), validGeometry(vertices, indices));

    const auto sceneA = reinterpret_cast<const FSceneInterface*>(UPTRINT(1));
    const auto sceneB = reinterpret_cast<const FSceneInterface*>(UPTRINT(2));
    TestFalse(TEXT("Other scene is pass-through"), targetsScene(sceneA, sceneB));
    TestFalse(TEXT("Missing scene never selects global scene"), targetsScene(nullptr, nullptr));
    TestTrue(TEXT("Only exact scene key selected"), targetsScene(sceneA, sceneA));

    const auto token = CreatePrivateCpuRibbonApprovalEpoch(1);
    if (!TestTrue(TEXT("CPU-module-owned epoch factory succeeds"), bool(token)))
    {
        return false;
    }
    const auto sharedPerPlay = token;
    RevokePrivateCpuRibbonApprovalEpoch(token);
    RevokePrivateCpuRibbonApprovalEpoch(token);
    TestEqual(TEXT("Per-play close-only CPU epoch is shared and idempotent"), sharedPerPlay->GetRevision(), uint64(0));
    TestTrue(TEXT("Closed epoch cannot admit another frame"),
        checkAdmission(FPhase::Ready, true, sharedPerPlay->GetRevision() == 1, 3, 2, 0) == FFailure::Revoked);
    // Exercise public Stop's per-play registry propagation without constructing
    // material approval, RHI resources or an active RT scene registration.
    auto& scopes = storage().gtScopes;
    auto vacant = SIZE_T{};
    while (vacant < scopes.size() && scopes[vacant].IsValid())
    {
        ++vacant;
    }
    if (vacant < scopes.size())
    {
        const auto stopped = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
        stopped->material = std::make_shared<FMaterialLease>();
        stopped->material->approval.Epoch = CreatePrivateCpuRibbonApprovalEpoch(7);
        stopped->material->approval.Revision = 7;
        scopes[vacant] = stopped;
        StopPrivateCpuRibbonScene(stopped);
        StopPrivateCpuRibbonScene(stopped);
        TestFalse(TEXT("Stop closes registered CPU scope immediately"), stopped->live.load());
        TestTrue(TEXT("Stop is observably terminal"),
            stopped->phase.load() == FPhase::Stopped && stopped->material->approval.Epoch->GetRevision() == 0);
        scopes[vacant].Reset();
    }
    else
    {
        AddWarning(TEXT("SKIPPED synthetic Stop registry subcase: no unused scope slot; never replace an existing scope."));
    }
    // Verify actual CPU revoke routing and child-to-owner matching with
    // independent per-play epochs. These synthetic scopes do not touch an
    // existing Editor world, render resource or user's asset.
    auto firstSlot = SIZE_T{};
    while (firstSlot < scopes.size() && scopes[firstSlot].IsValid())
    {
        ++firstSlot;
    }
    auto secondSlot = firstSlot + 1;
    while (secondSlot < scopes.size() && scopes[secondSlot].IsValid())
    {
        ++secondSlot;
    }
    if (secondSlot < scopes.size())
    {
        auto* source = NewObject<UObject>(GetTransientPackage());
        auto* child = NewObject<UObject>(source);
        auto* otherSource = NewObject<UObject>(GetTransientPackage());
        const auto affected = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
        const auto unaffected = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
        affected->material = std::make_shared<FMaterialLease>();
        unaffected->material = std::make_shared<FMaterialLease>();
#if WITH_EDITOR
        affected->material->colorPreview = true;
        affected->material->previewSource = source;
        affected->material->previewProject = otherSource;
#else
        affected->material->source.Reset(source);
        affected->material->project.Reset(otherSource);
#endif
        unaffected->material->source.Reset(otherSource);
        affected->material->approval.Epoch = CreatePrivateCpuRibbonApprovalEpoch(11);
        affected->material->approval.Revision = 11;
        unaffected->material->approval.Epoch = CreatePrivateCpuRibbonApprovalEpoch(12);
        if (TestTrue(TEXT("Synthetic revoke epochs created"),
                bool(affected->material->approval.Epoch) && bool(unaffected->material->approval.Epoch)))
        {
            scopes[firstSlot] = affected;
            scopes[secondSlot] = unaffected;
            TestTrue(TEXT("Color preview uses no material proxy or UObject pins"),
                affected->material->matchesGT() && affected->material->canDraw(ERHIFeatureLevel::SM5) &&
                !affected->material->source.Get() && !affected->material->material.Get() &&
                !affected->material->proxy);
            RevokePrivateCpuRibbonApprovalsFor(child);
            TestEqual(TEXT("Child mutation closes owning source epoch"),
                affected->material->approval.Epoch->GetRevision(), uint64(0));
            TestFalse(TEXT("Affected scope stops admission"), affected->live.load());
            TestFalse(TEXT("Revoked preview cannot draw"), affected->material->canDraw(ERHIFeatureLevel::SM5));
            TestEqual(TEXT("Unrelated source epoch stays live"),
                unaffected->material->approval.Epoch->GetRevision(), uint64(12));
            TestTrue(TEXT("Unrelated scope remains admitted"), unaffected->live.load());
            scopes[firstSlot].Reset();
            scopes[secondSlot].Reset();
        }
    }
    else
    {
        AddWarning(TEXT("SKIPPED synthetic revoke routing: two unused scope slots are required."));
    }
#if WITH_EDITOR
    auto anyActiveScope = false;
    for (const auto& entry : scopes)
    {
        anyActiveScope = anyActiveScope || entry.IsValid();
    }
    if (!anyActiveScope && scopes.size() >= 2)
    {
        const auto preview = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
        const auto material = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
        preview->material = std::make_shared<FMaterialLease>();
        material->material = std::make_shared<FMaterialLease>();
        preview->material->colorPreview = true;
        preview->material->approval.Epoch = CreatePrivateCpuRibbonApprovalEpoch(21);
        material->material->approval.Epoch = CreatePrivateCpuRibbonApprovalEpoch(22);
        if (TestTrue(TEXT("Identity-change epochs created"),
            bool(preview->material->approval.Epoch) && bool(material->material->approval.Epoch)))
        {
            scopes[0] = preview;
            scopes[1] = material;
            RevokeAllPrivateCpuRibbonColorPreviews();
            TestEqual(TEXT("Identity change closes diagnostic epoch"),
                preview->material->approval.Epoch->GetRevision(), uint64(0));
            TestEqual(TEXT("Identity change does not revoke material playback"),
                material->material->approval.Epoch->GetRevision(), uint64(22));
            scopes[0].Reset();
            scopes[1].Reset();
        }
    }
    else
    {
        AddWarning(TEXT("SKIPPED global diagnostic revoke: existing scopes must never be disturbed."));
    }
#endif
    auto retirementGeometry = std::make_shared<LibraCpuDirect::FGeometry>();
    const auto weakGeometry = std::weak_ptr<LibraCpuDirect::FGeometry>(retirementGeometry);
    auto retained = std::optional<FRetired>{};
    retained.emplace(FRetired{{}, {}, retirementGeometry, {}});
    retirementGeometry.reset();
    TestFalse(TEXT("Retirement record retains geometry independently of source owner"), weakGeometry.expired());
    retained.reset();
    TestTrue(TEXT("Explicit completed-record release releases geometry"), weakGeometry.expired());
    AddInfo(TEXT("Synthetic admission/snapshot/retirement ownership mechanics ONLY; no actual GPU fence, native Begin authority or material/pixel verification."));
    return true;
}
