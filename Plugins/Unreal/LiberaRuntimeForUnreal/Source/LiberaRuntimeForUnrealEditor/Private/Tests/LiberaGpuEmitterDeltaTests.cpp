#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "UObject/UObjectHash.h"

// #182 GPU Emitter Delta Matrix in a real Unreal world, same expectations as Godot's gpu_emitter_delta_smoke and
// Unity's LiberaGpuEmitterDeltaVerification: the effect's Owner Matrix is the Emitter Matrix of a CPU system and of a
// GPU Particle. The actor moves by one fixed step (0.5 along X and a 10 degree yaw) every tick, so each simulation
// step has a non-identity Emitter Delta Matrix. The CPU system writes Decompose(Delta Matrix) Position and Rotation
// (Quaternion) into its particle; the GPU Particle does the same from emitterDeltaMatrix (Velocity =
// emitterDeltaPosition). GPU and CPU must agree. Fixtures: `LiberaFx.Tests --emitter-delta-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuEmitterDeltaTest, "Libera.Runtime.GpuEmitterDelta",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuEmitterDeltaTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEmitterDeltaFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEmitterDeltaFixtures"));
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU Emitter Delta Matrix check."));
        return false;
    }
    TArray<FString> lines;
    FGuid cpuSystem;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read emitter-delta.txt"),
                  FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("emitter-delta.txt")))) ||
        !TestTrue(TEXT("emitter-delta.txt names the CPU system"),
                  lines.Num() >= 1 && lines[0].StartsWith(TEXT("cpu ")) && FGuid::Parse(lines[0].RightChop(4).TrimStartAndEnd(), cpuSystem)) ||
        !TestTrue(TEXT("Read emitter-delta.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("emitter-delta.lfxp")))))
    {
        return false;
    }
    // Root GPU particles need a manually ended root, as in the other package checks.
    bytes[28] = 0;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto transform = FTransform(FRotator::ZeroRotator, FVector(1, 2, 3));
    actor->SetActorTransform(transform);
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
    if (played != ELiberaRuntimeResult::Ok)
    {
        AddError(FString::Printf(TEXT("Effect prepare=%d play=%d: %s"), static_cast<int32>(prepared), static_cast<int32>(played),
                                 *effect->LastError));
        return false;
    }
    // One fixed local step D per tick (half a metre along its own X, a 10 degree yaw).
    const auto step = FTransform(FRotator(0, 10, 0), FVector(.5, 0, 0));
    for (auto tick = 0; tick < 6; ++tick)
    {
        transform = step * transform;
        actor->SetActorTransform(transform);
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);

    // The CPU particle: Position = Decompose(Delta Matrix).Position, Color = its Rotation (Quaternion).
    FVector cpuPosition;
    FVector4 cpuQuaternion;
    auto cpuFound = false;
    uint32 count = 0;
    if (effect->ReadCpuParticleCount(cpuSystem, count) == ELiberaRuntimeResult::Ok)
    {
        for (uint32 index = 0; index < count && !cpuFound; ++index)
        {
            uint64 particle = 0;
            double x, y, z, r, g, b, a, sx, sy;
            if (effect->ReadCpuParticleAt(cpuSystem, index, particle, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok)
            {
                cpuPosition = FVector(x, y, z);
                cpuQuaternion = FVector4(r, g, b, a);
                cpuFound = true;
            }
        }
    }
    if (!TestTrue(TEXT("The CPU particle is alive"), cpuFound)) return false;
    AddInfo(FString::Printf(TEXT("CPU delta position %s quaternion %s"), *cpuPosition.ToString(), *cpuQuaternion.ToString()));
    TestTrue(TEXT("The CPU Delta Matrix turns and moves"), 1 - FMath::Abs(cpuQuaternion.W) > 1e-3 && cpuPosition.Size() > .1);

    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    ULiberaGpuEffectRuntime *gpu = nullptr;
    for (auto *object : objects)
        if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
    TArray<uint8> state;
    FString report;
    if (!TestNotNull(TEXT("The effect runs its GPU particle"), gpu) ||
        !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(4, state, report)))
    {
        AddInfo(report);
        return false;
    }
    const auto close = [](double value, double expected) { return FMath::Abs(value - expected) <= 1e-4 + 1e-4 * FMath::Abs(expected); };
    auto found = false;
    for (auto index = 0; index < 4 && !found; ++index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), index);
        if (!particle.alive) continue;
        found = true;
        AddInfo(FString::Printf(TEXT("GPU delta position (%f, %f, %f) quaternion (%f, %f, %f, %f) delta position (%f, %f, %f)"),
                                particle.position[0], particle.position[1], particle.position[2], particle.color[0], particle.color[1], particle.color[2], particle.color[3],
                                particle.velocity[0], particle.velocity[1], particle.velocity[2]));
        TestTrue(TEXT("GPU Decompose(Emitter Delta Matrix) Position matches the CPU"),
                 close(particle.position[0], cpuPosition.X) && close(particle.position[1], cpuPosition.Y) && close(particle.position[2], cpuPosition.Z));
        TestTrue(TEXT("GPU Rotation (Quaternion) of the delta matches the CPU"),
                 close(particle.color[0], cpuQuaternion.X) && close(particle.color[1], cpuQuaternion.Y) && close(particle.color[2], cpuQuaternion.Z) &&
                     close(particle.color[3], cpuQuaternion.W));
        // The move of one step: half a metre along the actor's turned X.
        TestTrue(TEXT("GPU Emitter Delta Position is the step's move"),
                 close(FVector(particle.velocity[0], particle.velocity[1], particle.velocity[2]).Size(), .5));
    }
    TestTrue(TEXT("A GPU particle is alive"), found);
    return true;
}

// #404 the Owner Discontinuity inputs of a GPU Particle, same expectations as Unity's LiberaGpuOwnerJumpVerification and
// Godot's gpu_owner_jump_smoke: Color = (jumps, Kind, Distance, 1), Velocity = Offset, Position = the Delta Matrix applied to a
// point a metre or more from the effect's place. A jump comes from ReportOwnerDiscontinuity, from ReportOwnerJump and from a
// new parent; an ordinary move is none. Fixtures: owner-jump.lfxp of --emitter-delta-fixtures.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuOwnerJumpTest, "Libera.Runtime.GpuOwnerJump",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuOwnerJumpTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEmitterDeltaFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEmitterDeltaFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU particles need a real RHI."));
    auto scene = LiberaScopeTest::FScopeScene(*this);
    if (!scene.Load(directory, TEXT("owner-jump.lfxp"), true)) return false;
    auto *effect = scene.Effect;
    // Effect axes = host axes, 1 host unit per metre.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    const auto begin = FVector(1, .5, 1);
    scene.Actor->SetActorTransform(FTransform(FRotator(0, 17, 0), begin));
    scene.Register();
    if (!scene.Play()) return false;

    auto jumps = 0, kind = 0;
    auto from = FTransform::Identity, to = FTransform::Identity;
    const auto says = [&](const TCHAR *label)
    {
        for (auto frame = 0; frame < 5; ++frame) scene.Step();
        if (!TestTrue(*FString::Printf(TEXT("%s: %s"), label, *effect->LastError), effect->LastError.IsEmpty())) return false;
        TArray<UObject *> objects;
        GetObjectsWithOuter(scene.Actor, objects, EGetObjectsFlags::None);
        ULiberaGpuEffectRuntime *gpu = nullptr;
        for (auto *object : objects)
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
        TArray<uint8> state;
        FString report;
        if (!TestNotNull(TEXT("The effect runs its GPU particle"), gpu) || !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(1, state, report)))
        {
            AddInfo(report);
            return false;
        }
        const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), 0);
        if (!TestTrue(TEXT("The GPU particle is alive"), particle.alive)) return false;
        const auto offset = to.GetLocation() - from.GetLocation();
        const auto moved = to.TransformPosition(from.InverseTransformPosition(begin + FVector(1, 2, 3))) - begin;
        const auto velocity = FVector(particle.velocity[0], particle.velocity[1], particle.velocity[2]);
        const auto position = FVector(particle.position[0], particle.position[1], particle.position[2]);
        AddInfo(FString::Printf(TEXT("%s: %f jumps, kind %f, distance %f, offset %s / %s, moved %s / %s"), label, particle.color[0], particle.color[1],
                                particle.color[2], *velocity.ToString(), *offset.ToString(), *position.ToString(), *moved.ToString()));
        TestEqual(*FString::Printf(TEXT("%s: jumps"), label), FMath::RoundToInt32(particle.color[0]), jumps);
        TestEqual(*FString::Printf(TEXT("%s: Kind"), label), FMath::RoundToInt32(particle.color[1]), kind);
        TestTrue(*FString::Printf(TEXT("%s: Distance"), label), FMath::Abs(particle.color[2] - offset.Size()) < 1e-3);
        TestTrue(*FString::Printf(TEXT("%s: Offset"), label), (velocity - offset).Size() < 1e-3);
        TestTrue(*FString::Printf(TEXT("%s: the Delta Matrix"), label), (position - moved).Size() < 1e-3);
        return true;
    };
    if (!says(TEXT("Before any jump"))) return false;

    from = FTransform(FQuat(FVector(1, 2, 3).GetSafeNormal(), FMath::DegreesToRadians(40.0)), FVector(2, -1, 4));
    to = FTransform(FQuat(FVector(-1, 1, .5).GetSafeNormal(), FMath::DegreesToRadians(-63.0)), FVector(-3, .5, 1));
    effect->ReportOwnerDiscontinuity(from, to, kind = 7);
    ++jumps;
    if (!says(TEXT("ReportOwnerDiscontinuity"))) return false;

    scene.Actor->AddActorWorldOffset(FVector(.25, 0, 0)); // what the last jump said stays
    if (!says(TEXT("An ordinary move"))) return false;

    from = scene.Actor->GetActorTransform();
    to = FTransform(FRotator(52, 0, 0), FVector(0, 3, 2));
    scene.Actor->SetActorTransform(to);
    effect->ReportOwnerJump(kind = 3);
    ++jumps;
    if (!says(TEXT("ReportOwnerJump"))) return false;

    from = scene.Actor->GetActorTransform();
    to = FTransform(FRotator(0, 0, -23), FVector(-1, 1, -1));
    auto *other = scene.World->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(other);
    other->SetRootComponent(root);
    root->RegisterComponent();
    other->SetActorTransform(to);
    scene.Actor->AttachToActor(other, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
    kind = static_cast<int32>(liberafx::host::DiscontinuityKind::Reattach);
    ++jumps;
    if (!says(TEXT("A new parent"))) return false;
    scene.Actor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    return !HasAnyErrors();
}
#endif
