#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuEffectRuntime.h"
#include "RenderingThread.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaGpuGameSmoke, Log, All);

static FAutoConsoleCommandWithWorldAndArgs LiberaGpuGameSmokeCommand(
    TEXT("Libera.GPU.Smoke"),
    TEXT("Development-only: Libera.GPU.Smoke /Game/Folder/Effect.Effect; native asset GPU readback, then stop."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& args, UWorld* world)
    {
        if (!world || args.Num() != 1)
        {
            UE_LOG(LogLiberaGpuGameSmoke, Error, TEXT("LIBERA_GPU_GAME_SMOKE_FAILED: game world and one native asset path are required."));
            return;
        }
        auto asset = LoadObject<ULiberaGpuEffectAsset>(nullptr, *args[0]);
        FString error;
        if (!asset || !asset->ValidateProgram(error))
        {
            UE_LOG(LogLiberaGpuGameSmoke, Error, TEXT("LIBERA_GPU_GAME_SMOKE_FAILED: native asset load/validation: %s"), *error);
            return;
        }
        auto actor = world->SpawnActor<AActor>();
        if (!actor)
        {
            UE_LOG(LogLiberaGpuGameSmoke, Error, TEXT("LIBERA_GPU_GAME_SMOKE_FAILED: cannot spawn gameplay actor."));
            return;
        }
        auto root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        actor->AddInstanceComponent(root);
        root->RegisterComponent();
        auto runtime = NewObject<ULiberaGpuEffectRuntime>(actor);
        runtime->Initialize(actor);
        FVector cameraPosition = FVector::ZeroVector;
        FRotator cameraRotation = FRotator::ZeroRotator;
        if (auto controller = world->GetFirstPlayerController())
            controller->GetPlayerViewPoint(cameraPosition, cameraRotation);
        actor->SetActorLocation(cameraPosition + cameraRotation.Vector() * 10);
        runtime->ConfigureEmitter(100, 1);
        auto passed = runtime->SetEffect(asset) && runtime->Play();
        FString report = runtime->LastError;
        if (passed)
        {
            runtime->Tick(0.016f);
            passed = runtime->VerifyGpuSmoke(report);
        }
        runtime->Pause();
        runtime->Stop();
        FlushRenderingCommands();
        actor->Destroy();
        if (passed)
        {
            UE_LOG(LogLiberaGpuGameSmoke, Display, TEXT("LIBERA_GPU_GAME_SMOKE_PASSED asset=%s %s"), *args[0], *report);
        }
        else
        {
            UE_LOG(LogLiberaGpuGameSmoke, Error, TEXT("LIBERA_GPU_GAME_SMOKE_FAILED asset=%s %s"), *args[0], *report);
        }
    }));

#endif
