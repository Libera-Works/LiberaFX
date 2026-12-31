#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LiberaSpawnableRenderState.h"
#include "Components/LiberaSpawnableComponent.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMixedGpuSceneTest,
    "Libera.Runtime.Gpu.MixedSceneBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMixedGpuSceneTest::RunTest(const FString&)
{
    // Guard evidence only, not a cooked Host/renderer integration test.
    const auto component = NewObject<ULiberaSpawnableComponent>();
    auto render = FLiberaSpawnableRenderState(*component);
    TestFalse(TEXT("Mixed preparation never succeeds without its cooked Game/package authority"),
        render.PrepareMixedGpu(liberafx::host::EffectPlan(liberafx::SpawnablePackage{})));
    TestFalse(TEXT("GPU issue without a prepared/staged mixed frame never succeeds"), render.IssueGpuFrame());
    TestFalse(TEXT("GPU staging without the mixed prepared path never succeeds"), render.StageGpuFrame(0, false));
    return !HasAnyErrors();
}
#endif
