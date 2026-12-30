#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "Transport/LiberaHandoffTimings.h"
#include "RenderingThread.h"
#include "UObject/UObjectIterator.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"

// #265 draw batching (docs/design/draw-batching.md) in pixels, for two effects beside the -LiberaDrawOrderFixtures=<dir>
// folder: direct-sprite.lfxp (one Direct Draw sprite, a CPU sprite card on the GPU sprite path) and
// samples/CpuFountain.lfxp (a Procedural Material: its own pixel program and Pixel Time per effect). Eight effects of
// each at different places, some overlapping on screen, at different time dilations (0.25x to 2x: they still batch),
// one of them hidden. The shared effect world batches them (fewer batches than drawn effects); then time stops (0x) and
// the capture with batching on must equal the capture of the same frame with libera.Render.BatchDraws 0 (each effect
// its own primitive) within the pixel tolerance, the hidden effect drawn in neither. Needs a real RHI.
// #300: comparison/engine-fountain-time-1k.lfxp, whose Procedural Material's colour is half the effect's local time,
// started four frames apart (one stopped and played again): one batch all the same, each member with its own time; the
// picture also equals the one whose time is a material parameter (libera.Render.TimePerParticle 0), which then splits.
// samples/ShockwaveInPicture.lfxp, a burst of one particle: two share a batch, and once every particle is dead no batch is left,
// though both effects still play.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaDrawBatchPixelTest, "Libera.Runtime.DrawBatching",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool LiberaDrawBatchPixels(FAutomationTestBase& test, const FString& path, bool readsTime = false);
void LiberaDrawBatchDeadParticles(FAutomationTestBase& test, const FString& path);
}

bool FLiberaDrawBatchPixelTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddError(TEXT("Pass -LiberaDrawOrderFixtures=<dir>."));
        return false;
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("Draw batching pixels need a real RHI."));
        return false;
    }
    LiberaDrawBatchPixels(*this, FPaths::Combine(directory, TEXT(".."), TEXT("direct-sprite.lfxp")));
    LiberaDrawBatchPixels(*this, FPaths::Combine(directory, TEXT(".."), TEXT("samples"), TEXT("CpuFountain.lfxp")));
    LiberaDrawBatchPixels(*this, FPaths::Combine(directory, TEXT(".."), TEXT("comparison"), TEXT("engine-fountain-time-1k.lfxp")), true);
    LiberaDrawBatchDeadParticles(*this, FPaths::Combine(directory, TEXT(".."), TEXT("samples"), TEXT("ShockwaveInPicture.lfxp")));
    return !HasAnyErrors();
}

namespace
{
bool LiberaDrawBatchPixels(FAutomationTestBase& test, const FString& path, bool readsTime)
{
    const auto name = FPaths::GetCleanFilename(path);
    TArray<uint8> bytes;
    if (!test.TestTrue(*(TEXT("Read ") + name), FFileHelper::LoadFileToArray(bytes, *path)))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(*(TEXT("Accept ") + name), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* batching = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Render.BatchDraws"));
    if (!test.TestNotNull(TEXT("libera.Render.BatchDraws"), batching)) return false;
    const auto previous = batching->GetInt();
    ON_SCOPE_EXIT { batching->Set(previous, ECVF_SetByCode); };
    auto* perParticle = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Render.TimePerParticle"));
    if (!test.TestNotNull(TEXT("libera.Render.TimePerParticle"), perParticle)) return false;
    const auto previousTime = perParticle->GetInt();
    ON_SCOPE_EXIT { perParticle->Set(previousTime, ECVF_SetByCode); };
    perParticle->Set(1, ECVF_SetByCode);

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };

    const auto eye = FVector(-900, 0, 0);
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    constexpr int32 kLbEffects = 8;
    const float dilations[kLbEffects]{1, 0.25f, 2, 0.5f, 1.5f, 1, 0.75f, 1.25f};
    TArray<ULiberaSpawnableComponent*> effects;
    TArray<AActor*> actors;
    for (auto index = 0; index < kLbEffects; ++index)
    {
        // Two rows; neighbours overlap a little on screen, the second row sits behind the first.
        const auto location = FVector(index >= 4 ? 120.0 : 0.0, (index % 4 - 1.5) * 90.0 + (index >= 4 ? 30.0 : 0.0), index >= 4 ? 40.0 : -20.0);
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(location);
        actor->CustomTimeDilation = dilations[index];
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!readsTime && !test.TestEqual(*FString::Printf(TEXT("Play %d: %s"), index, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
            return false;
        effects.Add(effect);
        actors.Add(actor);
    }
    ON_SCOPE_EXIT { for (auto* effect : effects) effect->Stop(); };
    actors[5]->SetActorHiddenInGame(true);

    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(128, 128, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 50;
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

    // frozen: no time passes (the same frame drawn again).
    const auto frames = [&](int32 count, bool frozen)
    {
        for (auto index = 0; index < count; ++index)
        {
            if (!frozen) world->TimeSeconds += 1.0 / 60;
            for (auto* effect : effects)
            {
                const auto dilation = frozen ? 0.0f : effect->GetOwner()->CustomTimeDilation;
                effect->TickComponent(dilation / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                effect->UpdateOwnerPresentation();
            }
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, frozen ? 0.0f : 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
        }
        view->CaptureScene();
        FlushRenderingCommands();
    };
    const auto read = [&](TArray<FFloat16Color>& pixels)
    {
        return target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) && pixels.Num() == 128 * 128;
    };

    batching->Set(1, ECVF_SetByCode);
    if (readsTime)
    {
        for (auto* effect : effects)
        {
            if (!test.TestEqual(*(TEXT("Play: ") + effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
            frames(4, false);
        }
        effects[2]->Stop();
        if (!test.TestEqual(TEXT("Play again"), effects[2]->Play(), ELiberaRuntimeResult::Ok)) return false;
    }
    LiberaHandoffTimings::GValueParticles = 0;
    frames(30, false);
    if (readsTime) test.TestTrue(*(name + TEXT(": its particles carry their time")), LiberaHandoffTimings::GValueParticles.load() > 0);
    frames(2, true);
    auto batches = 0, members = 0;
    LiberaCpuSpriteBatches::Stats(world, batches, members);
    test.AddInfo(FString::Printf(TEXT("%s, batching on: %d batches draw %d effect draws"), *name, batches, members));
    test.TestTrue(*(name + TEXT(": the effects share batches")), batches > 0 && members >= 2 * batches);
    test.TestTrue(*(name + TEXT(": the hidden effect is not a member")), members <= kLbEffects - 1);
    if (readsTime)
    {
        test.TestEqual(*(name + TEXT(": effects of any age draw in one batch")), batches, 1);
        test.TestEqual(*(name + TEXT(": every drawn effect is a member")), members, kLbEffects - 1);
    }
    TArray<FFloat16Color> on;
    if (!test.TestTrue(TEXT("Read the batched capture"), read(on))) return false;

    batching->Set(0, ECVF_SetByCode);
    frames(2, true);
    LiberaCpuSpriteBatches::Stats(world, batches, members);
    test.TestEqual(*(name + TEXT(": batching off, no batch draws")), batches, 0);
    TArray<FFloat16Color> off;
    if (!test.TestTrue(TEXT("Read the separate capture"), read(off))) return false;

    auto lit = 0, different = 0;
    auto worst = 0.0f;
    for (auto index = 0; index < on.Num(); ++index)
    {
        const auto a = FLinearColor(on[index]), b = FLinearColor(off[index]);
        if (b.R + b.G + b.B > 0.02f) ++lit;
        const auto difference = FMath::Max3(FMath::Abs(a.R - b.R), FMath::Abs(a.G - b.G), FMath::Abs(a.B - b.B));
        worst = FMath::Max(worst, difference);
        if (difference > 0.02f) ++different;
    }
    test.AddInfo(FString::Printf(TEXT("%s: %d lit pixels, %d differ (worst %.4f)"), *name, lit, different, worst));
    test.TestTrue(*(name + TEXT(": the effects are drawn")), lit > 40);
    test.TestTrue(*(name + TEXT(": batched and separate draws look the same")), different <= on.Num() / 500);
    // #300: a material value that changes every frame (here an animated one, below the time) must not make draw objects every frame.
    // meets: every second frame all effects have the same time, so the batches merge and split.
    const auto keeps = [&](const TCHAR* what, bool meets = false)
    {
        const auto objects = []
        {
            auto count = 0;
            for (TObjectIterator<UMaterialInstanceDynamic> it; it; ++it) ++count;
            for (TObjectIterator<UTexture2D> it; it; ++it) ++count;
            return count;
        };
        // A fountain that still fills outgrows its batch now and then, and a larger one is made (LiberaCpuSpriteBatches::Capacity).
        // So the particle counts are steady first, also the slowest effect's: then nothing at all may be made.
        for (auto* actor : actors) actor->CustomTimeDilation = 4;
        frames(60, false);
        // One speed for all, so no two effects of different ages have the same time for a moment and share a new batch (meets does).
        for (auto* actor : actors) actor->CustomTimeDilation = 1;
        const auto meet = [&](int32 frame) { if (meets) perParticle->Set(frame % 2, ECVF_SetByCode); };
        for (auto frame = 0; frame < 4; ++frame)
        {
            meet(frame);
            frames(1, false);
        }
        const auto primitivesBefore = LiberaCpuSpriteBatches::PrimitivesMade();
        const auto objectsBefore = objects();
        constexpr int32 kLbFrames = 30;
        for (auto frame = 0; frame < kLbFrames; ++frame)
        {
            // No master reads this one, so the picture stays; the batches tell materials apart by every value.
            if (!readsTime)
                for (TObjectIterator<UMaterialInstanceDynamic> it; it; ++it)
                    it->SetScalarParameterValue(TEXT("LiberaTestAnimated"), float(frame + 1));
            meet(frame);
            frames(1, false);
            if (!meets) continue;
            LiberaCpuSpriteBatches::Stats(world, batches, members);
            test.TestEqual(*FString::Printf(TEXT("%s: batches while the effects %s"), *name, frame % 2 ? TEXT("meet") : TEXT("differ")),
                batches, frame % 2 ? 1 : kLbEffects - 1);
        }
        const auto primitives = int32(LiberaCpuSpriteBatches::PrimitivesMade() - primitivesBefore), made = objects() - objectsBefore;
        LiberaCpuSpriteBatches::Stats(world, batches, members);
        test.AddInfo(FString::Printf(TEXT("%s, %s: %d primitives, %d materials and textures made in %d frames, %d batches"), *name, what,
            primitives, made, kLbFrames, batches));
        test.TestEqual(*FString::Printf(TEXT("%s: %s makes no primitive"), *name, what), primitives, 0);
        test.TestEqual(*FString::Printf(TEXT("%s: %s makes no material or texture"), *name, what), made, 0);
        test.TestTrue(*FString::Printf(TEXT("%s: %s still draws"), *name, what), batches > 0);
    };
    if (!readsTime)
    {
        batching->Set(1, ECVF_SetByCode);
        keeps(TEXT("an animated value"));
        // #394: a material that stays the same is not written again, and one that reads no Custom value and no time of its own
        // particles gets none.
        LiberaHandoffTimings::GMaterialWrites = 0;
        LiberaHandoffTimings::GValueParticles = 0;
        frames(10, false);
        test.TestEqual(*(name + TEXT(": writes of a material that stays the same")), LiberaHandoffTimings::GMaterialWrites.load(), uint64(0));
        test.TestEqual(*(name + TEXT(": particles with material values that nothing reads")), LiberaHandoffTimings::GValueParticles.load(), uint64(0));
        return true;
    }

    // The time as a material parameter: the reference picture, one draw per age.
    batching->Set(1, ECVF_SetByCode);
    perParticle->Set(0, ECVF_SetByCode);
    frames(2, true);
    LiberaCpuSpriteBatches::Stats(world, batches, members);
    test.TestTrue(*(name + TEXT(": with the time in the material, effects of different ages do not share a batch")), batches > 1);
    TArray<FFloat16Color> reference;
    if (!test.TestTrue(TEXT("Read the reference capture"), read(reference))) return false;
    different = 0;
    worst = 0;
    for (auto index = 0; index < on.Num(); ++index)
    {
        const auto a = FLinearColor(on[index]), b = FLinearColor(reference[index]);
        const auto difference = FMath::Max3(FMath::Abs(a.R - b.R), FMath::Abs(a.G - b.G), FMath::Abs(a.B - b.B));
        worst = FMath::Max(worst, difference);
        if (difference > 0.02f) ++different;
    }
    test.AddInfo(FString::Printf(TEXT("%s: %d pixels differ from the time as a parameter (worst %.4f)"), *name, different, worst));
    test.TestTrue(*(name + TEXT(": each effect shows its own time")), different <= on.Num() / 500);
    keeps(TEXT("the time in the material"));
    test.TestTrue(*(name + TEXT(": the time in the material splits the batches")), batches > 1);
    // From the side: effects at the same distance have no order of their own, so one batch per effect may draw them either way.
    camera->SetWorldLocation(eye + FVector(0, 7, 0));
    capture->SetActorLocation(eye + FVector(0, 7, 0));
    keeps(TEXT("a value that is now and then the same"), true);
    // The batches that wait are hidden and the others shown: the picture is the one of separate draws. Both states from the kept
    // batches first, as separate draws end them.
    TArray<FFloat16Color> kept[2], separate[2];
    for (const auto batched : {1, 0})
    {
        batching->Set(batched, ECVF_SetByCode);
        for (const auto meeting : {1, 0})
        {
            perParticle->Set(meeting, ECVF_SetByCode);
            const auto made = LiberaCpuSpriteBatches::PrimitivesMade();
            frames(batched ? 2 : 6, true); // new draws are measured some frames later, and their order comes from their bounds
            if (!test.TestTrue(TEXT("Read a capture of the kept batches or the separate draws"), read((batched ? kept : separate)[meeting]))) return false;
            if (batched) test.TestEqual(*(name + TEXT(": the picture is of kept batches")), LiberaCpuSpriteBatches::PrimitivesMade(), made);
        }
    }
    for (const auto meeting : {1, 0})
    {
        auto shown = 0, wrong = 0;
        for (auto index = 0; index < kept[meeting].Num(); ++index)
        {
            const auto a = FLinearColor(kept[meeting][index]), b = FLinearColor(separate[meeting][index]);
            if (b.R + b.G + b.B > 0.02f) ++shown;
            if (FMath::Max3(FMath::Abs(a.R - b.R), FMath::Abs(a.G - b.G), FMath::Abs(a.B - b.B)) > 0.02f) ++wrong;
        }
        const auto* state = meeting ? TEXT("after they met") : TEXT("after they split");
        test.AddInfo(FString::Printf(TEXT("%s, %s: %d lit pixels, %d differ"), *name, state, shown, wrong));
        test.TestTrue(*FString::Printf(TEXT("%s, %s: drawn"), *name, state), shown > 40);
        test.TestTrue(*FString::Printf(TEXT("%s, %s: batched and separate draws look the same"), *name, state), wrong == 0);
    }
    return true;
}

void LiberaDrawBatchDeadParticles(FAutomationTestBase& test, const FString& path)
{
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read the burst"), FFileHelper::LoadFileToArray(bytes, *path))) return;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept the burst"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return;
    auto* batching = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Render.BatchDraws"));
    if (!test.TestNotNull(TEXT("libera.Render.BatchDraws"), batching)) return;
    const auto previous = batching->GetInt();
    ON_SCOPE_EXIT { batching->Set(previous, ECVF_SetByCode); };
    batching->Set(1, ECVF_SetByCode);

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("World of the bursts"), world)) return;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(FVector(-900, 0, 0), FRotator::ZeroRotator);
    TArray<ULiberaSpawnableComponent*> effects;
    for (const auto side : {-200.0, 200.0})
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(FVector(0, side, 0));
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!test.TestEqual(*(TEXT("Play a burst: ") + effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return;
        effects.Add(effect);
    }
    ON_SCOPE_EXIT { for (auto* effect : effects) effect->Stop(); };

    for (auto frame = 1; frame <= 119; ++frame)
    {
        world->TimeSeconds += 1.0 / 60;
        for (auto* effect : effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        if (frame != 30 && frame != 119) continue;
        auto batches = 0, members = 0;
        LiberaCpuSpriteBatches::Stats(world, batches, members);
        test.AddInfo(FString::Printf(TEXT("bursts, frame %d: %d batches draw %d effect draws"), frame, batches, members));
        for (const auto* effect : effects) test.TestTrue(TEXT("The bursts still play"), !effect->IsOver());
        test.TestEqual(frame == 30 ? TEXT("Two bursts draw in one batch") : TEXT("No batch is left once every particle is dead"),
            batches, frame == 30 ? 1 : 0);
        test.TestEqual(TEXT("Members of the bursts' batches"), members, frame == 30 ? 2 : 0);
    }
}
}
#endif
