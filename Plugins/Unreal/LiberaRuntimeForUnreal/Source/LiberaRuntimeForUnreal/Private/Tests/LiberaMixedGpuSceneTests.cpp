#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LiberaMixedGpuScene.h"
#include "Render/LiberaSpawnableRenderState.h"
#include "Components/LiberaSpawnableComponent.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMixedGpuSceneTest,
    "Libera.Runtime.Gpu.MixedSceneBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMixedGpuSceneTest::RunTest(const FString&)
{
    const auto makeScene = []()
    {
        auto scene = MakeShared<FJsonObject>();
        scene->SetStringField(TEXT("type"), TEXT("render_config"));
        scene->SetNumberField(TEXT("programSequence"), 0);
        scene->SetArrayField(TEXT("nodes"), {});
        return scene;
    };
    auto error = FString{};
    TestTrue(TEXT("CPU-only scope of a mixed effect retains an explicit empty GPU scene"),
        LiberaMixedGpuScene::Validate(makeScene(), error));
    for (const auto* field : {TEXT("gpuDrawTransforms"), TEXT("gpuEmitterTransforms"),
        TEXT("gpuEmitterPositions"), TEXT("gpuBurstTriggers"), TEXT("gpuSpawnRates"), TEXT("gpuDiscontinuity")})
    {
        auto scene = makeScene();
        scene->SetArrayField(field, {});
        TestTrue(TEXT("Known GPU binding arrays cross the scene boundary"),
            LiberaMixedGpuScene::Validate(scene, error));
        scene->SetStringField(field, TEXT("not-an-array"));
        TestFalse(TEXT("A malformed optional binding cannot be silently ignored"),
            LiberaMixedGpuScene::Validate(scene, error));
        auto tooMany = TArray<TSharedPtr<FJsonValue>>{};
        for (auto index = 0; index < 17; ++index)
        {
            tooMany.Add(MakeShared<FJsonValueObject>(MakeShared<FJsonObject>()));
        }
        scene->SetArrayField(field, tooMany);
        TestFalse(TEXT("Per-scope binding capacity is enforced before renderer preparation"),
            LiberaMixedGpuScene::Validate(scene, error));
    }
    for (const auto* field : {TEXT("cpuParticles"), TEXT("cpuParticleVersion"), TEXT("unknownDraw")})
    {
        auto scene = makeScene();
        scene->SetArrayField(field, {});
        TestFalse(TEXT("CPU or unknown metadata never creates a second consumer"),
            LiberaMixedGpuScene::Validate(scene, error));
    }
    for (const auto* field : {TEXT("sortGroups"), TEXT("renderTargetSlots")})
    {
        auto scene = makeScene();
        scene->SetArrayField(field, {});
        TestTrue(TEXT("Sort Groups (#130) and render target slots (#112) cross the scene boundary"),
            LiberaMixedGpuScene::Validate(scene, error));
    }
    auto scene = makeScene();
    auto position = MakeShared<FJsonObject>();
    position->SetStringField(TEXT("nodeId"), TEXT("00000001-0000-0000-0000-000000000001"));
    position->SetStringField(TEXT("sourceNodeId"), TEXT("00000002-0000-0000-0000-000000000002"));
    scene->SetArrayField(TEXT("gpuEmitterPositions"), {MakeShared<FJsonValueObject>(position)});
    TestTrue(TEXT("A position binding retains its own stable source relationship"),
        LiberaMixedGpuScene::Validate(scene, error));
    position->SetNumberField(TEXT("ignoredOverride"), 1);
    TestFalse(TEXT("Unknown fields cannot hide in a known GPU binding"),
        LiberaMixedGpuScene::Validate(scene, error));
    scene = makeScene();
    scene->SetArrayField(TEXT("nodes"),
        {MakeShared<FJsonValueObject>(MakeShared<FJsonObject>())});
    TestFalse(TEXT("Generic draw nodes are not a mixed GPU projection"),
        LiberaMixedGpuScene::Validate(scene, error));
    scene = makeScene();
    scene->SetNumberField(TEXT("programSequence"), 1);
    TestFalse(TEXT("Immutable package sequence is zero, not a second frame clock"),
        LiberaMixedGpuScene::Validate(scene, error));
    scene = makeScene();
    scene->SetArrayField(TEXT("proceduralResources"), {});
    TestFalse(TEXT("Procedural metadata is a validated pair"),
        LiberaMixedGpuScene::Validate(scene, error));
    scene->SetNumberField(TEXT("proceduralVersion"), 1);
    TestTrue(TEXT("Explicit empty procedural metadata is harmless"),
        LiberaMixedGpuScene::Validate(scene, error));
    scene->SetArrayField(TEXT("proceduralResources"),
        {MakeShared<FJsonValueObject>(MakeShared<FJsonObject>())});
    TestFalse(TEXT("Early procedural GPU dispatch is explicitly unsupported"),
        LiberaMixedGpuScene::Validate(scene, error));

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
