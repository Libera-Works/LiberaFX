#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Procedural/LiberaProceduralMaterial.h"
#include "Procedural/LiberaProceduralMesh.h"
#include "Procedural/LiberaVertexAnimationModel.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/renderer/VertexAnimation.h"

// #351 (docs/design/vertex-animation.md).
//  - Poses: the two files of the Core test (-LiberaVertexAnimationFiles=<Tests/Fixtures/VertexAnimation>), drawn by the "Moving"
//    master at a place in the animation, give the picture of the mesh that Core's own pose has there, with its normals as colours.
//  - The effect of the Godot and Unity checks (-LiberaVertexAnimationFixture=vertex-animation.lfxp): a box of eight cubes breaks,
//    played in four ways. At 2.5 s the Direct Draw is in the middle of the clip (the effect's time), the particle that was born at
//    0.25 s and lives for ever at a quarter, the one whose pin Animation holds 0.75 there, and the one without a loop at its end.
//    The outer edge of a box is 0.49 m from its middle when whole and 1.24 m when broken.
//  - The same boxes drawn by four GPU particles (-LiberaVertexAnimationGpuFixture=vertex-animation-gpu.lfxp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaVertexAnimationTest, "Libera.Runtime.VertexAnimation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaVertexAnimationTest
{
USceneCaptureComponent2D* MakeView(UWorld* world, const FVector& at, const FRotator& look, int32 width, int32 height, double across)
{
    auto* view = world->SpawnActor<ASceneCapture2D>(at, look)->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(view);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(width, height, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = view->bCaptureOnMovement = false;
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = across;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    return view;
}

TArray<FFloat16Color> Picture(UWorld* world, USceneCaptureComponent2D* view, const FString& name, TFunctionRef<void()> frame)
{
    const auto capture = [&]
    {
        for (auto pass = 0; pass < 3; ++pass)
        {
            frame();
            world->SendAllEndOfFrameUpdates();
            LiberaTestFrame::End();
            view->CaptureScene();
            FlushRenderingCommands();
        }
    };
    capture();
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    FAssetCompilingManager::Get().FinishAllCompilation();
    capture();
    auto pixels = TArray<FFloat16Color>{};
    view->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
    LiberaTestCapture::Save(name, view->TextureTarget.Get(), pixels);
    return pixels;
}

TArray<bool> Lit(UWorld* world, USceneCaptureComponent2D* view, const FString& name, TFunctionRef<void()> frame)
{
    auto lit = TArray<bool>{};
    for (const auto& pixel : Picture(world, view, name, frame)) lit.Add(pixel.G.GetFloat() > 0.1f);
    return lit;
}

// A Procedural Material that shows the direction of the surface's normal: Surface Normal * 0.5 + 0.5.
struct FNormalProgram
{
    TStrongObjectPtr<UTexture2D> Texture;
    float Count = 3; // two steps and one

    FNormalProgram()
    {
        constexpr auto none = static_cast<float>(liberafx::procedural::kPixelNoInput);
        constexpr auto surfaceNormal = static_cast<float>(liberafx::procedural::PixelOperation::SurfaceNormal);
        constexpr auto multiplyAdd = static_cast<float>(liberafx::procedural::FusedPixelOperation::MultiplyAdd);
        const auto rows = std::array{surfaceNormal, 0.0f, none, none, none, none, 0.0f, 0.0f,
            multiplyAdd, 0.0f, 0.0f, -1.0f, -1.0f, none, 0.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f};
        auto* texture = UTexture2D::CreateTransient(liberafx::procedural::kLbProgramTextureWidth, 1, PF_A32B32G32R32F);
        texture->SRGB = false;
        texture->Filter = TF_Nearest;
        auto& mip = texture->GetPlatformData()->Mips[0];
        liberafx::procedural::programTexels(rows.data(), rows.size(), static_cast<float*>(mip.BulkData.Lock(LOCK_READ_WRITE)));
        mip.BulkData.Unlock();
        texture->UpdateResource();
        Texture.Reset(texture);
    }
};

// Turned, sized and moved: the movement is in the instance's own space.
FTransform Placed()
{
    return FTransform(FRotator(20, 30, 10), FVector(40, -30, 20), FVector(1.5, 0.75, 1.25));
}

UInstancedStaticMeshComponent* Show(AActor* actor, UStaticMesh* mesh, UMaterialInterface* master, const FNormalProgram& program, float place)
{
    auto* material = UMaterialInstanceDynamic::Create(master, actor);
    material->SetTextureParameterValue(TEXT("Texture"), LiberaProceduralMaterial::WhiteTexture());
    material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 2);
    material->SetTextureParameterValue(TEXT("PixelProgram"), program.Texture.Get());
    material->SetScalarParameterValue(TEXT("PixelCount"), program.Count);
    constexpr auto placeChannel = int32(liberafx::draw::kLbVertexAnimationChannel + liberafx::draw::kLbVertexAnimationLane);
    auto* drawn = NewObject<UInstancedStaticMeshComponent>(actor);
    drawn->SetMobility(EComponentMobility::Movable);
    drawn->SetStaticMesh(mesh);
    drawn->SetMaterial(0, material);
    drawn->SetNumCustomDataFloats(placeChannel + 1);
    drawn->RegisterComponent();
    drawn->AddInstance(Placed(), true);
    for (auto lane = 0; lane < 4; ++lane) drawn->SetCustomDataValue(0, lane, 1);
    drawn->SetCustomDataValue(0, placeChannel, place, true);
    return drawn;
}

bool Poses(FAutomationTestBase& test, UWorld* world, AActor* actor, const FString& path)
{
    auto bytes = TArray<uint8>{};
    auto animation = std::make_shared<liberafx::vertex_animation::Animation>();
    const auto name = FPaths::GetBaseFilename(path);
    if (!test.TestTrue(TEXT("Read ") + path, FFileHelper::LoadFileToArray(bytes, *path) &&
            liberafx::vertex_animation::read(bytes.GetData(), bytes.Num(), *animation) == liberafx::Result::Ok)) return false;
    const auto basis = GetDefault<ULiberaSpawnableComponent>()->EffectCoordinateBasis();
    auto error = FString{};
    const auto model = FLiberaVertexAnimationModel::Find(animation, basis, error);
    if (!test.TestTrue(*FString::Printf(TEXT("%s is a model: %s"), *name, *error), model != nullptr)) return false;
    test.TestTrue(TEXT("Two effects share the frames"), FLiberaVertexAnimationModel::Find(animation, basis, error) == model);
    auto* moving = LiberaProceduralMaterial::ResolveSprite(liberafx::procedural_adapter::Blend::Opaque, error, true, true);
    auto* still = LiberaProceduralMaterial::ResolveSprite(liberafx::procedural_adapter::Blend::Opaque, error, true);
    if (!test.TestTrue(*FString::Printf(TEXT("The masters: %s"), *error), moving && still)) return false;
    auto* handle = liberafx::vertex_animation::handleOf(animation);
    ON_SCOPE_EXIT { libera_vertex_animation_release(handle); };
    const auto look = FRotator(-25, 40, 0);
    constexpr auto size = 400;
    const auto placed = model->Mesh->GetBounds().TransformBy(Placed());
    const auto reach = placed.SphereRadius * 1.05;
    auto* view = MakeView(world, placed.Origin - look.Vector() * 5000, look, size, size, reach * 2);
    const auto program = FNormalProgram{};
    // Every direction has a channel above 0.2.
    const auto isLit = [](const FFloat16Color& pixel) { return FMath::Max3(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat()) > 0.1f; };
    auto before = TArray<FFloat16Color>{};
    for (const auto place : {0.0f, 0.31f, 0.5f, 0.987f, 1.25f})
    {
        const auto frames = static_cast<float>(animation->frames);
        const auto frame = animation->loop ? (place - FMath::FloorToFloat(place)) * frames : FMath::Clamp(place, 0.0f, 1.0f) * (frames - 1);
        auto pose = LiberaProceduralModelView{};
        if (!test.TestTrue(TEXT("Core's pose"), libera_vertex_animation_pose(handle, frame, &pose) == 0)) return false;
        auto* wantedMesh = LiberaProceduralMesh::Build(pose, basis, error);
        if (!test.TestNotNull(TEXT("Core's pose as a mesh"), wantedMesh)) return false;
        const auto box = model->Mesh->GetBounds().GetBox().ExpandBy(0.1);
        const auto now = wantedMesh->GetBounds().GetBox();
        test.TestTrue(*FString::Printf(TEXT("%s at %.3f is inside the box of the movement: %s in %s"), *name, place, *now.ToString(), *box.ToString()),
            box.IsInsideOrOn(now.Min) && box.IsInsideOrOn(now.Max));
        auto* drawn = Show(actor, model->Mesh.Get(), moving, program, place);
        model->Bind(*CastChecked<UMaterialInstanceDynamic>(drawn->GetMaterial(0)));
        const auto found = Picture(world, view, FString::Printf(TEXT("%s %.3f moved"), *name, place), [] {});
        drawn->DestroyComponent();
        drawn = Show(actor, wantedMesh, still, program, 0);
        const auto wanted = Picture(world, view, FString::Printf(TEXT("%s %.3f Core"), *name, place), [] {});
        drawn->DestroyComponent();
        auto lit = 0, wrong = 0, moved = 0, turned = 0;
        for (auto pixel = 0; pixel < size * size; ++pixel)
        {
            const auto a = wanted[pixel], b = found[pixel];
            lit += isLit(a);
            wrong += isLit(a) != isLit(b);
            moved += !before.IsEmpty() && isLit(before[pixel]) != isLit(b);
            // 0.04 of a colour is about 5 degrees.
            turned += isLit(a) && isLit(b) && FMath::Max3(FMath::Abs(a.R.GetFloat() - b.R.GetFloat()),
                FMath::Abs(a.G.GetFloat() - b.G.GetFloat()), FMath::Abs(a.B.GetFloat() - b.B.GetFloat())) > 0.04f;
        }
        test.AddInfo(FString::Printf(TEXT("%s at %.3f: %d pixels, %d differ from Core's pose, %d from the place before, %d have another normal"),
            *name, place, lit, wrong, moved, turned));
        const auto gone = !animation->loop && place > 0.95f; // the pieces of the box shrink to nothing at its end
        test.TestTrue(*FString::Printf(TEXT("%s at %.3f is %s (%d pixels)"), *name, place, gone ? TEXT("gone") : TEXT("drawn"), lit),
            gone ? lit < size * size / 1000 : lit > size * size / 100);
        test.TestTrue(*FString::Printf(TEXT("%s at %.3f is Core's pose (%d of %d pixels differ)"), *name, place, wrong, lit), wrong * 200 <= lit);
        test.TestTrue(*FString::Printf(TEXT("%s at %.3f has the normals of Core's pose (%d of %d pixels differ)"), *name, place, turned, lit), turned * 100 <= lit);
        test.TestTrue(*FString::Printf(TEXT("%s has moved at %.3f"), *name, place), gone || before.IsEmpty() || moved > lit / 100);
        before = found;
    }
    return true;
}

// The effect of the Godot and Unity checks. gpu: the one whose four boxes are drawn by GPU particles.
bool Effect(FAutomationTestBase& test, UWorld* world, AActor* actor, const FString& fixture, bool gpu)
{
    const auto draws = !GUsingNullRHI;
    const auto* particles = gpu ? TEXT("GPU particles") : TEXT("CPU particles");
    auto bytes = TArray<uint8>{};
    if (!test.TestTrue(TEXT("Read ") + fixture, FFileHelper::LoadFileToArray(bytes, *fixture))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept ") + fixture, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    ON_SCOPE_EXIT
    {
        effect->Stop();
        effect->DestroyComponent();
    };
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!test.TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    // Effect X is the engine's Y and effect Y its Z; 12 m across.
    constexpr auto width = 640, height = 240;
    constexpr auto pixelsPerMetre = width / 12.0;
    auto* view = MakeView(world, FVector(-1000, 0, 0), FRotator::ZeroRotator, width, height, 1200);
    const auto tick = [&](float seconds)
    {
        effect->TickComponent(seconds, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
    };
    for (auto frame = 1; frame <= 75; ++frame)
    {
        tick(1 / 30.0f);
        LiberaTestFrame::End();
        if (!test.TestTrue(*FString::Printf(TEXT("%s: the effect plays at %.2f s: %s"), particles, frame / 30.0, *effect->LastError),
                effect->LastError.IsEmpty())) return false;
        if (!draws || (frame != 6 && frame != 75)) continue;
        const auto lit = Lit(world, view, FString::Printf(TEXT("%s effect %d"), particles, frame), [&] { tick(0); });
        // Where the outer edge of each box is; -1: it is not born yet.
        auto places = frame == 6 ? std::array{0.2, -1.0, 0.75, 0.2} : std::array{0.5, 0.25, 0.75, 1.0};
        // unreal.json: the renderers below Shader Model 5 leave GPU particles out.
        if (gpu && world->GetFeatureLevel() < ERHIFeatureLevel::SM5) places.fill(-1);
        const TCHAR* names[] = {TEXT("with the effect's time"), TEXT("of the particle"), TEXT("with a wired place"), TEXT("without a loop")};
        for (auto box = 0; box < 4; ++box)
        {
            const auto reach = 0.49 + 0.75 * FMath::Max(places[box], 0.0);
            for (const auto& corner : {FVector2D(1, 1), FVector2D(-1, 1), FVector2D(1, -1), FVector2D(-1, -1)})
                for (const auto inside : {true, false})
                {
                    const auto distance = inside ? reach - 0.07 : reach + 0.07;
                    const auto column = FMath::FloorToInt32(width / 2 + (-4.5 + 3 * box + corner.X * distance) * pixelsPerMetre);
                    const auto row = FMath::FloorToInt32(height / 2 - corner.Y * distance * pixelsPerMetre);
                    test.TestEqual(*FString::Printf(TEXT("%s: the box %s at %.2f s, %.2f m from its middle, corner %s"), particles, names[box], frame / 30.0, distance,
                        *corner.ToString()), lit[row * width + column], inside && places[box] >= 0);
                }
        }
    }
    auto logical = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
    auto submitted = uint64{};
    effect->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, submitted);
    if (!gpu) test.TestEqual(TEXT("Four cards draw once each"), batches, 4);
    return true;
}
}

bool FLiberaVertexAnimationTest::RunTest(const FString&)
{
    using namespace LiberaVertexAnimationTest;
    auto files = FString{}, fixture = FString{}, gpuFixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVertexAnimationFiles="), files))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVertexAnimationFiles"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVertexAnimationFixture="), fixture))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVertexAnimationFixture"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVertexAnimationGpuFixture="), gpuFixture))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVertexAnimationGpuFixture"));
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    const auto draws = !GUsingNullRHI;
    if (draws)
        for (const auto* name : {TEXT("Flag.lfbk"), TEXT("BreakingBox.lfbk")})
            if (!Poses(*this, world, actor, files / name)) return false;

    if (!Effect(*this, world, actor, fixture, false) || (draws && !Effect(*this, world, actor, gpuFixture, true))) return false;
    return !HasAnyErrors();
}
#endif
