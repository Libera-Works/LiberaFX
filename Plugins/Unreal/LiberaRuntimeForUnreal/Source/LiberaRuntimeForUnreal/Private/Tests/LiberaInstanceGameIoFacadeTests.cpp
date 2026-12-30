#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaEffectComponent.h"
#include "LiberaTestWorld.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/World.h"
#include "RenderingThread.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <algorithm>
#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaInstanceGameIoFacadeTest,
    "Libera.Runtime.Spawnable.InstanceGameIoFacade",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaInstanceGameIoFacadeTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceGameIoFixture="), fixture) || fixture.IsEmpty())
    {
        AddError(TEXT("Supply -LiberaInstanceGameIoFixture=<compiler-produced InstanceGameIo.lfxp>; its sibling .container identity is required."));
        return false;
    }

    auto packageBytes = TArray<uint8>{};
    auto containerBytes = TArray<uint8>{};
    const auto containerPath = FPaths::ChangeExtension(fixture, TEXT("container"));
    if (!TestTrue(TEXT("Instance game I/O package and container identity load"),
        FFileHelper::LoadFileToArray(packageBytes, *fixture) &&
        FFileHelper::LoadFileToArray(containerBytes, *containerPath) && containerBytes.Num() == 16))
        return false;

    auto metadata = liberafx::SpawnablePackage{};
    if (!TestTrue(TEXT("Native package parser accepts the instance game I/O package"),
        liberafx::loadSpawnablePackage(packageBytes.GetData(), packageBytes.Num(), metadata) == liberafx::Result::Ok))
        return false;

    auto containerId = FGuid{};
    if (!TestTrue(TEXT("Container identity is representable by the Unreal facade"),
        FGuid::ParseExact(BytesToHex(containerBytes.GetData(), 16), EGuidFormats::Digits, containerId)))
        return false;

    const auto instanceTemplate = std::find_if(metadata.templates.begin(), metadata.templates.end(), [&](const auto& candidate)
    {
        auto candidateId = FGuid{};
        return FGuid::ParseExact(BytesToHex(candidate.containerId.data(), candidate.containerId.size()),
            EGuidFormats::Digits, candidateId) && candidateId == containerId;
    });
    if (!TestTrue(TEXT("Container sidecar identifies one compiled template"),
        instanceTemplate != metadata.templates.end()))
        return false;
    if (!TestTrue(TEXT("Compiled template has executable child bytecode"),
        !instanceTemplate->bytecode.empty()))
        return false;

    auto templateBytecode = TArray<uint8>{};
    templateBytecode.Append(instanceTemplate->bytecode.data(), static_cast<int32>(instanceTemplate->bytecode.size()));
    auto templateProgram = liberafx::Program{};
    // V3 bytecode with signal nodes needs caller-owned bindings, one per instruction; every
    // instruction is longer than a byte, so the byte count is a safe upper bound.
    auto templateBindings = std::vector<liberafx::CustomNodeBinding>(static_cast<size_t>(templateBytecode.Num()));
    auto templateLoadResult = liberafx::Program::load(templateBytecode.GetData(), templateBytecode.Num(), nullptr, 0,
        templateBindings.data(), templateBindings.size(), templateProgram);
    if (!TestEqual(TEXT("Template bytecode exposes its instance I/O metadata"),
        templateLoadResult, liberafx::Result::Ok))
        return false;

    auto propertyPort = liberafx::ProgramGameIoPort{};
    auto signalPort = liberafx::ProgramGameIoPort{};
    auto hasPropertyPort = false;
    auto hasSignalPort = false;
    for (auto index = std::size_t{}; index < templateProgram.gameIoPortCount(); ++index)
    {
        auto port = liberafx::ProgramGameIoPort{};
        if (!templateProgram.gameIoPort(index, port) || !port.name) continue;
        if (!hasPropertyPort && port.kind == static_cast<uint8>(liberafx::NamedIoKind::InputProperty))
        {
            propertyPort = port;
            hasPropertyPort = true;
        }
        if (!hasSignalPort && port.kind == static_cast<uint8>(liberafx::NamedIoKind::InputSignal))
        {
            signalPort = port;
            hasSignalPort = true;
        }
    }
    if (!TestTrue(TEXT("Compiled template exposes instance property and signal inputs"),
        hasPropertyPort && propertyPort.width > 0 && propertyPort.width <= 4 && hasSignalPort))
        return false;

    const auto inputName = FString(UTF8_TO_TCHAR(propertyPort.name));
    const auto inputWidth = static_cast<int32>(propertyPort.width);
    const auto signalName = FString(UTF8_TO_TCHAR(signalPort.name));
    const auto rootSignal = std::find_if(metadata.gameIoPorts.begin(), metadata.gameIoPorts.end(), [](const auto& port)
    {
        return port.kind == static_cast<uint8>(liberafx::NamedIoKind::InputSignal);
    });
    if (!TestTrue(TEXT("Fixture has a root signal that creates child instances"),
        rootSignal != metadata.gameIoPorts.end() && inputWidth > 0 && inputWidth <= 4 &&
        !inputName.IsEmpty() && !signalName.IsEmpty()))
        return false;

    auto asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Engine package asset accepts the fixture"),
        asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok))
        return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaInstanceGameIoFacadeWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated instance game I/O world"), world))
        return false;

    auto actor = world->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Facade owner actor"), actor))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }

    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    if (!TestEqual(TEXT("Public effect component starts the package"),
        component->Play(), ELiberaRuntimeResult::Ok))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }

    auto collectTargets = [&]()
    {
        auto targets = TArray<TPair<int64, int64>>{};
        for (auto instanceId = int64{1}; instanceId <= 64; ++instanceId)
        {
            auto generation = int64{0};
            if (component->GetInstanceTarget(containerId, instanceId, generation) == ELiberaRuntimeResult::Ok)
                targets.Emplace(instanceId, generation);
        }
        return targets;
    };
    auto targets = collectTargets();
    for (auto attempt = 0; targets.Num() < 2 && attempt < 4; ++attempt)
    {
        const auto rootSignalName = FString(UTF8_TO_TCHAR(rootSignal->name.c_str()));
        if (component->SendSignal(rootSignalName) != ELiberaRuntimeResult::Ok)
        {
            component->Stop();
            LiberaTestWorld::Destroy(world);
            return false;
        }
        targets = collectTargets();
    }
    if (!TestTrue(TEXT("Two sibling instances resolve through the public facade"), targets.Num() >= 2))
    {
        component->Stop();
        LiberaTestWorld::Destroy(world);
        return false;
    }

    const auto firstId = targets[0].Key;
    const auto firstGeneration = targets[0].Value;
    const auto secondId = targets[1].Key;
    const auto secondGeneration = targets[1].Value;
    TestTrue(TEXT("Both facade targets have a live host generation"),
        firstGeneration > 0 && secondGeneration == firstGeneration);

    auto firstBefore = TArray<double>{};
    auto secondBefore = TArray<double>{};
    if (!TestTrue(TEXT("Read both sibling properties"),
        component->GetInstanceProperty(firstGeneration, containerId, firstId, inputName, firstBefore) == ELiberaRuntimeResult::Ok &&
        component->GetInstanceProperty(secondGeneration, containerId, secondId, inputName, secondBefore) == ELiberaRuntimeResult::Ok &&
        firstBefore.Num() == inputWidth && secondBefore.Num() == inputWidth))
    {
        component->Stop();
        LiberaTestWorld::Destroy(world);
        return false;
    }

    auto requested = TArray<double>{};
    requested.SetNumUninitialized(inputWidth);
    for (auto lane = 0; lane < inputWidth; ++lane)
        requested[lane] = 17.25 + lane;
    if (!TestEqual(TEXT("Set per-instance property through the public facade"),
        component->SetInstanceProperty(firstGeneration, containerId, firstId, inputName, requested),
        ELiberaRuntimeResult::Ok))
    {
        component->Stop();
        LiberaTestWorld::Destroy(world);
        return false;
    }

    // A whole frame: the shared world simulation advances after the actor tick.
    component->TickComponent(0.25f, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0.25f);
    FlushRenderingCommands();
    auto firstAfter = TArray<double>{};
    auto secondAfter = TArray<double>{};
    TestTrue(TEXT("Read updated and sibling values through the public facade"),
        component->GetInstanceProperty(firstGeneration, containerId, firstId, inputName, firstAfter) == ELiberaRuntimeResult::Ok &&
        component->GetInstanceProperty(secondGeneration, containerId, secondId, inputName, secondAfter) == ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("The selected sibling property preserves its declared width"), firstAfter.Num(), inputWidth);
    TestEqual(TEXT("The other sibling property preserves its declared width"), secondAfter.Num(), inputWidth);
    for (auto lane = 0; lane < inputWidth && lane < firstAfter.Num() && lane < secondAfter.Num(); ++lane)
    {
        TestEqual(TEXT("Selected instance receives its own value"), firstAfter[lane], requested[lane]);
        TestEqual(TEXT("Sibling value remains isolated"), secondAfter[lane], secondBefore[lane]);
    }

    // #593: the same by number.
    const auto inputByNumber = FLiberaName(inputName);
    requested[0] += 1;
    auto byNumber = TArray<double>{};
    TestTrue(TEXT("Set and read an instance's property by number"),
        component->SetInstanceProperty(firstGeneration, containerId, firstId, inputByNumber, requested) == ELiberaRuntimeResult::Ok &&
        component->GetInstanceProperty(firstGeneration, containerId, firstId, inputByNumber, byNumber) == ELiberaRuntimeResult::Ok &&
        component->GetInstanceProperty(firstGeneration, containerId, firstId, inputName, firstAfter) == ELiberaRuntimeResult::Ok &&
        byNumber == firstAfter);
    TestEqual(TEXT("Dispatch child signal by number"),
        component->FireInstanceSignal(firstGeneration, containerId, firstId, FLiberaName(signalName)), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("No name is an empty text"), component->FireInstanceSignal(firstGeneration, containerId, firstId, FLiberaName{}),
        component->FireInstanceSignal(firstGeneration, containerId, firstId, FString{}));

    TestEqual(TEXT("Dispatch child signal through the public facade"),
        component->FireInstanceSignal(firstGeneration, containerId, firstId, signalName),
        ELiberaRuntimeResult::Ok);
    auto stillLiveGeneration = int64{0};
    TestEqual(TEXT("Sibling remains addressable after another instance signal"),
        component->GetInstanceTarget(containerId, secondId, stillLiveGeneration), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Sibling retains its generation"), stillLiveGeneration, secondGeneration);
    auto siblingAfterSignal = TArray<double>{};
    TestTrue(TEXT("Sibling property remains readable after signal dispatch"),
        component->GetInstanceProperty(secondGeneration, containerId, secondId, inputName, siblingAfterSignal) ==
            ELiberaRuntimeResult::Ok &&
        siblingAfterSignal.Num() == secondBefore.Num());
    for (auto lane = 0; lane < FMath::Min(secondBefore.Num(), siblingAfterSignal.Num()); ++lane)
        TestEqual(TEXT("Signal dispatch does not mutate sibling property"),
            siblingAfterSignal[lane], secondBefore[lane]);

    component->Stop();
    LiberaTestWorld::Destroy(world);
    return true;
}

#endif
