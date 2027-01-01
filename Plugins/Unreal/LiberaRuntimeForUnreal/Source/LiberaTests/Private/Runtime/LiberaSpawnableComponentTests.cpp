#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderCommandFence.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableComponentFixtureTest,
    "Libera.Runtime.Spawnable.ComponentFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableComponentFixtureTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSpawnableFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSpawnableFixture"));
    }

    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("LFXP fixture loads"), FFileHelper::LoadFileToArray(bytes, *fixture))) return false;
    auto package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("LFXP asset validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    TestEqual(TEXT("Imported package remains valid"), package->ValidatePackage(), ELiberaRuntimeResult::Ok);

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSpawnableFixtureWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Spawnable fixture actor"), actor))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    auto root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();

    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    TestEqual(TEXT("Missing material binding rejects playback"), component->Play(), ELiberaRuntimeResult::UnsupportedBinary);
    TestEqual(TEXT("Failed playback creates no renderer"), component->GetRenderObjectCount(), 0);
    TestFalse(TEXT("Failed playback does not start the host"), component->IsPlaying());
#if WITH_EDITOR
    auto material = NewObject<UMaterial>(component, NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    auto color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::White;
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->PostEditChange();
    material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes); // #285: models are instances (the test's own material)
    component->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
#endif
    // Fireworks draws with Direct Draw Model cards: each card is a CPU model renderer, and GetNativeDraws reports one
    // entry per drawn model (Launch: one; Burst: one per burst particle).
    // A frame: tick, the post-actor tick that presents the draws, then the render thread.
    const auto step = [&](float delta)
    {
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
        FlushRenderingCommands();
    };
    // Default EffectAxes (2, 3, 1) put the effect's Z (the Launch height) on host X, in HostUnitsPerMetre.
    const auto height = [&](const FLiberaNativeDrawInfo& draw) { return draw.WorldTransform.GetLocation().X / component->HostUnitsPerMetre; };
    auto draws = TArray<FLiberaNativeDrawInfo>{};
    const auto readDraws = [&] { component->GetNativeDraws(draws); return draws.Num(); };
    const auto tickUntil = [&](TFunctionRef<bool()> done, float delta, int32 frames)
    {
        for (auto frame = 0; frame < frames && !done(); ++frame) step(delta);
        return done();
    };
    TestEqual(TEXT("Component starts the shared host"), component->Play(), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("Root is initially playing"), component->IsPlaying());
    TestEqual(TEXT("Launch owns one renderer"), component->GetRenderObjectCount(), 1);
    step(1);
    auto meshes = TArray<UStaticMeshComponent*>{};
    actor->GetComponents(meshes);
    TestEqual(TEXT("A Direct Draw model creates no mesh component"), meshes.Num(), 0);
    TestEqual(TEXT("Launch draws one model"), readDraws(), 1);
    TestTrue(TEXT("The Launch model is at the evaluated child position"),
        draws.Num() == 1 && FMath::IsNearlyEqual(height(draws[0]), 140.0, 0.01));
    auto logicalRenderObjects = 0, nativePrimitives = 0, opaqueBatches = 0;
    auto cpuParticleBatches = 0, liveCpuParticles = 0, allocatedInstanceCapacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    TestTrue(TEXT("Submission diagnostics count the Launch model primitive"),
        logicalRenderObjects == 1 && nativePrimitives == 1 && opaqueBatches == 0 && cpuParticleBatches == 1 &&
        liveCpuParticles == 1);
    TestTrue(TEXT("Launch is replaced by the twelve Burst models"),
        tickUntil([&] { return readDraws() == 12; }, 0.05f, 40));
    auto burstIds = TSet<FGuid>{};
    for (const auto& draw : draws) burstIds.Add(draw.DrawId);
    TestEqual(TEXT("Each Burst model is its own Direct Draw card"), burstIds.Num(), 12);
    TestTrue(TEXT("Root waits for spawned children after its deadline"), component->IsPlaying());
    TestTrue(TEXT("Root finishes after child lifecycle drains"),
        tickUntil([&] { return component->GetState() == ELiberaEffectState::Finished; }, 0.05f, 60));
    TestFalse(TEXT("Finished root stops ticking"), component->IsPlaying());
    TestEqual(TEXT("Natural completion releases all renderers"), component->GetRenderObjectCount(), 0);
    TestEqual(TEXT("Natural completion leaves no model drawn"), readDraws(), 0);
    TestEqual(TEXT("Restart creates a fresh renderer"), component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Restart has one launch renderer"), component->GetRenderObjectCount(), 1);
    component->Stop();
    TestEqual(TEXT("Manual stop releases the host"), component->LastResult, ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Manual stop releases all renderers"), component->GetRenderObjectCount(), 0);
    TestEqual(TEXT("Paused presentation fixture starts"), component->Play(), ELiberaRuntimeResult::Ok);
    step(0.1f);
    component->SetPaused(true);
    readDraws();
    const auto pausedPosition = draws.IsEmpty() ? FVector::ZeroVector : draws[0].WorldTransform.GetLocation();
    actor->SetActorLocation(FVector(0, 0, 35));
    step(0);
    // An unconnected Draw Matrix is identity: moving the owner never moves the presentation implicitly.
    TestTrue(TEXT("Cached presentation stays in host world when the owner moves while paused"),
        readDraws() == 1 && draws[0].WorldTransform.GetLocation().Equals(pausedPosition));
    TestTrue(TEXT("Paused presentation retains the native render scope"), component->GetRenderObjectCount() > 0);
    component->Stop();
    actor->SetActorLocation(FVector::ZeroVector);
    // The same package with AutoDestroyWhenIdle off (written beside it): the root stays for a second Launch.
    auto persistent = TArray<uint8>{};
    const auto persistentPath = FPaths::Combine(FPaths::GetPath(fixture), FPaths::GetBaseFilename(fixture) + TEXT(".persistent.lfxp"));
    if (!FFileHelper::LoadFileToArray(persistent, *persistentPath))
    {
        LiberaTestWorld::Destroy(world);
        return LiberaTestSkip::Skip(*this, TEXT("fixture:persistent"),
            TEXT("no .persistent.lfxp beside the fixture: overlapping instances are not checked"));
    }
    auto persistentAsset = NewObject<ULiberaSpawnableAsset>(component);
    TestEqual(TEXT("Persistent fixture remains valid"), persistentAsset->SetPackageBytes(persistent), ELiberaRuntimeResult::Ok);
    component->Package = persistentAsset;
    auto metadata = liberafx::SpawnablePackage{};
    TestTrue(TEXT("Root signal metadata loads"), liberafx::loadSpawnablePackage(
        persistent.GetData(), persistent.Num(), metadata) == liberafx::Result::Ok && metadata.onStartNodeId.has_value());
    if (metadata.onStartNodeId)
    {
        auto start = FGuid{};
        FGuid::ParseExact(BytesToHex(metadata.onStartNodeId->data(), 16), EGuidFormats::Digits, start);
        TestEqual(TEXT("Persistent fixture starts the first instance"), component->Play(), ELiberaRuntimeResult::Ok);
        step(0.5f);
        TestEqual(TEXT("Second spawn at a different root time"), component->DispatchNodeSignal(start), ELiberaRuntimeResult::Ok);
        step(0.5f);
        TestEqual(TEXT("Two same-template instances own distinct renderers"), component->GetRenderObjectCount(), 2);
        readDraws();
        TestTrue(TEXT("Two Launch instances draw their own model"),
            draws.Num() == 2 && draws[0].InstanceId != draws[1].InstanceId);
        TestTrue(TEXT("First instance keeps its own time and values"),
            draws.ContainsByPredicate([&](const auto& draw) { return FMath::IsNearlyEqual(height(draw), 140.0, 0.01); }));
        TestTrue(TEXT("Second instance starts at local time zero"),
            draws.ContainsByPredicate([&](const auto& draw) { return FMath::IsNearlyEqual(height(draw), 80.0, 0.01); }));
        component->Stop();
        TestEqual(TEXT("Stop releases overlapping instances"), component->LastResult, ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("No renderer survives Stop"), component->GetRenderObjectCount(), 0);
    }
    LiberaTestWorld::Destroy(world);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaOpaqueBatchRenderingTest,
    "Libera.Runtime.Rendering.OpaqueBatchCompatibility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaOpaqueBatchRenderingTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaOpaqueBatchFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaOpaqueBatchFixture"));
    }

    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Opaque batch fixture loads"), FFileHelper::LoadFileToArray(bytes, *fixture)))
    {
        return false;
    }
    auto package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Opaque batch package validates"),
        package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LiberaOpaqueBatchRenderingWorld")), nullptr, true,
        ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated opaque batch world"), world))
    {
        return false;
    }
    auto actor = world->SpawnActor<AActor>();
    auto root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();

    auto makeMaterial = [&](EBlendMode blendMode)
    {
        auto material = NewObject<UMaterial>(component, NAME_None, RF_Transient);
        material->BlendMode = blendMode;
        material->SetShadingModel(MSM_Unlit);
        material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
#if WITH_EDITOR
        material->PostEditChange();
#endif
        return material;
    };
    auto makeMesh = [&](UMaterialInterface* material)
    {
        auto* sourceMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        auto* mesh = sourceMesh ? DuplicateObject<UStaticMesh>(sourceMesh, component) : nullptr;
        if (mesh && !mesh->GetStaticMaterials().IsEmpty())
        {
            mesh->GetStaticMaterials()[0].MaterialInterface = material;
        }
        return mesh;
    };
    auto* opaqueMaterial = makeMaterial(BLEND_Opaque);
    auto* transparentMaterial = makeMaterial(BLEND_Translucent);
    auto* opaqueMesh = makeMesh(opaqueMaterial);
    auto* transparentMesh = makeMesh(transparentMaterial);
    if (!TestNotNull(TEXT("Opaque instancing material"), opaqueMaterial) ||
        !TestNotNull(TEXT("Transparent material"), transparentMaterial) ||
        !TestNotNull(TEXT("Opaque cube fixture"), opaqueMesh) ||
        !TestNotNull(TEXT("Transparent cube fixture"), transparentMesh))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    component->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), opaqueMesh});
    component->AssetBindings.Add({TEXT("/Game/LiberaTests/Transparent.Transparent"), opaqueMesh});

    if (!TestEqual(TEXT("Opaque batch fixture starts"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    for (auto tick = 0; tick < 4; ++tick)
    {
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
    }
    auto renderFence = FRenderCommandFence{};
    world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
    renderFence.BeginFence();
    renderFence.Wait();
    auto logicalRenderObjects = 0, nativePrimitives = 0, opaqueBatches = 0;
    auto cpuParticleBatches = 0, liveCpuParticles = 0, allocatedInstanceCapacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    // Each Direct Draw Model card is its own instanced native primitive (no cross-draw batching).
    TestEqual(TEXT("Each Direct Draw model is one instanced CPU model primitive"), cpuParticleBatches, 2);
    TestEqual(TEXT("Direct Draw models occupy one native primitive each"), nativePrimitives, 2);
    TestEqual(TEXT("No ordinary-draw opaque batches remain"), opaqueBatches, 0);
    TestTrue(TEXT("Diagnostics include the actual submitted payload and allocated staging"),
        submittedBytes > 0 && allocatedInstanceCapacity >= 2 && liveCpuParticles == 2);
    auto meshComponents = TArray<UStaticMeshComponent*>{};
    actor->GetComponents(meshComponents);
    TestEqual(TEXT("Native opaque rendering creates no StaticMesh Components"),
        meshComponents.Num(), 0);
    component->Stop();
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    TestTrue(TEXT("Stop removes the model primitives"),
        logicalRenderObjects == 0 && nativePrimitives == 0 && cpuParticleBatches == 0);

    component->AssetBindings.Reset();
    component->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), opaqueMesh});
    component->AssetBindings.Add({TEXT("/Game/LiberaTests/Transparent.Transparent"), transparentMesh});
    if (!TestEqual(TEXT("Transparent batch-exclusion fixture restarts"),
        component->Play(), ELiberaRuntimeResult::Ok))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    for (auto tick = 0; tick < 4; ++tick)
    {
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
    }
    world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
    renderFence.BeginFence();
    renderFence.Wait();
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    TestTrue(TEXT("A translucent model keeps its own instanced primitive"),
        cpuParticleBatches == 2 && opaqueBatches == 0 && nativePrimitives == 2);
    component->Stop();

    component->AssetBindings.Reset();
    component->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), opaqueMesh});
    component->AssetBindings.Add({TEXT("/Game/LiberaTests/Transparent.Transparent"), opaqueMesh});
    root->SetRelativeScale3D(FVector(-1.0, 1.0, 1.0));
    if (!TestEqual(TEXT("Mirrored opaque fixture restarts"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    for (auto tick = 0; tick < 4; ++tick)
    {
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
    }
    world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
    renderFence.BeginFence();
    renderFence.Wait();
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    TestTrue(TEXT("Mirrored Direct Draw models stay in independent primitives"),
        cpuParticleBatches == 2 && opaqueBatches == 0 && nativePrimitives == 2);
    component->Stop();
    root->SetRelativeScale3D(FVector::OneVector);
    LiberaTestWorld::Destroy(world);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuSpriteRenderingTest,
    "Libera.Runtime.Rendering.CpuSpriteNativePrimitive",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuSpriteRenderingTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuParticleFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaCpuParticleFixture"));
    }

    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("CPU particle package loads"), FFileHelper::LoadFileToArray(bytes, *fixture)))
    {
        return false;
    }
    auto package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("CPU particle package validates"),
        package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LiberaCpuSpriteRenderingWorld")), nullptr, true,
        ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated CPU Sprite world"), world))
    {
        return false;
    }
    auto actor = world->SpawnActor<AActor>();
    auto root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    auto camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    component->EffectCameraOverride = camera;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();

    auto material = NewObject<UMaterial>(component, NAME_None, RF_Transient);
    material->BlendMode = BLEND_Translucent;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
#if WITH_EDITOR
    auto textureParameter = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    textureParameter->ParameterName = TEXT("Texture");
    material->GetExpressionCollection().AddExpression(textureParameter);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, textureParameter);
    material->GetEditorOnlyData()->Opacity.Connect(1, textureParameter);
#endif
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
#if WITH_EDITOR
    material->PostEditChange();
#endif
    if (!TestTrue(TEXT("CPU Sprite material exposes the required instanced texture state"),
        material->GetBlendMode() == BLEND_Translucent && material->IsTwoSided() &&
        material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes)))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    component->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), material});
    const auto playResult = component->Play();
    if (!TestTrue(FString::Printf(TEXT("CPU Sprite package starts; result=%d, error=%s"),
        static_cast<int32>(playResult), *component->LastError),
        playResult == ELiberaRuntimeResult::Ok))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    for (auto tick = 0; tick < 4; ++tick)
    {
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
    }
    auto renderFence = FRenderCommandFence{};
    world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
    renderFence.BeginFence();
    renderFence.Wait();
    auto logicalRenderObjects = 0, nativePrimitives = 0, opaqueBatches = 0;
    auto cpuParticleBatches = 0, liveCpuParticles = 0, allocatedInstanceCapacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    TestTrue(TEXT("CPU Sprite uses an effect-owned native primitive"),
        logicalRenderObjects == 1 && nativePrimitives == 1 &&
        cpuParticleBatches == 1 && opaqueBatches == 0 && submittedBytes > 0);
    // Render Graph sprites are a per-view dynamic mesh: there is no instance capacity to allocate.
    TestTrue(TEXT("CPU fixture yields live particles"), liveCpuParticles > 0);
    auto instanceComponents = TArray<UInstancedStaticMeshComponent*>{};
    actor->GetComponents(instanceComponents);
    TestEqual(TEXT("CPU Sprite rendering creates no ISM Component"), instanceComponents.Num(), 0);
    component->Stop();
    component->GetNativeRenderSubmissionStats(logicalRenderObjects, nativePrimitives, opaqueBatches,
        cpuParticleBatches, liveCpuParticles, allocatedInstanceCapacity, submittedBytes);
    TestTrue(TEXT("Stop releases CPU Sprite render state"),
        logicalRenderObjects == 0 && nativePrimitives == 0 && cpuParticleBatches == 0);
    LiberaTestWorld::Destroy(world);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableGameIoRenderTest,
    "Libera.Runtime.Spawnable.GameIoRendering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableGameIoRenderTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSpawnableGameIoFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSpawnableGameIoFixture"));
    }
    auto bytes = TArray<uint8>{};
    auto identities = FString{};
    auto ids = TSharedPtr<FJsonObject>{};
    if (!TestTrue(TEXT("Game I/O fixture loads"), FFileHelper::LoadFileToArray(bytes, *fixture) &&
        FFileHelper::LoadFileToString(identities, *FPaths::ChangeExtension(fixture, TEXT("identities.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(identities), ids))) return false;
    auto package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Game I/O package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaGameIoRenderingWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game I/O world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    // A frame: tick, the post-actor tick that presents the draws, then the render thread.
    const auto step = [&](float delta)
    {
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
        FlushRenderingCommands();
    };
    TestEqual(TEXT("Root rendering starts without child instances"), component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root owns one renderer"), component->GetRenderObjectCount(), 1);
    // Each Draw is a Direct Draw Model card: GetNativeDraws reports one entry per drawn model.
    world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
    auto draws = TArray<FLiberaNativeDrawInfo>{};
    component->GetNativeDraws(draws);
    TestEqual(TEXT("Root draws one model"), draws.Num(), 1);
    TestEqual(TEXT("Named property input is accepted"), component->SetPropertyValues(TEXT("position"), {10}), ELiberaRuntimeResult::Ok);
    step(0.1f);
    TestEqual(TEXT("Named signal creates the first scope"), component->SendSignal(TEXT("spawn")), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root and first child's draw objects"), component->GetRenderObjectCount(), 3);
    component->SetPropertyValues(TEXT("position"), {20});
    step(0.1f);
    component->GetNativeDraws(draws);
    TestEqual(TEXT("Root and first child draw three models"), draws.Num(), 3);
    auto drawId = [&](const TCHAR* field)
    {
        auto id = FGuid{};
        FGuid::Parse(ids->GetStringField(field), id);
        return id;
    };
    auto rootDrawId = drawId(TEXT("rootDraw")), captureDrawId = drawId(TEXT("captureDraw")),
        liveDrawId = drawId(TEXT("liveDraw"));
    auto countAt = [&](FGuid id, double x)
    {
        auto count = 0;
        for (const auto& draw : draws)
        {
            // The property drives every axis of the position, in HostUnitsPerMetre.
            if (draw.DrawId == id && FMath::IsNearlyEqual(draw.WorldTransform.GetLocation().X, x * component->HostUnitsPerMetre, 0.01))
            {
                ++count;
            }
        }
        return count;
    };
    TestTrue(TEXT("Root and live Draws follow their updated properties"),
        countAt(rootDrawId, 20) == 1 && countAt(liveDrawId, 20) == 1);
    TestTrue(TEXT("Captured child Draw retains its earlier property"), countAt(captureDrawId, 10) == 1);
    component->SendSignal(TEXT("spawn"));
    component->SetPropertyValues(TEXT("position"), {30});
    step(0.1f);
    component->GetNativeDraws(draws);
    TestEqual(TEXT("Two children and root own five renderers"), component->GetRenderObjectCount(), 5);
    TestEqual(TEXT("Overlapping scopes draw five models"), draws.Num(), 5);
    TestTrue(TEXT("Draws retain both captured values and both live values"),
        countAt(captureDrawId, 10) == 1 && countAt(captureDrawId, 20) == 1 &&
        countAt(liveDrawId, 30) == 2 && countAt(rootDrawId, 30) == 1);
    TestEqual(TEXT("Natural end is explicitly requested"), component->Finish(), ELiberaRuntimeResult::Ok);
    step(2.1f);
    TestTrue(TEXT("Root finishes after child scopes drain"), component->GetState() == ELiberaEffectState::Finished);
    TestEqual(TEXT("Natural root end removes root and child rendering"), component->GetRenderObjectCount(), 0);
    component->Stop();
    TestEqual(TEXT("Force fixture restarts on the public whole-effect component"),
        component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("First force-test child"), component->SendSignal(TEXT("spawn")), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Second force-test child"), component->SendSignal(TEXT("spawn")), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Force test has root and two child render scopes"), component->GetRenderObjectCount(), 5);
    auto templateId = FGuid{};
    FGuid::Parse(ids->GetStringField(TEXT("template")), templateId);
    TestEqual(TEXT("Force one exact child"), component->ForceTerminateChild(templateId, 1), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Force retains root and sibling rendering"), component->GetRenderObjectCount(), 3);
    TestEqual(TEXT("Duplicate child force is idempotent"), component->ForceTerminateChild(templateId, 1), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Duplicate does not touch the sibling"), component->GetRenderObjectCount(), 3);
    TestEqual(TEXT("Public whole-effect force"), component->Stop(), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("Force marks the public owner finished and not playing"),
        component->GetState() == ELiberaEffectState::Idle);
    TestEqual(TEXT("Whole-effect force releases root and every child"), component->GetRenderObjectCount(), 0);
    TestEqual(TEXT("Whole-effect force duplicate"), component->Stop(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Public Play restarts after force"), component->Play(), ELiberaRuntimeResult::Ok);
    component->Stop();
    LiberaTestWorld::Destroy(world);
    return true;
}

#endif
