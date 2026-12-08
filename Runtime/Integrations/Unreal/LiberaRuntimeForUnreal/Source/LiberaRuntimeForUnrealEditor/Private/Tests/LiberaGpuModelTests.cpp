#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "AssetCompilingManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"

// GPU Model Renderer: engine Cubes at the live GPU particles, written into the GPU Scene by a compute
// pass (no readback) and drawn by engine instancing. A scene capture of the base colour must show them,
// and nothing before the effect plays. Fixture: CommentImageSmokeTests --gpu-model-fixture PATH.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuModelTest, "Libera.Editor.GpuModel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuModelTest::RunTest(const FString& parameters)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaGpuModelFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaGpuModelFixture=<absolute gpu-model.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("GPU model fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    auto capture = world->SpawnActor<ASceneCapture2D>();
    auto camera = capture->GetCaptureComponent2D();
    auto target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(256, 256, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    camera->TextureTarget = target;
    camera->bCaptureEveryFrame = false;
    camera->bCaptureOnMovement = false;
    // Base colour needs no light: the Cube's material shows wherever an instance is drawn.
    camera->CaptureSource = ESceneCaptureSource::SCS_BaseColor;
    camera->ShowFlags.SetTemporalAA(false);
    camera->ShowFlags.SetFog(false);
    camera->ShowFlags.SetAtmosphere(false);
    const auto viewLocation = FVector(-1500, 0, 300);
    capture->SetActorLocation(viewLocation);
    capture->SetActorRotation((FVector(0, 0, 100) - viewLocation).Rotation());
    const auto covered = [&](int32& count) -> bool
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        camera->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FFloat16Color>{};
        if (!target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) || pixels.Num() != 256 * 256) return false;
        count = 0;
        for (const auto& pixel : pixels)
            count += pixel.R.GetFloat() + pixel.G.GetFloat() + pixel.B.GetFloat() > 0.05f;
        return true;
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("GPU model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    auto before = 0;
    if (!TestTrue(TEXT("Capture before play"), covered(before)) ||
        !TestEqual(TEXT("Nothing is drawn before play"), before, 0))
        return false;
    if (!TestEqual(*FString::Printf(TEXT("GPU model effect plays: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    auto after = 0;
    const auto deadline = FPlatformTime::Seconds() + 30;
    do
    {
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0.1f);
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, false);
        if (!TestTrue(*FString::Printf(TEXT("Capture while playing: %s"), *component->LastError), covered(after)))
            return false;
        if (after > 50) break;
        FPlatformProcess::Sleep(0.01f);
    } while (FPlatformTime::Seconds() < deadline);
    if (!TestTrue(*FString::Printf(TEXT("GPU particles draw engine Cubes (%d covered pixels): %s"), after,
            *component->LastError), after > 50))
        return false;
    AddInfo(FString::Printf(TEXT("GPU model coverage: %d pixels"), after));
    component->Stop();
    return true;
}
#endif
