#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaSpawnableAsset.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "TextureResource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaBillboardWorldTest,
    "Libera.Runtime.Matrix.WorldBillboards",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaBillboardWorldTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaBillboardFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaBillboardFixture"));
    }
    auto bytes = TArray<uint8>{};
    auto text = FString{};
    auto expected = TSharedPtr<FJsonObject>{};
    if (!TestTrue(TEXT("Compiler package and expected poses load"),
        FFileHelper::LoadFileToArray(bytes, *fixture) &&
        FFileHelper::LoadFileToString(text, *FPaths::ChangeExtension(fixture, TEXT("expected.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), expected))) return false;
    auto package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Billboard package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaBillboardWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated Billboard world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    // Host space = effect space (metres, the fixture's axes), so the draws compare with the compiler poses directly.
    component->EffectAxes = FIntVector(1, 2, 3);
    component->HostUnitsPerMetre = 1;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    component->SetComponentTickEnabled(false);
    TestEqual(TEXT("World Billboards start"), component->Play(), ELiberaRuntimeResult::Ok);
    auto capture = world->SpawnActor<ASceneCapture2D>();
    auto target = NewObject<UTextureRenderTarget2D>(capture);
    target->InitAutoFormat(640, 480);
    auto camera = capture->GetCaptureComponent2D();
    camera->TextureTarget = target;
    camera->bCaptureEveryFrame = false;
    camera->bCaptureOnMovement = false;
    camera->ShowFlags.SetLighting(false);
    camera->ShowFlags.SetAtmosphere(false);
    camera->ShowFlags.SetFog(false);
    capture->SetActorLocation(FVector(300, -450, 300));
    capture->SetActorRotation((-capture->GetActorLocation()).Rotation());
    // A frame: tick, the post-actor tick that presents the draws, then the render thread.
    auto previous = 0.0;
    auto step = [&](float delta)
    {
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
        FlushRenderingCommands();
    };
    auto vector = [](const TSharedPtr<FJsonObject>& object, const TCHAR* key)
    {
        const auto& values = object->GetArrayField(key);
        return FVector(values[0]->AsNumber(), values[1]->AsNumber(), values[2]->AsNumber());
    };
    // The Billboard groups draw through Direct Draw Model cards (one native draw per authored draw, by its node id),
    // not through one UStaticMeshComponent per node as the old draw path did.
    for (const auto& frameValue : expected->GetArrayField(TEXT("frames")))
    {
        const auto& frame = frameValue->AsObject();
        auto time = frame->GetNumberField(TEXT("timeSeconds"));
        step(static_cast<float>(time - previous));
        previous = time;
        TestFalse(TEXT("Billboards add no implicit lifetime"), component->GetState() == ELiberaEffectState::Finished);
        auto draws = TArray<FLiberaNativeDrawInfo>{};
        component->GetNativeDraws(draws);
        TestEqual(TEXT("Ordinary Groups and ordered Transform produce one native draw per authored draw"), draws.Num(),
            frame->GetArrayField(TEXT("nodes")).Num());
        for (const auto& poseValue : frame->GetArrayField(TEXT("nodes")))
        {
            const auto& pose = poseValue->AsObject();
            auto id = FGuid{};
            FGuid::Parse(pose->GetStringField(TEXT("nodeId")), id);
            auto draw = draws.FindByPredicate([&](const auto& candidate) { return candidate.DrawId == id; });
            if (!TestTrue(FString::Printf(TEXT("The authored draw %s is drawn"), *id.ToString()), draw != nullptr)) continue;
            const auto& transform = draw->LocalTransform;
            TestTrue(FString::Printf(TEXT("World position matches compiler expectation (%s: %s)"), *id.ToString(),
                *transform.GetLocation().ToString()), transform.GetLocation().Equals(vector(pose, TEXT("position")), 1e-4));
            TestTrue(FString::Printf(TEXT("Mesh-local scale matches compiler expectation (%s: %s)"), *id.ToString(),
                *transform.GetScale3D().ToString()), transform.GetScale3D().Equals(vector(pose, TEXT("scale")), 1e-4));
            auto forward = transform.GetRotation().RotateVector(FVector::ForwardVector);
            auto up = transform.GetRotation().RotateVector(FVector::UpVector);
            TestTrue(FString::Printf(TEXT("Facing agrees with explicit moving camera, without double rotation (%s: %s)"),
                *id.ToString(), *forward.ToString()), FVector::DotProduct(forward, vector(pose, TEXT("forward"))) > 0.99999);
            TestTrue(FString::Printf(TEXT("Rendered Up and roll agree with the native world matrix (%s: %s)"),
                *id.ToString(), *up.ToString()), FVector::DotProduct(up, vector(pose, TEXT("up"))) > 0.99999);
            if (pose->GetBoolField(TEXT("tree")))
                TestTrue(TEXT("Tree preserves World Up"), FVector::DotProduct(up, FVector::UpVector) > 0.99999);
        }
        if (GUsingNullRHI)
        {
            LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("the pixel half needs a real RHI"));
            continue;
        }
        world->SendAllEndOfFrameUpdates();
        camera->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FColor>{};
        TestTrue(TEXT("The actual engine render target is readable"),
            target->GameThread_GetRenderTargetResource()->ReadPixels(pixels));
        LiberaTestCapture::Save(FString::Printf(TEXT("billboard-%.1f"), time), target, pixels);
        TestTrue(TEXT("Actual rendering contains Billboard meshes"), pixels.ContainsByPredicate(
            [](const auto& pixel) { return pixel.R > 16 || pixel.G > 16 || pixel.B > 16; }));
    }
    component->Stop();
    LiberaTestWorld::Destroy(world);
    return !HasAnyErrors();
}
#endif
