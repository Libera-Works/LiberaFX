#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaQualityLibrary.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/UnrealType.h"

// Where the plane of a Fluid 2D stands and which way round, by the list place.txt (-LiberaFluidFixtures=<dir>,
// Tests/Fluid2DPlaceFixtures.cs says what its lines mean). Unity and Godot check the same list.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluid2DPlaceTest, "Libera.Runtime.Spawnable.Fluid2DPlace",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluid2DPlaceTest::RunTest(const FString&)
{
    constexpr auto Size = 256;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidFixtures="), directory) || directory.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluidFixtures"));
    auto lines = TArray<FString>{};
    if (!TestTrue(TEXT("Read place.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("place.txt"))))) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ULiberaEffectComponent* effect = nullptr;
    const auto previousTier = ULiberaQualityLibrary::GetLiberaQualityTier();
    ON_SCOPE_EXIT
    {
        ULiberaQualityLibrary::SetLiberaQualityTier(previousTier);
        if (effect) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* captureActor = world->SpawnActor<ASceneCapture2D>();
    auto* view = captureActor->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetEyeAdaptation(false);
    view->ShowFlags.SetMotionBlur(false);
    view->ShowFlags.SetBloom(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    view->ShowFlags.SetLensFlares(false);
    view->ShowFlags.SetGrain(false);
    view->ShowFlags.SetVignette(false); // the engine's own darkening towards the corners is a tenth at the edges of the water
    LiberaTestCapture::UngradedColours(*view);
    // This world has no player: without a camera of its own the effect's sprites would face nothing.
    auto* camera = NewObject<UCameraComponent>(captureActor);
    camera->SetupAttachment(captureActor->GetRootComponent());
    camera->AspectRatio = 1;
    camera->RegisterComponent();
    ADirectionalLight* sun = nullptr;
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();

    // Effect space (X right, Y up, Z forward, metres) in Unreal's world, by hand and not through the code under test.
    const auto toHost = [](double x, double y, double z) { return FVector(z, x, y) * 100; };
    auto pixels = TArray<FFloat16Color>{}, before = TArray<FFloat16Color>{};
    const auto pixelOf = [&](const FVector& point)
    {
        const auto local = captureActor->GetActorTransform().InverseTransformPosition(point);
        const auto half = view->ProjectionType == ECameraProjectionMode::Orthographic ? view->OrthoWidth / 2
            : FMath::Tan(FMath::DegreesToRadians(view->FOVAngle / 2)) * local.X;
        return FVector2D((0.5 + local.Y / half / 2) * Size, (0.5 - local.Z / half / 2) * Size);
    };
    const auto pixelAt = [&](const FVector2D& at)
    {
        return pixels[FMath::Clamp(int32(at.Y), 0, Size - 1) * Size + FMath::Clamp(int32(at.X), 0, Size - 1)].GetFloats();
    };
    const auto shoot = [&]
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        for (auto pass = 0; pass < 4; ++pass)
        {
            view->CaptureScene();
            FlushRenderingCommands();
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
            }
        }
        before = MoveTemp(pixels);
        target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
    };
    const auto advance = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            ++GFrameCounter; // the level's light is taken once per frame
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::EndAndWaitForGpu();
        }
        shoot();
    };
    auto checks = 0;
    for (const auto& line : lines)
    {
        auto words = TArray<FString>{};
        line.ParseIntoArrayWS(words);
        if (words.IsEmpty()) continue;
        const auto kind = words[0];
        const auto number = [&](int32 index) { return FCString::Atod(*words[index]); };
        const auto point = [&](int32 index) { return toHost(number(index), number(index + 1), number(index + 2)); };
        if (kind == TEXT("camera"))
        {
            const auto eye = point(1);
            captureActor->SetActorLocationAndRotation(eye, (point(4) - eye).Rotation());
            view->FOVAngle = float(number(7));
            view->ProjectionType = ECameraProjectionMode::Perspective;
            camera->SetFieldOfView(view->FOVAngle);
            camera->SetProjectionMode(view->ProjectionType);
        }
        else if (kind == TEXT("orthographic"))
        {
            const auto eye = point(1);
            captureActor->SetActorLocationAndRotation(eye, (point(4) - eye).Rotation());
            view->OrthoWidth = float(number(7) * 100);
            view->ProjectionType = ECameraProjectionMode::Orthographic;
            camera->SetOrthoWidth(view->OrthoWidth);
            camera->SetProjectionMode(view->ProjectionType);
        }
        else if (kind == TEXT("play"))
        {
            auto bytes = TArray<uint8>{};
            if (!TestTrue(TEXT("Read ") + words[1], FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, words[1])))) return false;
            auto* package = NewObject<ULiberaSpawnableAsset>();
            if (!TestEqual(TEXT("Accept ") + words[1], package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
            if (effect)
            {
                effect->Stop();
                effect->DestroyComponent();
            }
            effect = NewObject<ULiberaEffectComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package;
            // As a Blueprint or the Details panel sets it.
            const auto* property = FindFProperty<FObjectProperty>(ULiberaEffectComponent::StaticClass(), TEXT("EffectCameraOverride"));
            if (!TestTrue(TEXT("Effect Camera Override can be edited, and set by a Blueprint"), property &&
                    property->HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible) && !property->HasAnyPropertyFlags(CPF_BlueprintReadOnly))) return false;
            property->SetObjectPropertyValue_InContainer(effect, camera);
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            if (!TestEqual(FString::Printf(TEXT("Play %s: %s"), *words[1], *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
            advance(int32(number(2)));
        }
        else if (kind == TEXT("tier"))
        {
            ULiberaQualityLibrary::SetLiberaQualityTier(int32(number(1)));
            if (number(2) > 0) advance(int32(number(2)));
        }
        else if (kind == TEXT("ambient")) continue; // a sky light cannot be read here: a lit fluid takes its own, which is the same
        else if (kind == TEXT("sun"))
        {
            if (!sun)
            {
                sun = world->SpawnActor<ADirectionalLight>();
                sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
                sun->GetLightComponent()->SetLightColor(FLinearColor::White);
            }
            sun->GetLightComponent()->SetIntensity(float(number(4)) * UE_PI);
            sun->GetLightComponent()->SetVisibility(number(4) > 0);
            sun->GetLightComponent()->SetWorldRotation((-point(1)).Rotation());
        }
        else if (kind == TEXT("shows"))
        {
            const auto seen = pixelAt(pixelOf(point(1)));
            TestTrue(FString::Printf(TEXT("%s: light %.3f"), *line, seen.R + seen.G), FMath::Abs(seen.R + seen.G - number(4)) <= number(4) * 0.1);
            ++checks;
        }
        else if (kind == TEXT("picture")) LiberaTestCapture::Save(words[1], target, pixels);
        else if (kind == TEXT("wet") || kind == TEXT("dry"))
        {
            const auto at = pixelOf(point(1));
            const auto colour = pixelAt(at);
            const auto light = FMath::Max3(colour.R, colour.G, colour.B);
            const auto wet = kind == TEXT("wet");
            TestTrue(FString::Printf(TEXT("%s: pixel %.0f, %.0f has light %.3f"), *line, at.X, at.Y, light), wet ? light > 0.1f : light < 0.02f);
            ++checks;
        }
        else if (kind == TEXT("moved"))
        {
            auto sum = FVector2D::ZeroVector;
            auto weight = 0.0;
            for (auto index = 0; index < pixels.Num() && before.Num() == pixels.Num(); ++index)
            {
                const auto a = pixels[index].GetFloats(), b = before[index].GetFloats();
                const auto change = FMath::Abs(a.R - b.R) + FMath::Abs(a.G - b.G) + FMath::Abs(a.B - b.B);
                if (change < 0.02f) continue;
                sum += FVector2D(index % Size, index / Size) * change;
                weight += change;
            }
            if (!TestTrue(line + TEXT(": the picture has changed"), weight > 0)) continue;
            const auto centre = sum / weight;
            for (auto other = 4; other + 2 < words.Num(); other += 3)
                TestTrue(FString::Printf(TEXT("%s: the change is around pixel %.0f, %.0f"), *line, centre.X, centre.Y),
                    FVector2D::Distance(centre, pixelOf(point(1))) < FVector2D::Distance(centre, pixelOf(point(other))));
            ++checks;
        }
        else if (kind == TEXT("brighter"))
        {
            const auto lightOf = [&](int32 index)
            {
                const auto seen = pixelAt(pixelOf(point(index)));
                return seen.R + seen.G;
            };
            const auto light = lightOf(1);
            for (auto other = 4; other + 2 < words.Num(); other += 3)
                TestTrue(FString::Printf(TEXT("%s: light %.3f, and %.3f at %d"), *line, light, lightOf(other), other),
                    light > 0.05f && light >= lightOf(other) * 1.2f);
            ++checks;
        }
        else if (kind == TEXT("even"))
        {
            const auto lightOf = [&](int32 index)
            {
                const auto seen = pixelAt(pixelOf(point(index)));
                return seen.R + seen.G;
            };
            const auto light = lightOf(1);
            for (auto other = 4; other + 2 < words.Num(); other += 3)
                TestTrue(FString::Printf(TEXT("%s: light %.3f, and %.3f at %d"), *line, light, lightOf(other), other),
                    light > 0.05f && FMath::Abs(lightOf(other) - light) <= light * 0.1f);
            ++checks;
        }
        else if (kind == TEXT("dim"))
        {
            const auto seen = pixelAt(pixelOf(point(1)));
            TestTrue(FString::Printf(TEXT("%s: light %.3f"), *line, seen.R + seen.G), seen.R + seen.G < number(4));
            ++checks;
        }
        else AddError(TEXT("Unknown line in place.txt: ") + line);
    }
    TestTrue(TEXT("The list has points"), checks > 20);
    return !HasAnyErrors();
}
#endif
