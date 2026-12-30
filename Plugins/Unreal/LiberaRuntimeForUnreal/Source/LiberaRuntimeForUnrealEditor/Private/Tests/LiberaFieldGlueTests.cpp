#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/LiberaFieldComponents.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/Package.h"

// World Field glue in a real Unreal world (world-layers.md §8): a Gust effect (origin) publishes a
// box of wind blowing +Y with engine physics; a Pebble effect (actor at +4 X) collects the sphere a
// Libera Field Source registers at (5, 0, 0); a Libera Field Receiver queries the wind. Fixtures:
// `CommentImageSmokeTests --world-field-fixtures <new dir>` (field-glue.txt). Actor Field (#100,
// actor-field.md): the Hand has strength 0.5 and Channels; the Pebble effect's Spinner (CPU) and its GPU
// particle read the Around push at x = 6 and must agree (field-actor.txt); ignored effects and Enabled.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFieldGlueTest, "Libera.Runtime.FieldGlue",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFieldGlueTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    }
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read field-glue.txt"),
                  FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("field-glue.txt")))) ||
        !TestEqual(TEXT("Two fixtures"), lines.Num(), 2))
    {
        return false;
    }
    ULiberaSpawnableAsset *packages[2] = {};
    FGuid systems[2];
    for (auto i = 0; i < 2; ++i)
    {
        TArray<FString> parts;
        lines[i].ParseIntoArrayWS(parts);
        TArray<uint8> bytes;
        if (!TestEqual(TEXT("Fixture line has name, file and system"), parts.Num(), 3) ||
            !TestTrue(TEXT("System id parses"), FGuid::Parse(parts[2], systems[i])) ||
            !TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, parts[1]))))
        {
            return false;
        }
        // Root GPU particles (the Pebble's GPU twin of the Spinner) need a manually ended root.
        if (i == 1) bytes[28] = 0;
        packages[i] = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), packages[i]->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = BLEND_Additive;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto *texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->GetEditorOnlyData()->Opacity.Connect(4, texture);
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();
    auto *alphaMaterial = DuplicateObject<UMaterial>(material, GetTransientPackage());
    alphaMaterial->BlendMode = BLEND_Translucent;
    alphaMaterial->PostEditChange();
    const auto actorAt = [&](const FVector &location) {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        // The fixtures place their systems through Owner Matrix -> Draw Matrix (#92).
        actor->SetActorLocation(location);
        return actor;
    };
    ULiberaSpawnableComponent *effects[2] = {};
    for (auto i = 0; i < 2; ++i)
    {
        auto *actor = actorAt(FVector(i == 0 ? 0 : 4, 0, 0));
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = packages[i];
        // Effect axes = host axes, 1 host unit per metre.
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), material});
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), alphaMaterial});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
        if (played != ELiberaRuntimeResult::Ok)
        {
            AddError(FString::Printf(TEXT("Effect %d prepare=%d play=%d: %s"), i, static_cast<int32>(prepared),
                                     static_cast<int32>(played), *effect->LastError));
            return false;
        }
        effects[i] = effect;
    }
    // The Hand: a Field Source sphere of radius 0.5 at (5, 0, 0), strength 0.5, Channels (0.1, 0.2, 0.3, 0.4).
    auto *handActor = actorAt(FVector(5, 0, 0));
    auto *hand = NewObject<ULiberaFieldSourceComponent>(handActor);
    hand->Tags = {TEXT("Libera.Hand.Left")};
    hand->Radius = .5f;
    hand->Strength = .5f;
    hand->Channels = FVector4(.1, .2, .3, .4);
    hand->SetupAttachment(handActor->GetRootComponent());
    hand->RegisterComponent();
    // The Receiver reads the wind where the actor stands (1 outside the box: half push).
    auto *receiverActor = actorAt(FVector(2, 0, 0));
    auto *receiver = NewObject<ULiberaFieldReceiverComponent>(receiverActor);
    receiver->Tags = {TEXT("Libera.Wind")};
    receiver->RegisterComponent();
    for (auto step = 0; step < 4; ++step)
    {
        hand->TickComponent(1.0f / 60, LEVELTICK_All, &hand->PrimaryComponentTick);
        for (auto *effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    for (auto *effect : effects)
    {
        TestEqual(TEXT("Both effects share one frame"), effect->LastSimulationBatchSize, 2);
        TestEqual(TEXT("Shared advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    }
    const auto closeTo = [](double value, double expected) { return FMath::Abs(value - expected) < 1e-5; };

    // W7b: the Receiver's query.
    receiver->TickComponent(1.0f / 60, LEVELTICK_All, &receiver->PrimaryComponentTick);
    const auto wind = receiver->LastSample;
    AddInfo(FString::Printf(TEXT("Wind at the Receiver: force %s influence %f count %d"), *wind.Force.ToString(), wind.Influence,
                            wind.Count));
    TestTrue(TEXT("The Receiver reads the published wind"),
             closeTo(wind.Force.Y, 1.5) && closeTo(wind.Force.X, 0) && closeTo(wind.Influence, .5) && wind.Count == 1);
    TestTrue(TEXT("Inside the box the wind is full"), closeTo(receiver->QueryAt(FVector(.5, 0, 0)).Force.Y, 3));
    TestEqual(TEXT("Far away there is no wind"), receiver->QueryAt(FVector(10, 0, 0)).Count, 0);

    // §8 part 3: an Always Field with physics sends a force every frame.
    TArray<FVector4> positions, directions;
    TestEqual(TEXT("One physics event"), ULiberaFieldReceiverComponent::ReadPhysicsEventsForTest(world, positions, directions), 1);
    if (positions.Num() == 1)
        TestTrue(TEXT("The physics event is the wind's force"),
                 closeTo(positions[0].W, 3) && closeTo(directions[0].Y, 1) && directions[0].W == 0);

    // W7a: the Pebble reads the Hand (velocity z, distance, inside, force x): particle 2 at x = 6
    // is half a metre outside the sphere.
    const auto colorOf = [&](const FGuid &system, uint64 id, FVector4 &out) -> bool {
        uint32 count = 0;
        if (effects[1]->ReadCpuParticleCount(system, count) != ELiberaRuntimeResult::Ok) return false;
        for (uint32 index = 0; index < count; ++index)
        {
            uint64 particle = 0;
            double x, y, z, r, g, b, a, sx, sy;
            if (effects[1]->ReadCpuParticleAt(system, index, particle, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok &&
                particle == id)
            {
                out = FVector4(r, g, b, a);
                return true;
            }
        }
        return false;
    };
    const auto color = [&](uint64 id, FVector4 &out) { return colorOf(systems[1], id, out); };
    FVector4 center, next;
    if (TestTrue(TEXT("Pebble particles alive"), color(1, center) && color(2, next)))
    {
        AddInfo(FString::Printf(TEXT("Pebble at the Hand %s, next to it %s"), *center.ToString(), *next.ToString()));
        TestTrue(TEXT("Inside the Hand"), closeTo(center.Y, -.5) && closeTo(center.Z, 1));
        // Push 2 x shape strength 0.5 x weight 0.5.
        TestTrue(TEXT("Next to the Hand"), closeTo(next.Y, .5) && closeTo(next.Z, 0) && closeTo(next.W, .5));
    }

    // #100: the Spinner (CPU) at x = 6 reads Spin (radius 2, strength 2, Around): weight 0.75, push 2 x 0.5 x 0.75
    // around the Hand's up axis, perpendicular to the way to the Hand; Channels x from the Hand. Its GPU twin at the
    // same place reads the same Field on the GPU: Color = (force, influence), Size = (Channels x, Channels w).
    TArray<FString> actorLines;
    FGuid spinner;
    if (TestTrue(TEXT("Read field-actor.txt"), FFileHelper::LoadFileToStringArray(actorLines, *FPaths::Combine(directory, TEXT("field-actor.txt")))) &&
        TestTrue(TEXT("field-actor.txt names the Spinner"), actorLines.Num() >= 1 && FGuid::Parse(actorLines[0].RightChop(8).TrimStartAndEnd(), spinner)))
    {
        FVector4 spin;
        if (TestTrue(TEXT("Spinner particle alive"), colorOf(spinner, 2, spin)))
        {
            AddInfo(FString::Printf(TEXT("Spinner next to the Hand %s"), *spin.ToString()));
            const auto push = FVector(spin.X, spin.Y, spin.Z);
            TestTrue(TEXT("Around pushes along the Hand, not away from it"), closeTo(push.Size(), .75) && closeTo(push.X, 0));
            TestTrue(TEXT("Channels come from the Hand"), closeTo(spin.W, .1));
            if (!GUsingNullRHI)
            {
                TArray<UObject *> objects;
                GetObjectsWithOuter(effects[1]->GetOwner(), objects, EGetObjectsFlags::None);
                ULiberaGpuEffectRuntime *gpu = nullptr;
                for (auto *object : objects)
                    if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
                TArray<uint8> bytes;
                FString report;
                if (TestNotNull(TEXT("The Pebble runs its GPU particle"), gpu) &&
                    TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(4, bytes, report)))
                {
                    auto found = false;
                    for (auto index = 0; index < 4 && !found; ++index)
                    {
                        const auto particle = liberafx::gpu::readGpuParticle(bytes.GetData(), index);
                        if (!particle.alive) continue;
                        found = true;
                        AddInfo(FString::Printf(TEXT("GPU Spin force (%f, %f, %f) influence %f channels x %f w %f"), particle.color[0], particle.color[1],
                                                particle.color[2], particle.color[3], particle.size[0], particle.size[1]));
                        const auto gpuClose = [](double value, double expected) { return FMath::Abs(value - expected) < 1e-4; };
                        TestTrue(TEXT("GPU Around push matches the CPU"),
                                 gpuClose(particle.color[0], push.X) && gpuClose(particle.color[1], push.Y) && gpuClose(particle.color[2], push.Z));
                        TestTrue(TEXT("GPU influence and Channels"),
                                 gpuClose(particle.color[3], .75) && gpuClose(particle.size[0], .1) && gpuClose(particle.size[1], .4));
                    }
                    TestTrue(TEXT("A GPU particle is alive"), found);
                }
                else
                {
                    AddInfo(report);
                }
            }
        }
    }

    const auto tickAll = [&] {
        hand->TickComponent(1.0f / 60, LEVELTICK_All, &hand->PrimaryComponentTick);
        for (auto *effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    };
    // Ignored Effects: the Pebble no longer sees the Hand; Enabled off removes it, on brings it back.
    hand->IgnoredEffects = {effects[1]};
    tickAll();
    tickAll();
    if (TestTrue(TEXT("Pebble particle alive"), color(2, next)))
        TestTrue(TEXT("An ignoring Hand is not seen"), closeTo(next.W, 0));
    hand->IgnoredEffects.Reset();
    hand->bEnabled = false;
    tickAll();
    tickAll();
    if (TestTrue(TEXT("Pebble particle alive"), color(2, next)))
        TestTrue(TEXT("A disabled Hand is not seen"), closeTo(next.W, 0));
    hand->bEnabled = true;
    // Bones: attached to a mesh at (20, 0, 0) whose socket Palm sits at (5, 0, 0), the Hand is posed by the socket.
    auto *meshActor = actorAt(FVector(20, 0, 0));
    auto *mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    auto *palm = NewObject<UStaticMeshSocket>(mesh);
    palm->SocketName = TEXT("Palm");
    palm->RelativeLocation = FVector(-15, 0, 0);
    mesh->AddSocket(palm);
    auto *body = NewObject<UStaticMeshComponent>(meshActor);
    body->SetStaticMesh(mesh);
    body->SetupAttachment(meshActor->GetRootComponent());
    body->RegisterComponent();
    hand->AttachToComponent(body, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
    hand->Bones = {TEXT("Palm")};
    tickAll();
    tickAll();
    if (TestTrue(TEXT("Pebble particle alive"), color(2, next)))
        TestTrue(TEXT("A socket places the shape"), closeTo(next.W, .5));
    // A bone the Hand's parent does not have registers nothing.
    hand->Bones = {TEXT("NoSuchBone")};
    tickAll();
    tickAll();
    if (TestTrue(TEXT("Pebble particle alive"), color(2, next)))
        TestTrue(TEXT("A missing bone registers nothing"), closeTo(next.W, 0));
    hand->Bones.Reset();
    hand->AttachToComponent(handActor->GetRootComponent(), FAttachmentTransformRules::SnapToTargetNotIncludingScale);
    tickAll();
    tickAll();
    if (TestTrue(TEXT("Pebble particle alive"), color(2, next)))
        TestTrue(TEXT("An enabled Hand is seen again"), closeTo(next.W, .5));
    // A removed Field Source no longer pushes.
    hand->UnregisterComponent();
    for (auto *effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    if (TestTrue(TEXT("Pebble particle alive"), color(2, next)))
        TestTrue(TEXT("The removed Hand is gone"), closeTo(next.Z, 0) && closeTo(next.W, 0));
    for (auto *effect : effects) effect->Stop();
    // #562: without effects the world still ages, so the Fields of the last frame are gone.
    for (auto frame = 0; frame < 2; ++frame) FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    const auto still = receiver->QueryAt(FVector(.5, 0, 0));
    TestTrue(TEXT("The wind of a stopped effect is gone"), still.Count == 0 && still.Force.IsNearlyZero());
    return !HasAnyErrors();
}
#endif
