#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaFinishTestListener.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"

// The packages of --effect-node-fixtures (-LiberaEffectNodeFixtures=<dir>) about what an effect draws:
//  - #420 Libera.Runtime.ManyRenderers: many-renderers.lfxp (Tests/ManyRenderersFixture.cs), two renderers in one CPU Particle, as
//    Unity's LiberaManyRenderersVerification and Godot's many_renderers_smoke: at z = 3 two sprites, red of 2 m at x = -1 and
//    green of 1 m at x = 1.5; at z = -2 the same red sprite and a blue box of 1 m. Every shape is there in its own colour and
//    size, and Stop leaves nothing.
//  #369 what a Spawnable Group is:
//  - Libera.Runtime.ScopeDraws: scope-draws.lfxp (Tests/ScopeDrawsFixture.cs), every renderer inside a group, as Unity's
//    LiberaScopeDrawsVerification and Godot's scope_draws_smoke. The game's Signal "place" spawns two instances at once, 3 m
//    left and right of the owner. Seen straight from above, over a black ground that receives the decals, an instance is two
//    columns (CPU and GPU; the GPU ones in a group of their own) of 2 m cells: sprite, model, ribbon, decal, metaball and an
//    Effect node. Every cell of both instances is drawn; Stop with both running leaves nothing; a second play looks the same.
//  - Libera.Runtime.ScopeLife: scope-life.lfxp; the game hears the Signals of groups that begin and end in the steps that
//    scope-life.txt says.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaScopeDrawsTest, "Libera.Runtime.ScopeDraws",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaManyRenderersTest, "Libera.Runtime.ManyRenderers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaScopeLifeTest, "Libera.Runtime.ScopeLife",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaScopeTest
{
constexpr int32 Size = 640;
constexpr double Metres = 13;

struct FScopeScene
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    AActor* Actor = nullptr;
    ULiberaSpawnableComponent* Effect = nullptr;

    explicit FScopeScene(FAutomationTestBase& test) : Test(test)
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }

    ~FScopeScene()
    {
        if (Effect) Effect->Stop();
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    }

    bool Load(const FString& directory, const TCHAR* file)
    {
        TArray<uint8> bytes;
        if (!Test.TestTrue(*FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
            return false;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!Test.TestEqual(*FString::Printf(TEXT("Accept %s"), file), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        Actor = World->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(root);
        root->RegisterComponent();
        Effect = NewObject<ULiberaSpawnableComponent>(Actor);
        Effect->bAutoPlay = false;
        Effect->bSkipUnseenDraws = false;
        Effect->Package = package;
        return true;
    }

    // A place of the effect (metres) in the world.
    FVector World3(double x, double y, double z) const { return Effect->EffectToHostMatrix().TransformPosition(FVector(x, y, z)); }

    void Register()
    {
        Actor->AddInstanceComponent(Effect);
        Effect->RegisterComponent();
    }

    bool Play()
    {
        const auto played = Effect->Play();
        return Test.TestEqual(*FString::Printf(TEXT("Play: %s"), *Effect->LastError), played, ELiberaRuntimeResult::Ok);
    }

    void Step()
    {
        World->TimeSeconds += 1.0 / 60;
        Effect->TickComponent(1.0f / 60, LEVELTICK_All, &Effect->PrimaryComponentTick);
        Effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    }
};

void WaitForShaders()
{
    const auto deadline = FPlatformTime::Seconds() + 300;
    while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
    {
        GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        FPlatformProcess::Sleep(0.01f);
    }
}

// The receiver ground of Libera.Runtime.VisualDecalSoft: black, rough, no specular. It shows nothing itself.
UMaterial* MakeGround()
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    auto* black = NewObject<UMaterialExpressionConstant3Vector>(material);
    black->Constant = FLinearColor(0, 0, 0);
    auto* rough = NewObject<UMaterialExpressionConstant>(material);
    rough->R = 1;
    auto* specular = NewObject<UMaterialExpressionConstant>(material);
    specular->R = 0;
    for (auto* expression : {static_cast<UMaterialExpression*>(black), static_cast<UMaterialExpression*>(rough), static_cast<UMaterialExpression*>(specular)})
        material->GetExpressionCollection().AddExpression(expression);
    material->GetEditorOnlyData()->BaseColor.Connect(0, black);
    material->GetEditorOnlyData()->Roughness.Connect(0, rough);
    material->GetEditorOnlyData()->Specular.Connect(0, specular);
    material->PostEditChange();
    material->ForceRecompileForRendering();
    return material;
}

// A black ground, a sun and a camera straight above the owner.
struct FScopeView
{
    USceneCaptureComponent2D* View = nullptr;
    UTextureRenderTarget2D* Target = nullptr;
    FVector Eye = FVector::ZeroVector;

    // Registers the scene's effect too: its camera has to be known first.
    void Make(FScopeScene& scene, UStaticMesh* plane, double metres)
    {
        auto* camera = NewObject<UCameraComponent>(scene.Actor);
        camera->RegisterComponent();
        scene.Effect->EffectCameraOverride = camera;
        scene.Register();
        const auto unitsPerMetre = (scene.World3(1, 0, 0) - scene.World3(0, 0, 0)).Size();

        auto* ground = scene.World->SpawnActor<AStaticMeshActor>(scene.World3(0, 0, 0), FRotator::ZeroRotator);
        ground->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        ground->GetStaticMeshComponent()->SetStaticMesh(plane);
        ground->SetActorScale3D(FVector(30 * unitsPerMetre / 100));
        ground->GetStaticMeshComponent()->SetMaterial(0, MakeGround());
        auto* sun = scene.World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-90, 0, 0));
        sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        sun->GetLightComponent()->SetIntensity(UE_PI);
        sun->GetLightComponent()->SetCastShadows(false);

        Eye = scene.World3(0, 10, 0);
        const auto down = (scene.World3(0, 0, 0) - Eye).Rotation();
        camera->SetWorldLocationAndRotation(Eye, down);
        auto* capture = scene.World->SpawnActor<ASceneCapture2D>();
        capture->SetActorLocationAndRotation(Eye, down);
        View = capture->GetCaptureComponent2D();
        Target = NewObject<UTextureRenderTarget2D>(capture);
        Target->ClearColor = FLinearColor::Black;
        Target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
        Target->UpdateResourceImmediate();
        View->TextureTarget = Target;
        View->bCaptureEveryFrame = false;
        View->bCaptureOnMovement = false;
        View->ProjectionType = ECameraProjectionMode::Orthographic;
        View->OrthoWidth = metres * unitsPerMetre;
        View->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR; // runs the post-process chain, where GPU ribbons are drawn
        View->ShowFlags.SetTemporalAA(false);
        View->ShowFlags.SetAntiAliasing(false);
        View->ShowFlags.SetEyeAdaptation(false);
        View->ShowFlags.SetMotionBlur(false);
        View->ShowFlags.SetBloom(false);
        View->ShowFlags.SetFog(false);
        View->ShowFlags.SetAtmosphere(false);
        auto& post = View->PostProcessSettings;
        post.bOverride_AutoExposureMethod = true;
        post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
        post.bOverride_AutoExposureBias = true;
        post.AutoExposureBias = 0;
        post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        post.AutoExposureApplyPhysicalCameraExposure = false;
        View->PostProcessBlendWeight = 1;
    }

    // The picture, twice: the first capture after a shader finished compiling may still use the fallback.
    bool Take(FScopeScene& scene, const TCHAR* label, TArray<FFloat16Color>& pixels)
    {
        for (auto pass = 0; pass < 2; ++pass)
        {
            scene.World->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            View->CaptureScene();
            FlushRenderingCommands();
            WaitForShaders();
        }
        if (!scene.Test.TestTrue(TEXT("Read the picture"), Target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) &&
                pixels.Num() == Size * Size)) return false;
        LiberaTestCapture::Save(label, Size, pixels);
        return true;
    }

    // The pixel that shows a place.
    FIntPoint At(const FVector& place) const
    {
        const auto local = View->GetComponentQuat().UnrotateVector(place - Eye);
        const auto scale = Size / View->OrthoWidth;
        return {FMath::RoundToInt32(Size / 2 + local.Y * scale), FMath::RoundToInt32(Size / 2 - local.Z * scale)};
    }
};

bool Fixtures(FAutomationTestBase& test, FString& directory)
{
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), directory)) return true;
    LiberaTestSkip::MissingArgument(test, TEXT("LiberaEffectNodeFixtures"));
    return false;
}
}

bool FLiberaScopeDrawsTest::RunTest(const FString&)
{
    using namespace LiberaScopeTest;
    FString directory;
    if (!Fixtures(*this, directory)) return true;
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("scope-draws.lfxp"))) return false;
    auto* effect = scene.Effect;
    auto stage = FScopeView();
    stage.Make(scene, plane, Metres);

    // The part of each cell's middle 1.6 m that is not black, by the cell's name.
    const auto cells = [&](const TCHAR* label, TMap<FString, double>& result)
    {
        TArray<FFloat16Color> pixels;
        if (!stage.Take(scene, label, pixels)) return false;
        const auto half = static_cast<int32>(.8 * Size / Metres);
        const TCHAR* rows[] = {TEXT("sprite"), TEXT("model"), TEXT("ribbon"), TEXT("decal"), TEXT("metaball"), TEXT("effect node")};
        auto text = FString();
        for (const auto left : {-3.0, 3.0})
            for (const auto column : {-1.0, 1.0})
                for (auto row = 0; row < UE_ARRAY_COUNT(rows); ++row)
                {
                    const auto at = stage.At(scene.World3(left + column, 0, 5 - 2 * row));
                    const auto x = at.X, y = at.Y;
                    auto lit = 0;
                    for (auto v = y - half; v < y + half; ++v)
                        for (auto u = x - half; u < x + half; ++u)
                        {
                            const auto& pixel = pixels[FMath::Clamp(v, 0, Size - 1) * Size + FMath::Clamp(u, 0, Size - 1)];
                            // 0.01 of linear light is the 0.1 of the other engines' sRGB pictures.
                            lit += FMath::Max3(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat()) > .01f;
                        }
                    const auto name = FString::Printf(TEXT("%s %s %s"), left < 0 ? TEXT("left") : TEXT("right"), column < 0 ? TEXT("CPU") : TEXT("GPU"), rows[row]);
                    result.Add(name, lit / (4.0 * half * half));
                    text += FString::Printf(TEXT("%s %.3f, "), *name, result[name]);
                }
        AddInfo(FString(label) + TEXT(": ") + text);
        return true;
    };
    const auto play = [&]
    {
        if (!scene.Play()) return false;
        for (const auto x : {-3.0, 3.0})
            if (!TestEqual(TEXT("The Signal spawns an instance"), effect->SendSignalLocation(TEXT("place"), scene.World3(x, 0, 0)), ELiberaRuntimeResult::Ok))
                return false;
        // GPU decals come from rows that are read back a few frames later; the shaders compile on the way.
        for (auto frame = 0; frame < 30; ++frame)
        {
            scene.Step();
            WaitForShaders();
        }
        return true;
    };

    TMap<FString, double> first, stopped, again;
    if (!play() || !cells(TEXT("scope-draws"), first)) return false;
    for (const auto& cell : first)
        TestTrue(*FString::Printf(TEXT("%s is drawn (%.3f of its cell)"), *cell.Key, cell.Value), cell.Value > .04);
    // #378: ribbons of the same Size are equally wide; the GPU one was twice as wide.
    for (const auto* place : {TEXT("left"), TEXT("right")})
    {
        const auto gpu = first[FString(place) + TEXT(" GPU ribbon")], cpu = first[FString(place) + TEXT(" CPU ribbon")];
        TestTrue(*FString::Printf(TEXT("The %s GPU ribbon is as wide as the CPU ribbon (%.3f, %.3f)"), place, gpu, cpu), FMath::Abs(gpu - cpu) < .03);
    }
    effect->Stop(); // with both instances running
    LiberaTestFrame::End();
    if (!cells(TEXT("stopped"), stopped)) return false;
    for (const auto& cell : stopped)
        TestTrue(*FString::Printf(TEXT("Nothing of %s is left after Stop (%.3f)"), *cell.Key, cell.Value), cell.Value == 0);
    TestEqual(TEXT("Stop releases every render object"), effect->GetRenderObjectCount(), 0);
    if (!play() || !cells(TEXT("scope-draws-again"), again)) return false;
    for (const auto& cell : again)
        TestTrue(*FString::Printf(TEXT("%s looks the same when it is played again (%.3f, %.3f)"), *cell.Key, first[cell.Key], cell.Value),
            FMath::Abs(first[cell.Key] - cell.Value) < .02);
    return true;
}

bool FLiberaManyRenderersTest::RunTest(const FString&)
{
    using namespace LiberaScopeTest;
    FString directory;
    if (!Fixtures(*this, directory)) return true;
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("many-renderers.lfxp"))) return false;
    auto stage = FScopeView();
    stage.Make(scene, plane, 10);
    // Above the ground, so that the ground does not cut the sprites.
    scene.Actor->SetActorLocation(scene.World3(0, 1, 0));
    if (!scene.Play()) return false;
    for (auto frame = 0; frame < 10; ++frame)
    {
        scene.Step();
        WaitForShaders();
    }
    TArray<FFloat16Color> pixels;
    const auto name = [&](double x, double z)
    {
        const auto at = stage.At(scene.World3(x, 0, z));
        const auto& pixel = pixels[FMath::Clamp(at.Y, 0, Size - 1) * Size + FMath::Clamp(at.X, 0, Size - 1)];
        const auto r = pixel.R.GetFloat(), g = pixel.G.GetFloat(), b = pixel.B.GetFloat(), top = FMath::Max3(r, g, b);
        // 0.01 of linear light is the 0.1 of the other engines' sRGB pictures.
        if (top < .01f) return FString(TEXT("black"));
        if (r + g + b - top > .5f * top) return FString::Printf(TEXT("mixed (%.3f %.3f %.3f)"), r, g, b);
        return FString(r == top ? TEXT("red") : g == top ? TEXT("green") : TEXT("blue"));
    };
    // A square of the given metres: its colour inside each edge, black outside.
    const auto shape = [&](double x, double z, double metres, const TCHAR* color, bool stopped)
    {
        for (const auto part : {0.0, .4, .6})
            for (const auto& side : {FVector2D(1, 0), FVector2D(-1, 0), FVector2D(0, 1), FVector2D(0, -1)})
                TestEqual(*FString::Printf(TEXT("%s of %.0f m at (%.1f, %.1f), %.1f of its size to (%.0f, %.0f)%s"), color, metres, x, z, part, side.X, side.Y,
                    stopped ? TEXT(" after Stop") : TEXT("")), name(x + side.X * part * metres, z + side.Y * part * metres),
                    FString(stopped || part > .5 ? TEXT("black") : color));
    };
    const auto shapes = [&](bool stopped)
    {
        shape(-1, 3, 2, TEXT("red"), stopped);
        shape(1.5, 3, 1, TEXT("green"), stopped);
        shape(-1, -2, 2, TEXT("red"), stopped);
        shape(1.5, -2, 1, TEXT("blue"), stopped);
    };
    if (!stage.Take(scene, TEXT("many-renderers"), pixels)) return false;
    shapes(false);
    scene.Effect->Stop();
    LiberaTestFrame::End();
    if (!stage.Take(scene, TEXT("many-renderers-stopped"), pixels)) return false;
    shapes(true);
    TestEqual(TEXT("Stop releases every render object"), scene.Effect->GetRenderObjectCount(), 0);
    return true;
}

bool FLiberaScopeLifeTest::RunTest(const FString&)
{
    using namespace LiberaScopeTest;
    FString directory;
    if (!Fixtures(*this, directory)) return true;
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read scope-life.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("scope-life.txt"))))) return false;
    TMap<int32, TArray<FString>> fire, hear;
    for (const auto& line : lines)
    {
        TArray<FString> words;
        if (line.ParseIntoArrayWS(words) != 3) continue;
        (words[0] == TEXT("fire") ? fire : hear).FindOrAdd(FCString::Atoi(*words[1])).Add(words[2]);
    }
    if (!TestTrue(TEXT("scope-life.txt says what happens"), !fire.IsEmpty() && !hear.IsEmpty())) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("scope-life.lfxp"))) return false;
    auto* listener = NewObject<ULiberaFinishTestListener>(scene.Actor);
    scene.Effect->OnSignal.AddDynamic(listener, &ULiberaFinishTestListener::Hear);
    scene.Register();
    if (!scene.Play()) return false; // step 0
    for (auto step = 1; step <= 90; ++step)
    {
        if (const auto* names = fire.Find(step))
            for (const auto& name : *names)
                TestEqual(*FString::Printf(TEXT("The game sends %s"), *name), scene.Effect->SendSignal(name), ELiberaRuntimeResult::Ok);
        scene.Step();
        auto expected = hear.FindRef(step);
        expected.Sort();
        listener->Heard.Sort();
        if (!TestTrue(*FString::Printf(TEXT("Step %d: heard '%s', expected '%s'"), step, *FString::Join(listener->Heard, TEXT(", ")),
                *FString::Join(expected, TEXT(", "))), listener->Heard == expected)) return false;
        listener->Heard.Reset();
    }
    TestFalse(TEXT("With End automatically when idle off the effect waits"), scene.Effect->GetState() == ELiberaEffectState::Finished);
    return true;
}
#endif
